# Compiler Pipeline

This document describes the current end-to-end compiler flow and the main data
that moves between stages.

## Front End

The front end is orchestrated in
[src/compiler/build/front/front.c](../src/compiler/build/front/front.c).

The current stage order is:

1. `lex`
2. `ast_parse`
3. `front_end_prune_unused_decls` (executable builds and `check`), followed by
   `lex` and `ast_parse` of each pruned module
4. `sema_analyse`
5. `hir_generate`

Pruning runs once every module of the program is parsed and before any is
checked. It blanks out the top-level declarations of imported modules that the
program cannot reach, keeping every byte offset, so later stages only see what
the program uses. A failed pruned attempt is retried without pruning, which
keeps diagnostics identical to a full analysis. See
[compiler internals](overviews/INTERNALS.md#pruning-unreachable-imported-declarations).

The front end returns `FrontEndState`, which contains:

- `Lexer`
- `Ast`
- `Sema`
- `Hir`

Early return-context seeding leaves slice initialisers to the ordinary body
walk: their result type is fixed by the target, while their bounds can refer to
pattern or loop bindings whose types are established during that walk. Slice
bound validation still runs normally.

This ordering is important. The parser stays syntax-only, semantic analysis
resolves names and types, and HIR generation lowers from semantic results rather
than raw syntax guesses.

## Back End

The back end is orchestrated in
[src/compiler/build/back/back.c](../src/compiler/build/back/back.c).

It currently:

1. optionally saves HIR
2. renders LLVM IR from HIR
3. optionally saves generated LLVM IR sidecars
4. builds one combined LLVM IR link input
5. runs `opt` for release optimisation, then `llc` to produce a native object
6. links that object and the embedded runtime with the platform LLVM linker

The current executable back end is LLVM, so the user-facing compiler flow is
effectively:

`Nerd source -> lexer -> AST -> sema -> HIR -> LLVM IR -> native binary`

The backend is intentionally split into small pieces:

- `back.c`
  owns artifact policy, module iteration, temporary paths, external link flags,
  and direct LLVM tool orchestration.
- `llvm_runtime.c`
  owns the embedded runtime object and generated runtime glue such as the `init`
  wrapper and tiny C-compatible `main` wrapper.
- `llvm_text.c`
  owns textual LLVM concatenation and declaration filtering for the combined
  input.

## Allocation and ownership

Use arenas for phase/request-lifetime source copies, scratch text and response
objects. Use dynamic arrays for growing compiler tables; reserve from earlier
phase counts where practical. Direct heap ownership should be explicit and
limited to escaped lifetimes or backing stores with teardown. Reuse scratch
arenas when lifetimes permit rather than creating one for every small operation.

Lowering must not introduce hidden heap ownership. Generated allocations must
belong to a source/runtime owner, such as a dynamic array, string builder or
explicit allocation API. Borrowed slices do not allocate backing storage;
constant slice literals use compiler-emitted data and runtime views borrow
existing storage. Unexpected generated allocation is a correctness issue.

## C transpilation

`nerd build --cgen source.n` selects the HIR-to-C backend in
`src/compiler/cgen/cgen.c`. It writes one C file in place of the binary, replacing
the output extension with `.c`; `-o` controls the output location. This mode
embeds the runtime source and does not invoke Clang. Compile the file with
`clang source.c $(nerd build --copts source.n) -o source` in Bash.
`--hir` remains available; `--llvm` is incompatible with C output/options.
`--release` embeds the release runtime configuration. `--obj`, `--lib`, and
`--dll` select C suitable for that artifact rather than an executable entry point.

`--copts` alone checks the source and imports to collect external-library
requirements, then prints space-separated Clang arguments on one line without producing or
cleaning artifacts. Combined with `--cgen`, it prints after successful generation.
Verbose/timing reports are suppressed to keep stdout usable as arguments.
Arguments exclude input and output paths: callers supply those to Clang.
Debug uses `-g -O0`; release uses `-O2 -DNDEBUG`. Object/static-library output
uses `-c`; shared libraries use the host shared-library flag and, on POSIX,
`-fPIC`. Link modes reuse the LLVM backend's external-library filtering and
deduplication, including Windows CRT defaults and windowed executables.
Static archives require a separate `ar` or `llvm-lib` invocation. Linux executable
options select independent startup/local-exec TLS and `-nostdlib` for runtime-only
programs; a conservative HIR callable-reference query selects hosted options for
foreign calls. There are no user-facing startup switches: source FFI determines
whether foreign CRT/TLS is needed. Object/archive/shared
options and manual C compilation without the recommended flags remain hosted.

C library exports use the same root-export ABI validation as LLVM. Native
function bodies are emitted under their public assembler symbols (also supporting
variadic definitions and re-exports); non-variadic FFI exports forward to the
foreign function. Generated library constructors initialise imported globals,
and destructors run runtime shutdown. No executable `main` is added.
The output targets the same host ABI as the checked program, using Clang's C11
extensions. It includes all imported modules in a single translation unit.

The emitter materialises expression temporaries in source evaluation order,
uses labels for HIR control flow, and runs deferred blocks and ownership cleanup
at scope exits. Aggregate definitions preserve embedded plex and bitfield storage
layout; generic dispatch uses semantic types separately from C layout identity.
Calls through mutable function variables read the current pointer, including
globals populated by dynamic API loaders. Only statically resolved functions
and constant aliases become direct calls.
Integer arithmetic wraps explicitly, and atomic operations use Clang builtins.
`build/test_cgen.py` compares generated C at `-O0` and `-O2` with LLVM across the
language suite and runtime regressions, including diagnostics and standard input.

## Lexer

The lexer owns:

- tokenisation
- symbol interning handles
- source offsets and line/column mapping

`Lexer` is the source of truth for converting offsets into user-facing spans.
Both the error system and the LSP rely on lexer position helpers.

## AST

The AST is compact and arena-friendly. The project explicitly prefers keeping
AST nodes lean and moving semantic facts into side tables.

The AST should answer syntax questions such as:

- what construct was parsed
- which child nodes belong to it
- which token anchors the node

It should not become the place where semantic meaning is stored.

Function bodies and nested block statements are represented structurally in the
AST, but scope ownership is still semantic data. A block node describes its
statement range; semantic analysis decides which declarations are visible.

## CST

The CST is the source-preserving syntax product for formatter and editor
tooling. It is intentionally separate from the compact compiler AST for now.
The accepted boundary is:

- AST is compiler-facing and compact.
- CST is tooling-facing and source-oriented.
- Shared syntax classification, token ranges, and construct predicates belong
  in common helpers instead of feature-specific formatter/LSP code.

This keeps trivia and tolerant tooling concerns out of the compiler AST while
still requiring both parsers to share vocabulary for binding-like constructs,
statement-like constructs, ranges, and cursor contexts.

## Semantic Analysis

The semantic pass in [src/compiler/sema/sema.c](../src/compiler/sema/sema.c)
currently does several jobs:

- collect top-level declarations
- predeclare built-in functions
- resolve symbol references
- collect dependency edges between declarations
- order declarations safely
- infer and check types
- fold integer constants where possible

The output is a `Sema` object built mostly from compact side tables keyed by
AST node index or declaration index.

Local variable scopes are also semantic side tables. Each function body creates
a root local scope, and nested block statements create child scopes. Lookup is
lexical and declaration-order aware.

The front end now distinguishes semantic sub-products:

- declaration facts: top-level declarations, imports, exports, and declaration
  source anchors
- binding facts: source bindings, references, lexical scopes, locals, and
  source navigation facts
- type facts: best-effort or checked type rows, method facts, and type-derived
  completion/hover/signature information

These are currently backed by the same `Sema` tables, but they are separate
readiness contracts. Batch compilation requires checked semantic success before
HIR generation. Editor tooling may use declaration and binding facts from a
partial analysis and request type facts only when the feature needs them.

## HIR Generation

HIR lowering in [src/compiler/hir/gen.c](../src/compiler/hir/gen.c)
uses the semantic output to produce:

- global declarations
- init-time work
- function bodies
- assignments, locals, calls, arithmetic, and returns
- structured blocks, loops, `on`, `defer`, and expression-valued control flow
- explicit string-builder operations for interpolated strings

Expected optional/result construction recursively lowers each selected payload
before constructing its enclosing variant. For example, an optional success
inside a result must be materialised as an optional before the result is built;
`nil` has no payload only at the optional absent variant. Both backends consume
these explicit nested HIR constructors.

HIR is the semantically checked middle layer. It is intentionally target-agnostic
at the language level: functions, types, values, imports, exports, locals, and
control-flow constructs are represented as compiler facts rather than as C or
LLVM spelling.

Interpolation parts with an explicit core Display implementation carry semantic
method selection and receiver adaptation. HIR lowers them to ordinary calls to
`show(^value)` before string appending. Addressable values are borrowed; other
expressions use the existing address-of-value temporary, preserving exactly-once
evaluation. LLVM and C therefore share the dispatch and borrowing behaviour.

HIR separates entity identity from source names. Functions, types and stored
values have HIR-local identities; binding records name those entities. Imports,
module aliases and exports have explicit records. Renaming a source binding
must not change the underlying entity's identity. Backend implementation symbols
and source-facing aliases/debug names remain separate.

HIR also has a stable textual representation for tests. The text is derived
from the in-memory HIR; it is not the shape the data structures have to use.

## LLVM Generation

The LLVM back end translates HIR to textual LLVM IR in
[src/compiler/llvm/llvm.c](../src/compiler/llvm/llvm.c).
Generated LLVM IR remains a tooling artefact as well as the executable backend
input, so stability matters for tests.

The naming rule to remember is:

- Nerd-visible bindings keep the `$` prefix and are emitted as LLVM aliases
  such as `@"$main"`
- generated implementation names such as `@fn.N` are compiler internals

The compiler build produces the runtime object before compiling `nerd` itself.
`src/nerd.c` has a build directive that compiles `data/nrt.c` to
`_obj/runtime/nrt.o` and the hosted PIC `nrt.pic.o`; on Linux it also builds
`nrt.exe.o` with `NRT_LINUX_EXECUTABLE=1`, `NRT_FREESTANDING=1`, local-exec TLS,
freestanding compilation, strong stack protection and per-function/data sections.
`llvm_runtime.c` embeds these objects with `#embed`. Linux runtime-only executables
(including doctor) use `nrt.exe.o`: kernel-stack metadata, `_start`, TLS/canaries,
compiler helpers, raw syscalls, formatting, threads and maths are runtime-owned.
Runtime headers `data/nfmt.h`, `nlinux.h` and `nmath.h` are also embedded in C output;
run-directive dependency tracking follows local includes to avoid stale objects.
The linker first tries fixed-address ET_EXEC with section collection/as-needed
libraries and no interpreter. A real dynamic dependency or unresolved foreign
call permits a fresh hosted PIC/CRT link only when source HIR references foreign
FFI outside the runtime-owned ABI. A dependency introduced only by generated
code/runtime must fail linking, never silently add libc. Static libraries retain `nrt.o`, shared
libraries retain `nrt.pic.o`, and object-only output contains no runtime.

For a normal program build, the backend renders each module's LLVM IR in memory.
It writes module `.ll` sidecars only when requested with `--llvm`. Executable
builds then concatenate:

1. each generated module
2. the generated runtime `main` wrapper
3. the generated `init` wrapper for modules with global initialisation

The concatenated text is written to one temporary `<output>.link.ll` file and
the embedded runtime object is written beside it as `<output>.nrt.o`. The
backend then uses `opt` (release only), `llc`, and the platform LLVM linker. Using a single generated LLVM input
avoids backend-specific C dependency ordering and lets LLVM resolve
function/type ordering within the module.

The combiner removes declarations that are satisfied by definitions or aliases
inside the combined input, and keeps one declaration for unresolved external
symbols such as libc calls. This matters because separate LLVM modules may each declare the same symbol,
but LLVM rejects one textual module
that both declares and defines the same symbol.

Temporary link inputs and runtime object copies are removed after successful
builds. Module sidecars are also removed unless `--llvm` requested them for
inspection. Failed builds retain generated files where possible so the failing
LLVM can be inspected locally. Backend tool failures report the exact command,
the generated LLVM path, the runtime object path, and the first captured tool
output.

The runtime `main` wrapper accepts the host `argc`/`argv`, constructs a
`[]string` view when the Nerd entry point is `main :: fn (args: []string)`, and
passes the operating-system executable path as `args[0]`. `nerd run` forwards
program arguments written after `--` to that generated executable.
Optional `main` returns (`?void` or `?i32`) map absence to status 1 and presence
to status 0 or the integer payload. Result returns (`void\E` or `i32\E`) map
success the same way; failure displays E on stderr with an `Error: ` prefix and
exits with status 1. Function cleanup precedes display, and core shutdown follows.
LLVM uses an internal status bridge without changing the user function's return
ABI. C emission follows the same convention.

`nerd build --obj` combines module LLVM without the executable `main` wrapper
and uses `llc` to produce a relocatable object. `nerd build --lib` compiles the
same combined module object and archives it with the embedded Nerd runtime
object. `nerd build --dll` links a host shared library using a PIC runtime
object. These non-executable modes do not require a `main` entry point.
The root module's public surface is the exported/linkable surface. This includes
root `pub` declarations and root `pub use` re-exports; public declarations in
imported modules are not exported unless the root module re-exports them. Public
functions receive plain C aliases, such as `add`. Private Nerd linkage aliases
and the hidden executable entry alias remain compiler-managed. Runtime
helpers use reserved `nrt_` names and hidden visibility in shared libraries.

The runtime toolchain is `opt` (release optimisation), `llc` (native object
emission), and `ld.lld` on Linux, `lld-link` on Windows, or `ld64.lld` on macOS.
Static libraries use `llvm-ar` or Windows `llvm-lib`. Nerd does not invoke Clang.
The host SDK supplies startup objects and system/runtime libraries for hosted
and foreign-library outputs, not independent Linux executables.
See [Toolchain and doctor](toolchain.md) for installation and diagnostics.

Debug builds emit source-level LLVM debug metadata and use `llc -O0`.
Release builds omit that metadata and run `opt -passes=default<O2>` followed by
`llc -O2`. Both emit position-independent objects. Optimised bitcode and native
objects used for linking are temporary. Each successful stage removes its
intermediates; failed stages retain their inputs for diagnosis.

The current debug metadata contract includes compile units, canonical source
file paths, function subprograms, source locations, parameters, locals, globals,
lexical blocks for nested scopes, and first-pass type descriptions for
primitives, pointers, strings, slices, dynamic arrays, fixed arrays, tuples,
plexes, raw unions, and enums. Fallthrough block and function exits emit a small
line-table anchor at the closing brace before cleanup or an implicit return, so
single-stepping can visit the source-level exit point instead of jumping
straight from the previous statement to the caller. This is enough for the Linux
VS Code debugger path to bind Nerd source breakpoints, step through Nerd lines,
show shadowed locals in their lexical scopes, and let CodeLLDB evaluate the
supported native watch subset.

Plex bit-field groups lower to one unsigned LLVM integer per source storage
block. Logical field extraction shifts and masks that integer; insertion uses a
masked read-modify-write so neighbouring fields and padding survive. Debug
metadata continues to expose the logical field names, widths, and bit offsets
even though the LLVM aggregate has fewer physical members. Enum-typed fields
retain the backing integer in the aggregate but wrap extracted tags as the
logical enum type and unwrap enum tags before insertion.

`for in` lowering keeps the HIR collection semantics but chooses the appropriate
LLVM address shape for each built-in iterable. Slices, strings, and dynamic
arrays already carry a data pointer plus count. Fixed arrays are value-shaped in
the type system, so the backend first takes the array expression's address,
computes the address of element zero with `getelementptr`, and uses the
compile-time array length as the loop count. That keeps fixed-array iteration
consistent with other collection iteration: the loop item is a pointer to the
current element, and an optional indexed binding is still a `usize` counter.

LLVM generation now has an explicit layout context for the current target
contract. The initial context still describes the existing 64-bit assumptions:
opaque `ptr`, pointer-sized integers as `i64`, string and slice values as
`{ ptr, i64 }`, dynamic-array headers as `{ ptr, i64, i64 }`, and enum tags as
`i64`. The context is intentionally conservative: it centralises the choices
the backend already made before broadening target support.

The supported target is currently the host 64-bit LLVM target. The compiler
does not yet claim cross-target reproducibility, 32-bit support, or C-compatible
aggregate FFI passing/returning. Those require explicit target datalayout/triple
emission, layout-context expansion, ABI diagnostics, and regression tests.

`nerd check file.n` runs the whole-program front end through lexing, parsing,
module loading, and semantic analysis, then stops before HIR generation. Use it
for fast validation when no executable or sidecar output is needed.

Use `--timing` with `nerd check`, `nerd build`, or `nerd run` to print phase
timings. Back-end timings use wall-clock time so the external LLVM tool invocations
are included in the `link executable` phase.

Runtime helpers that exchange Nerd strings use a stable pointer/scalar ABI
rather than C by-value structs. Generated LLVM stores `{ ptr, i64 }` string
values into stack slots and passes pointers to runtime helpers such as
`nrt_string_eq`, `nrt_to_string_...`, `nrt_string_builder_append_string`, and
`nrt_nerd_assert`. This keeps the generated LLVM independent of platform-specific C
aggregate calling conventions.

Runtime helper declarations are emitted from declaration tables in
`src/compiler/llvm/llvm.c`, rather than from ad hoc text blocks. The tables are
the current backend source of truth for helper return types and LLVM parameter
spelling.

## Renderers And Dumpers

The codebase distinguishes between:

- renderers
  stable text intended for files and test comparisons
- dumpers
  human-oriented diagnostic output for local inspection

That split shows up across the compiler, especially in HIR and LLVM generation.

Variadic definitions bind an opaque `VaList` local outside their fixed parameter
list. HIR represents cursor reads, copies, and formatting explicitly. LLVM
initialises the receiving cursor with `llvm.va_start`; host-compiled C helpers
perform `va_arg`, `va_copy`, and `va_end`. Each receiving invocation owns a linked
list of cursor allocations, cleaned after defers on normal and early returns.
C `va_list` FFI parameters have a distinct semantic function flag so lowering
can adjust the pointer representation for the x86-64 host ABI.
