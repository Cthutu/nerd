# Internals

Generic library specialisation retains the caller's trait evidence, including
private implementations for caller-owned key types. Active module analysis
frames make those declarations available before their results are published;
imported-record caches use stable module identities. Implicit substitutions are
scoped to their defining lexer, so identical symbol handles from another module
cannot substitute unrelated types. Pattern binders and pattern types are saved
and restored with each generic instantiation's node tables.

CST generic type applications collect arguments separately from nested
applications before publishing their contiguous range. Formatting preserves
nested type arguments in fields, signatures and trait implementations.

Top-level imports precede `where` validation. Qualified generic type expressions
use the active substitution; integer/enum constant probes skip the `.size`
property instead of diagnosing an uninstantiated type parameter. Receiver lookup
prefers an exact impl target over a candidate requiring implicit dereference.

Generic `Iterator` implementations use ordinary receiver-method inference and
store their concrete callable in semantic side tables. HIR carries that callee
on the loop; LLVM and C resolve the selected specialisation while evaluating
the iterator storage once. The canonical Iterator trait is imported lazily even
when application code does not name it directly.

LSP diagnostics include optional `data.nerdRendered`: the complete ANSI CLI
diagnostic, including source excerpts, primary annotations, notes and help.
The standard message/range/relatedInformation remain unchanged. Rendering uses
a thread-local private sink and a separate arena so it cannot leak unframed
output or interleave temporary allocations into the captured text.

Dynamic-array push evaluates its item with the required-value emitter. A discarded
method call must still retain values from nested `on` and block arguments.
`dynamic-on-push.t` covers both branches and side-effecting block values.

CST assignment targets include slices, matching executable slice-copy assignment
syntax. Rejecting `CK_Slice` caused otherwise valid modules to use token-format
fallback, losing structured alignment and wrapping. `slice-assignment.f` covers
bounded/open-ended targets plus ordinary following declarations.

Empty string literals always emit their two quotes, even when fewer than two
columns remain before the formatter's wrap boundary. The non-empty segmentation
loop cannot represent an empty literal; it must never receive that case, including
when rendering function-signature width probes. `empty-string-boundary.f` covers
an empty default argument at this boundary without losing source validity.

Local-binding inference retains binding and AST node indices across recursive
resolution. Generic function/method instantiation can append locals and cloned
AST nodes, invalidating pointers into either table. Inference reacquires local
rows after recursive calls, clears cycle flags through the saved node index,
and selects default initialisers without retaining a local pointer across type
resolution. `local-inference-growth.t` exercises nested method inference while
instantiation grows the local table, including distinct concrete specialisations.

LLVM assertion lowering evaluates both condition and explicit message with the
required-value emitter. An enclosing discarded loop or expression must not
propagate its discard flag into nested `on`/block operands and suppress their
values. The assertion still evaluates its operands once and restores the caller's
discard context. `assertions.t` covers conditional operands and messages inside
loop statements across both backends.

Numeric binary inference revisits an untyped operand with its concrete sibling's
numeric type before lowering. This constrains every nested arithmetic node and
validates literal ranges rather than changing only the result-type comparison.
Without this step, an index such as `22 * 80 + index` could emit an `i32` product
as an operand of an `i64` addition; wide constant products could also overflow
before reaching their contextual width. `contextual-numeric-operands.t` covers
indexing, both operand orders, comparisons, signed/narrow integers and floats on
LLVM and C backends.

Generic type aliases are registered before concrete aliases instantiate their
fields, preserving forward generic references across module parts. Type-expression
marking descends through expression wrappers, and generic array/tuple validation
follows item-table indices rather than treating them as AST node indices.
LLVM coercion emits floating-point width conversions, including for imported
untyped floating constants before adopting the caller's result type.

Usage constraints include array literals. A concrete array/slice destination
constrains literal element types recursively before local materialisation,
including record fields, aliases and tuple projections. The temporary literal
constraint table records a fixed-array type with the literal's own count, so
slice context does not change a local's storage or ownership. Matching explicitly
typed record literals also propagate their field context. Normal inference
retains length, annotation, cast, field and range validation.

HIR lowers record literal/update and named enum-payload fields with their declared
field types, explicitly constructing optional/result success wrappers rather than
retagging payload scalars as aggregates. LLVM packs named enum payloads through
logical record-field insertion, preserving alignment-based storage reordering and
packed/embedded field handling rather than assuming declaration indices are LLVM
aggregate indices. `optional-record-fields.t` covers literals, updates, optional
numbers/strings and result payloads across both backends. Wrapper construction
recursively lowers the selected payload type; a result containing an optional
constructs both layers, including a successful absent optional for `nil`.
`nested-optional-result.t` covers returns, forwarding and local construction.

Value-producing `on` inference gives definitely-returning branches the enclosing
function's return context, independently of the surrounding expression's expected
type. Continuing branches retain the expression context. This keeps error
injection, optional absence and aggregate literals correctly typed in nested
assignment branches; `nested-return-context.t` exercises the separate contexts.

The usage-constraint table also records result types for empty contextual casts.
Local aliases, arithmetic and tuple projections share those constraints without
propagating them into the cast operand. Known imported function signatures
participate even though their declarations are represented as builtin functions.
Normal cast inference validates each conversion after constraints converge;
missing or conflicting destinations remain errors.

C aggregate zero initialisers use `(type){}` rather than a scalar `{0}`, which
Clang rejects for an empty array member. Enum initialisation retains its
first-discriminant path. Windows C representation of nested zero-sized arrays
remains open; see the reproduction in `docs/compiler-issues.md`.

Interpolation expression lexing retains the opening brace and outstanding
parenthesis/bracket origins for diagnostic 0110. A quote following a complete
operand at the outer interpolation brace level diagnoses the unfinished field.
If a missing `}` has already caused a quote to consume later lines as a nested
literal, its origin is retained for the later diagnostic without rejecting valid
multiline strings. Plain and nested unterminated literals retain diagnostic 0106.

Core Display requires `show(self: ^Self) -> string`. Trait signature validation
reads imported requirements from their defining AST and substitutes the target
type in that module before importing the required function type. This prevents
silently accepting mismatched receivers or returns for imported traits.
Interpolation resolves explicit Display methods in sema, including imported and
generic implementations, and lowers them to ordinary borrowed HIR calls. Implicit
address-taking marks arena-containing operands as borrowed. Built-in formatting
remains the fallback, and result-main error rendering uses the pointer signature
in both backends.

Anonymous `plex` and `union` members promote field names through the existing
record-group side tables. AST and CST parsers use a temporary field stack so
recursive type parsing cannot interleave parent and child field ranges. The
stack is released on both success and failure; no AST node/field size grows.
Group shapes participate in type interning and survive imports and generic
materialisation. Literal validation selects physical union alternatives and
excludes inactive views from missing-field checks.

LLVM and C retain anonymous groups as indivisible storage units. Wide LLVM
unions use arrays of alignment-sized integers rather than an oversized integer
with a different ABI alignment. Aggregate union views are reinterpreted through
stack storage; promoted value and pointer operations descend through plex
offsets and union overlays. Literal lowering writes only supplied fields so
an inactive default view cannot overwrite the selected one. Debug offsets
follow the same group path. The formatter recursively renders anonymous groups
and advances parent comment cursors past comments already emitted by a child.

LSP hover and definition search within the selected record's nested groups,
including checked imported exports. Incomplete-member completion can parse a
complete declaration prefix as CST even when the following function is broken.
Unqualified module visibility is shared with trait-stub lookup; aliases alone
do not expose public names.


CST variable initialisers recognise same-line array-type syntax after `:=`,
matching the AST parser's type-as-initialiser lookahead. The formatter retains
the complete type for invalid/unfinished source instead of splitting its
element type into another statement. This does not make array types valid
runtime initialisers; newline-separated array literals keep their boundaries.

HIR field lowering makes implicit pointer dereferences explicit for
dynamic-array receivers, including pointer chains. Both backends therefore
see the same collection lvalue for intrinsic methods and header fields.

Loop header references are resolved after function-local collection, once
pattern and guard binders exist and branch block scopes have been reparented.
The deferred header pass skips nested function bodies. Resolving a loop as a
branch expression also reparents its pre-collected loop scope.

The value-form `on` parser leaves an enclosing table's `else =>` and
`else as name =>` untouched when completing a nested branch expression;
only a trailing braced `else` is consumed as that expression's error handler.

Executable link flags include an FFI library only when HIR expressions
reference one of its function bindings (directly or through imports/module
fields). Mere re-exports do not require unused foreign libraries. Shared-library
outputs retain declared libraries for their exported FFI wrappers. Deduplication
uses the libraries actually included, not earlier unused declarations.

Payload-bearing enum constructor calls use the unwrapped success type as
their contextual enum when the expected type is optional or result. The normal
wrapper conversion still wraps the constructed enum after payload checking.

String formatting uses physical triple-quoted lines only when the original
value already ends with a newline; otherwise ordinary escaped literals retain
the unterminated final line. Carriage-return bytes also prevent conversion.

Guard-return alignment only groups plain boolean guards. Extraction guards
with explicit binders stay with the general `on` emitter, which preserves
bracketed payload bindings when collapsing single-return blocks.

LLVM dynamic-array slicing uses function-entry slots for the data pointer
and count. Each evaluation refreshes both values, including the empty-array
case, without growing the stack across loop iterations.

LLVM and C pattern binders for void optional/result success payloads retain
their semantic binding without allocating or storing a payload. Debug
materialisation must not introduce `alloca void`, and generated C must not refer
to absent void payload fields. Success/failure dispatch still evaluates the
subject once and selects branches normally.

Missing-return validation distinguishes explicit `void` from value-producing
return types. Both implicit and explicit `void` bodies may fall through; HIR and
the backends emit the normal void exit and deferred cleanup. Optional/result
types with a void success value retain their existing implicit-success rules.

Qualified generic literals use the same AST/CST literal path as bare types;
indexing a call result remains ordinary indexing so missing extraction-arrow
hints stay intact. Scoped module aliases retain their lexical binding during
type-annotation resolution. Resolving an imported generic can append declaration
rows, so alias classification reacquires its declaration by index afterwards.
Associated calls retain the selected declaration as well as the specialised
symbol for HIR lowering. Rechecking an outer loop body preserves cached inner
value-loop types rather than replacing them with `void`.

Qualified generic lookup resolves module exports to their declaration kind and
source declaration before specialization. Type applications accept both bare
symbols and module-member targets; expression-parsed bracket applications share
the same argument-list resolver. Qualified type aliases, literals and associated
calls therefore retain the original generic template identity. Generic calls
and explicit function values similarly instantiate a qualified exported function
using the existing imported-generic path. Reference resolution marks brackets
as type arguments only for generic exports rooted in a module binding, preserving
ordinary indexing of exported array values. Export tables still control visibility.
HIR lowers qualified generic functions to declaration/import references, retaining
the selected specialization symbol for both direct calls and explicit function
values so LLVM and C generation reuse the existing generic-function lookup.

Associated-call target resolution uses the qualified type resolver rather than
only the bare type-symbol resolver. This lets `name.Type.init(...)` resolve a
public type through `name :: use module` before selecting an associated
function. The existing imported method table and target-type matching perform
selection, and module export and method visibility checks remain in force.

Loop result inference and loop-`else` validation share a target-aware value-break
search. It follows explicit labels through nested loops, blocks and expression
operands while keeping unlabelled breaks with their nearest control target.
Nested loops and expression blocks shadowing the requested label stop that
search, as do function and deferred-body boundaries. A worklist visits nodes in
source order without adding C recursion for deep operands. Inference merges only
the collected target's values; presence checks use the same walk and stop at the
first match. This fixes labelled outer loop results being inferred as `void`
when their value-producing breaks occur inside nested loops.

Condition-style and C-style `for` loops infer their condition without forcing a
boolean payload type. Both semantic paths validate the same truthy types as
logical negation: bool-compatible values (including boxes), optionals, and
results. LLVM boolean coercion tests the optional/result discriminant against
the success variant instead of interpreting the payload as a boolean. Generated
C already uses the corresponding presence/success tag test. Both statement and
value-producing loop paths evaluate the condition once per visit and retain
normal `again`, `break`, and exhaustion/`else` behavior.
Ownership validation treats condition storage as borrowed because checking its
tag does not copy an arena-bearing payload.

Enum parameter metadata records whether each discriminant was explicitly
assigned. Interning, imports, and materialisation preserve this flag. Sema
allows a payload-free explicitly numbered variant (including unannotated
constant aliases) to acquire a concrete numeric context, checking integer
ranges as for literals. Its natural type remains the enum type. HIR lowers
such contextual uses to numeric integer literals, so both backends use the
existing numeric constant paths without implicitly converting runtime enums.
Compound-call selection recognises these numeric candidates but prefers a
candidate accepting the natural enum type over one requiring conversion.

Assignment validation follows by-value field and fixed-array index paths back
to their root binding. Both value parameters and constant bindings prohibit
writes to their own storage, including imported constants resolved through
module fields. Pointer dereferences and indexing through pointer-backed views
stop this traversal: binding immutability does not make borrowed storage
immutable. The existing invalid-assignment diagnostic points at the root name.

Untyped integer constants remain untyped in bindings and can adopt concrete
integer or floating-point contexts at each use. Sema handles compatibility
and operand typing; LLVM lowering converts integer constants and expressions
to floating-point operands for declarations, calls, returns, and comparisons.
Float-to-integer conversion still requires an explicit cast. Boolean literal
tokens are exclusively `yes` and `no`; `true` and `false` are identifiers,
with no predefined values. The AST, CST, formatter, and LSP share this lexer
classification.

Windows console control registration passes a typed `fn` value directly to
`SetConsoleCtrlHandler`. A `^fn` parameter with `^control_handler` instead
passes the address of a function-value slot, which is not a callable entry
point. Native Nexus shutdown tests exercise registration, callback delivery,
and removal in LLVM and C output.

On Windows the direct LLVM linker includes `legacy_stdio_definitions.lib` with
the SDK/CRT libraries. Nerd FFI declarations call symbols such as `vprintf`
directly, so they need the out-of-line definitions normally supplied through
the C headers. No C compiler driver is involved in native Nerd linking.

The generated host entry wrapper calls Nerd `main` with its actual semantic
integer return width, then sign-extends, zero-extends or truncates to the host
32-bit process status. Calling an i8/i16 main as i32 leaves upper return-register
bits undefined on Windows; POSIX's low-byte exit status can hide this bug.
Both console and windowed entry wrappers use the same conversion, including
entry points accepting command-line arguments.

Windows direct LLVM debug builds embed DWARF in the executable via
`lld-link /debug:dwarf`. Installation checks inspect source line tables with
`llvm-dwarfdump`; CodeLLDB stepping checks validate their usability.
C output names replace the requested output root's extension directly, before
any Windows executable suffix is appended, so `--cgen -o program.c` stays
`program.c` rather than becoming `program.c.c`.

C output creation on Windows retries only sharing and lock violations for at
most 50 ten-millisecond waits. Repeated C differential/front-end runs can race
with external readers of the preceding output. Other open errors fail
immediately; persistent locks still diagnose failure and preserve the old
file. The C CLI regression holds a native read handle to test both temporary
and persistent sharing violations without relying on scanner timing.

This document is the high-level map of the current codebase. It points at the
main subsystems and tells you where to read next.

Sema validates noncopyable arena storage after type inference and while checking
concrete generic function instantiations. Stored value reads whose type contains
an arena produce diagnostic 0370. Address-taking, field/index projection,
assignment destinations, collection views, tag-only inspections, and pointer
method receivers borrow storage instead. Aggregate containment stops at pointers and views; fresh
construction and fresh function results remain valid. Pattern binders are also
checked because extraction can introduce implicit loads without value AST nodes.

A local initialised from a call that returns no value (`x := f()` where `f` has
no `-> Type`) produces diagnostic 0371 instead of the generic 0306 "invalid
variable type `void`". `sema_call_definition` traces the callee (top-level,
imported, FFI, nested or method) to its declaration, and the diagnostic shows
the signature as a second snippet via `error_add_definition`.
Both backends consume the same checked HIR; no arena move or runtime ownership
tracking is introduced. C emission compares enum value patterns by tag, matching
LLVM; it does not generate equality for unrelated, potentially noncomparable
payloads.

For unknown-name diagnostics, Sema examines the current module's deduplicated
direct imports and their already-loaded semantic declarations. Matching private
declarations contribute per-module `pub` suggestions through the error helpers;
type diagnostics filter out value declarations. Diagnostic discovery neither
loads new modules nor follows transitive imports or re-exported declarations.

Optional `?T` and result `T\E` types are semantic built-ins. Sema interns them
as flagged tagged-sum types with private variants; HIR contextualises
presence/success/error construction and has a dedicated propagation node. The
LLVM backend uses the ordinary enum tag-plus-payload layout and emits the early
return path for propagation, including deferred cleanup.
Sema also diagnoses propagation at the postfix `?`: when the enclosing function
has no matching optional or result channel, the diagnostic names the propagated
failure type and suggests a compatible enclosing return type.
Imported record mappings retain the source alias as a symbol in the destination
lexer. Diagnostic rendering prefers a local alias, then this preserved name,
including across transitive imports and inside composite types. These names are
diagnostic metadata and do not affect structural type identity or layout.
Recursive semantic type rendering isolates nested names in temporary arenas
before appending them, keeping composite diagnostics such as
`^PixelLayer\GfxError` contiguous and source-accurate.
Inference saves and restores the nearest expression block's expected value type
for return diagnostics. A whole return-operand mismatch can suggest `break` if
the value fits that block, or its type is still being inferred. The hint excludes
nested function bodies, call-argument errors and intervening loops, where an
unlabelled break would target the loop. Function returns retain their semantics;
this context only selects diagnostic help text.
Parser recovery and semantic index checking recognise the extraction-shaped
`on value[payload]` mistake, including an empty branch body, so diagnostics can
point to the binder and suggest the required `=> [payload]` syntax instead of
blaming the closing brace or reporting that a result is not indexable.

Error-channel pattern branches require a result subject (`STF_Result`). Sema
rejects these branches for plain values and optionals before checking their
payload patterns. `AstOnBranch.error_token_index` preserves the postfix `!`
location even when the parser strips an `AK_ErrorInject` wrapper, so diagnostic
0369 highlights the marker, reports the subject type, and suggests removing
`!`. Separate error tables use `U32_MAX` for this token and receive a hint to
move the match to the first pattern table.

The parser provisionally creates implicit binders for bare-identifier `on`
subjects before their types are known. Sema retains these only for branches
that extract a payload. Boolean branches and optional absent branches resolve
references back to the original subject, preserving assignments and mutability
checks. Otherwise, updates such as `on ready => ... else { ready = yes }`
would write a branch-local copy and leave the surrounding state unchanged.
Bare failure handling normalises `subject else ...` to an ordinary extraction
with a private success binder. Sema excludes the failure handler from payload
unification. A private binder snapshots the whole result or optional, and the
parser appends a marked ordinary propagation node inside the handler scope.
The old omitted-success `on ... else` and `on ... else?` syntax is rejected;
full `on ... => ... else ...` extraction remains unchanged.
An `on` subject admits handler precedence, stopping before assignment. Its
`=>` separates the handler expression from the branch. Unbraced branch bodies
continue to reserve `else` for their enclosing `on`; parentheses or another
delimited expression allow a handler in that position.
The formatter passes the enclosing indentation into `on` subject rendering,
including logical-chain operands, so parenthesised bare handlers keep their
bodies and closing braces aligned inside loops and nested blocks.
LLVM always materialises `on` subjects and guards even when the enclosing
statement discards its result. Letting discard mode reach a nested handler
expression drops its success value and produces an empty boolean operand.
This reuses propagation channel checking and cleanup without reevaluating the
subject or forwarding a modified subject variable. Unreachable synthetic
propagation is omitted from HIR after an explicit exit. Synthetic locals are
excluded from LSP completion.
Lazy fallback `subject \ default` normalises to ordinary `AOK_Extract`
branches with a private success binder and `AstOnInfo.fallback`. Sema fixes the
branch context to the source's success type, including literal range checks;
the failure branch produces a replacement value. `CK_Fallback` preserves the
source spelling, high precedence (between multiplication and prefix), and
right associativity for formatting. Existing HIR extraction and LLVM/C
branching evaluate the subject once and execute the fallback only on failure.
Like extraction shorthand, a void success omits the binder and value body.
Token-based formatter recovery asks the CST parser to mark result type tokens;
it keeps `T\E` adjacent and spaces expression `\` even in malformed code.
HIR marks shorthand failure branches as statement handlers. LLVM emits them as
ordinary blocks and the C backend temporarily removes the extraction value
target, so handler `break`/`again` resolve to surrounding control flow. A `void`
success payload requires no binding or value-producing block. The CST retains
the omitted success arm and `else?` spelling for formatting, including wrapped
call subjects.

The C backend converts untyped `nil` to an absent optional before considering
payload promotion, including when evaluating omitted default arguments.

For deeper implementation notes, use these companion documents:

- [../compiler-pipeline.md](../compiler-pipeline.md)
- [../error-system.md](../error-system.md)
- [../type-system.md](../type-system.md)
- [../lsp.md](../lsp.md)
- [../testing.md](../testing.md)

## Runtime platform boundary

`data/nrt.c` owns byte/string primitives and decimal integer conversion; Clang
`no_builtin` on the byte loops prevents optimisation from restoring libc calls.
Variadic cursors use the same tracked allocator as other runtime allocations.
On Linux x86-64/AArch64, a private inline-assembly syscall bridge implements
virtual-memory reservation/commitment/release, descriptor I/O, terminal detection,
fatal status-127 process exits and SIGABRT delivery, interpreting kernel negative error results
without accessing libc errno. Output retries EINTR and partial writes; other
errors end the void output operation. Line input uses a process-wide lock and
single-byte CR pushback, not libc FILE state or bulk read-ahead. Linux diagnostic
formatting uses a 256-byte stack buffer and the private `%s`/`%u`/`%llu`/`%zu`
vocabulary with widths/left alignment; unsupported conversions emit an explicit
marker rather than misreading varargs. It allocates no runtime heap/arena storage,
so leak reporting can retain the bookkeeping lock. User variadic formatting is
separate and remains hosted.

Other platforms retain their native paths. The public Linux syscall API is
unchanged. The signal-abort helper uses the kernel's 64-bit signal set and
zero default action, not libc's signal layouts. It unblocks and signals the
calling thread, then restores default disposition and retries if necessary.
The hidden `__stack_chk_fail` compiler-ABI hook reports corruption through that
path; its own entry has no stack protector to avoid recursive failure. Ordinary
stack protection stays enabled. The executable runtime seeds its own guard from
AT_RANDOM and installs TLS before protected callbacks/main can run; hosted
objects retain the foreign host's guard/TLS.
Linux executables first use `nrt.exe.o` (`NRT_LINUX_EXECUTABLE=1`,
`NRT_FREESTANDING=1`, local-exec TLS and strong stack protection).
`data/nlinux.h` owns entry, PT_TLS initialisation/alignment, kernel threads,
futex mutexes/conditions, errno/socket wrappers and PATH execution.
`data/nmath.h` supplies native maths, with full-range Payne–Hanek reduction.
`data/nfmt.h` supplies exact-coefficient decimal/hexadecimal float and scalar
variadic formatting. All three are embedded with the runtime in C output.
Linking uses fixed-address ET_EXEC, section collection and as-needed libraries;
actual DT_NEEDED or unresolved foreign calls trigger a fresh hosted PIC/CRT
link only for source FFI requirements. Compiler/runtime-only dependencies cannot
trigger libc fallback, and no startup switches are exposed. C options use a
conservative callable-reference query for that policy.
A separate per-profile libc-free gate runs LLVM/C debug/release programs and
checks no interpreter, DT_NEEDED or undefined symbols; native bootstrap probes
check constructors, over-aligned fresh TLS, worker exits and actual canary failure.
Library/object runtimes retain hosted lookup and no executable entry. Manually
compiled C without the recommended options remains hosted.
See [toolchain setup](../toolchain.md#experimental-linux-libc-removal).
`build/test_runtime_foundation.py` checks primitives, Linux I/O/fatal-exit
behaviour and the partial undefined-symbol boundary for embedded normal/PIC
objects. Fatal Linux runtime exits do not flush foreign FILE buffers or invoke
foreign `atexit` callbacks; normal hosted return still does.

## C output

`src/compiler/cgen/cgen.c` implements the optional HIR-to-C backend. It consumes
the checked whole-program HIR and semantic type tables, canonicalises C types
across modules, and emits forward declarations before function bodies. Separate
arenas own output, function bodies, declarations, and temporary names. Generated
C embeds `data/nrt.c` and `data/ncg.c`, so generation works after installation
without access to the compiler source tree. LLVM remains the default backend.
`build --copts` is an artifact-free query after whole-program checking: it reuses
the backend's library filtering to print Clang arguments on one space-separated line. It can
also accompany C generation. C object/library modes omit the executable entry
point, emit validated root C exports, and initialise modules through a library
constructor. The static-library options describe object compilation; archiving
is a separate tool invocation.
C layout identity is separate from semantic type identity so generic dispatch
can distinguish, for example, slices of different element types. Expression
temporaries preserve evaluation order; explicit exit cleanup handles `defer`,
boxes and varargs. Differential tests compile the generated C at two optimisation
levels and compare execution with LLVM. See
[../compiler-pipeline.md](../compiler-pipeline.md) for the backend contract.

## Overall Shape

The repository contains:

- `src/core`
  Low-level utilities shared by almost everything else.
- `src/object` and `src/table`
  Shared data helpers built on `core`.
- `src/cli`
  Schema-driven command-line parsing.
- `src/compiler`
  The compiler front end, HIR, LLVM generation, error system, and commands.
- `src/lsp`
  The language server built on the compiler front end and CST.
- `build/test.py`
  The repository regression test runner.
- `src/compiler/cmd_test.c`
  Source-test discovery and generated runners. Its lightweight boundary scanner
  skips ordinary, packed and triple-quoted literals before interpreting braces
  or test declarations, including literals inside test-only declaration blocks.
- `data/nrt.c`
  C implementation of runtime helpers linked into generated executables.
- `tests`
  Language, error, formatter, and LSP test inputs.

The main executable entry point is [src/nerd.c](../../src/nerd.c).

## Reading Order

For most compiler work:

1. [src/nerd.c](../../src/nerd.c)
2. [src/compiler/compiler.h](../../src/compiler/compiler.h)
3. [src/compiler/build/front/front.c](../../src/compiler/build/front/front.c)
4. [src/compiler/build/back/back.c](../../src/compiler/build/back/back.c)
5. the subsystem you are changing

For editor tooling work:

1. [src/lsp/lsp.c](../../src/lsp/lsp.c)
2. [src/lsp/document.c](../../src/lsp/document.c)
3. [src/lsp/hover.c](../../src/lsp/hover.c)
4. [src/compiler/cst/cst.c](../../src/compiler/cst/cst.c)

For tests:

1. [tests/README.md](../../tests/README.md)
2. [docs/testing.md](../testing.md)
3. [build/test.py](../../build/test.py)

## Execution Flow

CLI build/check/run commands own the transient progress session in
`src/compiler/build/progress.c`. Front-end phase scopes and LLVM tasks publish
bounded, copied labels under the core output mutex; they retain no compiler
arena pointers. HIR/LLVM totals are published only after the module graph is
known. External tools have activity scopes, not estimated percentages. Counts
describe successful phase invocations, including any retries or reparses.
Import discovery publishes the first parent edge before scheduling parser work;
shared dependencies retain one acyclic display path. A bounded 1024-module table
retains queued and completed work. Active nodes, ancestors and recent work fill
the viewport, with rotation and explicit hidden counts when it is crowded.
Thread-local scope tokens assign reusable concurrent worker lanes, so nested
scopes do not inflate the worker count. Declaration inference publishes a copied
name for the active scope and clears it at the end of the pass.

A joinable renderer refreshes at most every 80 ms after a 250 ms delay. All
compiler workers finish before session teardown. The core output hook clears
and suspends the display under the same mutex before diagnostics or dumps can
write. The renderer never invokes core formatting/allocation or compiler code.
It sanitises control bytes and directional formatting, preserves valid UTF-8
filenames and clips whole codepoints using the Unicode cell-width helpers. It leaves cursor
visibility/input modes alone, restores Windows output mode and clears on normal
completion or handled interruption. Captured/LSP/test compiler calls do not
start sessions. `NERD_PROGRESS=0` disables the CLI display.

Impl member collection recognises `Self` and a structurally identical spelling
of the impl target in receiver and factory annotations. After bindings and
dependency order are available, method classification resolves concrete aliases
and checks record declaration origins across imports, rather than accepting
unrelated records whose layouts have been interned together. Generic signatures
retain syntax-level target relationships while concrete portions are resolved.
Unrelated members fail at their declaration; trait signature diagnostics take
precedence over the ownership check.

Associated calls bind generic parameters from actual arguments before checking
the substituted parameter types. Their two-pass argument scan handles ordinary
arguments before contextual casts, and resolves the return during instantiation
after those parameters are known.
Factory target matching follows aliases to their defining declarations across
modules, preventing a generic factory with an identical record layout from
capturing an alias-qualified call. Method hover follows imported declaration
metadata before rendering the signature in its defining module.

The VS Code debug adapter associates child variable references with the parent
stack frame, including references returned by aggregate evaluation and synthetic
array/enum expansion. Nested dynamic-array fields therefore retain the frame
needed for header and element evaluation. Header watches and expansions share
the padded native layout: count at payload minus 24 bytes, capacity minus 16.

HIR assigns expression-body source locations to their synthesised return
statements. LLVM uses the same statement marker path as explicit returns, so
parameterless expression-bodied functions retain call and return locations.
Missing call locations can make LLVM discard debug metadata for the entire
combined module, including unrelated imported functions and the entry point.

The formatter measures compact plex-literal candidates at their destination
column before collapsing multiline input. Nested candidates are measured in a
flat mode to avoid repeated recursive width measurement. Declaration grouping
and array-row alignment use the resulting layout so a second formatting pass
produces the same output. Comments and blank field groups prevent compaction.

The CST parser releases partially collected plex-literal field lists before
recovering from an incomplete field, so formatting unfinished source does not
leak compiler allocations.

Braced branch heads can name either a typed plex pattern or an enum payload.
Their existing `AstPattern.c` slot retains the complete possible type spelling
as a syntax node. Sema disambiguates from the subject type and records the
result in `pattern_type_indices`; HIR lowers a record interpretation directly
through its nested plex pattern. This keeps `Mob { name }` valid as a branch
head without changing enum payload syntax or mutating the parsed AST.

LSP import navigation and import ranges share a token-range helper that follows
only source-visible dotted components. Grouped import prefixes are not counted
again when finding a leaf's end. Member rename keys fields and variants by their
declaration path and token offset, follows imported and generic owners, and
uses source annotations before materialised structural type IDs. This avoids
renaming unrelated members when record layouts have been interned together.

The `nerd` executable is mostly orchestration:

1. parse CLI input
2. build a command-specific config struct
3. run compiler, LSP, or test commands

The build CLI treats existing filesystem paths and `.n` arguments without a
Nerd declaration separator (`::`) as source files, including missing filenames. File loading happens in the shared
compile command before lexing; missing files report their path instead of parsing
the filename as an inline snippet. Other build arguments retain inline-source
support. Check and run use the same missing-file wording; directories receive
an explicit expected-file diagnostic.

The compiler front end currently runs:

1. lexing
2. AST parsing
3. pruning of unreachable imported declarations (executable builds and
   `check`; see below)
4. semantic analysis
5. HIR generation

The back end currently runs:

1. optional save of generated HIR
2. LLVM IR generation
3. optional save of generated LLVM IR
4. release IR optimisation through `opt`, followed by `llc` object generation
5. linking with the embedded Nerd runtime through the platform LLVM linker

Both `opt` and `llc` receive the same explicit native target triple, selected
from the compiler's architecture and host OS (x86-64/AArch64 on Linux, Windows
or macOS). `opt` must select the target data layout before optimization;
otherwise its generic layout can disagree with `llc` about aggregate field
offsets. This caused release-only corruption of Pixels' layer data pointer.
The headless pixel-layer regression runs allocation, painting and cleanup in
debug/release mode through the production toolchain, including parallel renders.

`nerd doctor` checks the LLVM executables and host SDK, then exercises this
pipeline with a temporary executable. Nerd does not invoke Clang; C emission is
an independent compatibility output. See [toolchain setup](../toolchain.md) for
host dependencies and [the pipeline](../compiler-pipeline.md) for artifact policy.

On Windows, `nerd doctor` lets the real LLVM link/run probe validate SDK and
CRT availability. An unset `LIB` permits linker discovery and is not itself a
missing-dependency error; an explicitly invalid library path still fails the probe.

Every non-core module receives semantic proxy declarations for every public
export from `mods/core.n`; there is no symbol-name whitelist and no explicit
source import. The executable backend locates core's private lifecycle functions
by their owning module and generated function indices. Its host entry wrapper
runs module global initialisers, `core_init`, user `main`, then `core_done` on a
normal return. Debug runtime shutdown releases core-owned storage before walking
the live heap and arena lists and reporting leaks to standard error.

## Important Architectural Rules

- Keep the AST syntax-only.
- Prefer semantic side tables over larger AST nodes.
- Keep compiler stages explicit rather than smearing semantic logic into the parser.
- Keep renderers stable for tests and keep dumpers human-oriented.
- Treat `ErrorInfo` as the source of truth for diagnostics rather than terminal text.
- Emit fixed-size LLVM local and scratch `alloca` instructions through the
  entry-block allocation helper. An `alloca` emitted in a repeated basic block
  consumes more stack each time that block executes.
- The LLVM addressed-local prepass must traverse control-flow scrutinees as well
  as their branches and guards, so locals whose addresses are conditionally
  used are materialised and initialised on every path. Large by-value record/tuple
  fields, large or dynamically indexed arrays, fixed-array slices and data pointers
  also require this prepass. Implicit address materialisation must not initialise
  shared storage inside a skipped short-circuit operand or branch.

## Key Data Products

- `Lexer`
  Tokens, symbol handles, and source mapping.
- `Ast`
  Compact syntax tree nodes.
- `Sema`
  Semantic declarations, type rows, dependency edges, and AST-indexed side tables.
- `Hir`
  Semantically checked lowered program used by the executable backend.
- `LLVM`
  Generated LLVM IR text and backend lowering state.
- `Cst`
  Concrete syntax tree used mainly for formatter and LSP tooling.

The tooling CST accepts an accidental C-style statement terminator inside a
block so the formatter can remove it while retaining structured layout for the
rest of the block. The compiler AST remains authoritative for rejecting that
semicolon as invalid Nerd syntax.

Formatting stays close to linear in file size. Per run, the formatter builds a
line-start table (line/column lookups are binary searches rather than scans
from the file start), finds comments and tokens by offset with binary searches,
and precomputes CST statement ownership (`FormatOwners`: the lowest owner of
each node and the blocks enclosing it). `build/test_format_scaling.py` guards
this with a large impl of commented methods.

The CST retains the error postfix (`!`) on branch patterns, including error
binders, wildcards, and braced enum payloads. These valid result matches use
structured formatting, preserving normal array layout elsewhere in the function.

String formatting preserves decoded bytes. Literals containing carriage returns
stay escaped rather than being converted to physical triple-quoted lines, whose
CRLF is normalised by the lexer. This matters for protocol strings such as
Telnet's CRLF terminator, including a standalone CR without LF.

When a code block cannot be parsed as CST, the formatter retries regions at
line-leading top-level declaration boundaries with balanced delimiters. Valid
neighbouring declarations still use structured formatting, including function
parameter alignment; consecutive valid regions stay together for declaration
alignment and import sorting. Only the damaged regions use token-stream
formatting. Recovery does not guess declaration boundaries inside unclosed
delimiters. Comments and malformed tokens remain present, and error-recovery
fixtures check that formatting is idempotent.

Sema records the expected type of each checked `on` pattern in an
AST-pattern-indexed side table. Nested payload patterns therefore retain their
own contextual type independently of the outer scrutinee, which editor features
can use for enum completion while a branch pattern is being edited.

When a value-producing `on` consists of ordinary braced statement branches,
Sema diagnoses the void branch at the `on` expression instead of allowing the
later variable-storage check to report a void local. Value-bearing braced
branches must use the `${ ... }` expression-block form with `break <value>`.

Token-stream recovery keeps error injection (`!`) and propagation (`?`) attached
to a preceding closing payload brace. Inserting a newline there can turn a
returned error payload into a success expression followed by a different
statement. The payload-postfix formatter regression checks the recovery path
and idempotence; the bounded networking example checks formatted execution.

Expression-bodied functions wrap long returned record literals into aligned
multiline fields. The width includes the declaration name and function signature,
including shorthand conversions from a single-return block and nested functions.

The formatter keeps short boolean `on` expressions on one line. When the full
expression exceeds the wrap width, it places the `=>` and `else` branches on
separate lines, indented once from the line containing `on`, and aligns their
result expressions after the branch markers.

Completion also classifies cursor positions in incomplete `plex` declaration
bodies directly from the open source buffer. Field-name positions suppress the
general symbol fallback, while field-type positions retain only type
declarations; source scanning keeps this distinction available before a closing
brace has been entered and semantic analysis can finish.

LSP document analysis retains declarations, locals, and type facts established
before a declaration-type error. Completion can then use receiver facts already
established at the cursor. Unused-import diagnostics require complete semantic
analysis, since incomplete reference information cannot establish that an import
is unused.

Trait-member stub actions require syntax rather than complete type facts.
Missing-member validation can fail before root declarations are retained, so
trait lookup falls back to checked public exports of loaded unqualified imports
and implicit core. Imported declaration chains are followed to the owning
module before reading method signatures. Stub rendering uses that module's AST
and lexer; existing implementation members are compared by text rather than
module-local symbol handles. No imported syntax or semantic tables are mutated.

Plex literal completion uses the literal's semantic type before falling back to
an explicit type name in source. This supports contextual `{ ... }` and
`^{ ... }` initializers, including nested imported records. Sema records their
known nominal type before checking fields, so a partially typed field name does
not erase completion context. Existing fields are excluded from suggestions.
Enum-pattern completion restricts its brace search to the block containing that
`on` expression's first branch, preventing an earlier match from supplying enum
variants inside an unrelated initializer.

Context-seeding failures also retain semantic products when tooling requests
partial results. A missing-field diagnostic records the known nominal plex type
on the literal and its inferred local, and a failing method-argument seed keeps
the concrete method selection. The analysis still fails: these facts support
hover and field-generation actions, not successful code generation. This keeps
`window := {}; system.apply(^window)` useful while the literal is incomplete.
For methods not reached before the error, hover reuses completion's receiver
matching against retained local types. It skips imported declaration aliases
and declines ambiguous matches instead of choosing a method by name alone. Enum
branch generation uses the same receiver lookup when its scrutinee call has no
semantic facts yet, importing the concrete method signature's return type from
the defining module. This avoids making branch generation depend on successful
validation of unrelated earlier initializers. This enum-expression query
lives in the shared LSP utilities and is also used by pattern-field hover before
walking variant payloads and nested patterns. Branch generation and payload
hover therefore recover their types from the same semantic facts.

If ordinary symbol hover has no semantic result, hover performs a private
analysis that retains facts established before a later declaration-type error.
This recovers local and imported member hover without publishing diagnostics
from incomplete semantic validation.

Local hover resolves declaration tokens directly through each `SemaLocal` as
well as through AST binding and reference nodes. This covers locals such as
`for in` item and index bindings whose declaration tokens belong to the loop
metadata rather than standalone binding nodes.

Integer range membership has dedicated CST, AST, and HIR binary nodes. Sema
contextualises the bracketed range bounds from the tested integer type. LLVM
lowering evaluates the tested value once and short-circuits the upper-bound
comparison when the lower-bound comparison fails. In loop headers, the parser
reserves bare `for name in expression` for iteration; a membership condition is
therefore written in parentheses.

Before unannotated locals are materialised, Sema collects concrete numeric usage
constraints from known call signatures, assignments, return annotations,
arithmetic, and comparisons. A temporary table indexed by literal AST node stores
constraints; traversing local initialisers and tuple projection paths shares them across
aliases. A fixed-point scan propagates newly discovered constraints before
constructing local types and defaulting unconstrained tuple fields. Conflicting
constraints report a type mismatch. Explicit types remain boundaries, and generic
bodies and unresolved overloads are left to their existing inference paths.
Callable signatures are resolved without inferring ordinary function bodies.

The same constraint table records nominal types for targetless plex/union
literals. Pointer parameters pass their pointee constraint through address
expressions, and record field types constrain nested literals and numeric
aliases. These literal targets are collected before local initialisers are
checked, so aliases share a consistent target and incompatible record uses are
reported before either use wins. Ordinary literal checking retains responsibility
for field names, defaults, missing fields, and bitfield ranges.

The tuple expression parser collects child nodes in a temporary array before
appending them to the AST tuple item table. Nested tuples therefore cannot
interleave their entries with the parent tuple's contiguous item range.

Contextual casts reuse the existing eight-byte AST/CST cast record. Omitted
destinations use a missing type index. A named type or count expression in the
single-argument form occupies the extra-expression index; Sema resolves type
names and marks them as type expressions. For `.as(Name, count)`, Sema unwraps
the parsed expression around `Name` before resolving the destination. A non-slice
destination on a pointer is diagnosed at that type before checking the count.
`sema_cast_count_node` exposes the
remaining runtime count to HIR. Usage inference treats casts as boundaries,
so a destination never constrains the source of a conversion. Generic argument
checking defers contextual casts until independent arguments establish types.
HIR retains normal cast operations, or a borrowed slice for fixed-array casts;
the LLVM and C backends therefore share existing conversion rules.

Sema also collects explicit numeric cast targets from compound-assignment
operands. An untyped literal initializer
can therefore adopt a later explicit numeric type without requiring the rest of
the operand to be inferred before loop bindings and other locals are ready.

## File Families

Trait requirement parsing validates that every outer function parameter has a
name. Function definitions and FFI declarations also require names; standalone
function types may omit them. Sema's unused-local validation treats method
receivers like other parameters, including the underscore-name rules. Trait
requirement parameters are signatures rather than runtime locals.
Function and FFI signature parsers collect their parameters in a temporary
array before appending the contiguous outer parameter range. Nested function
parameter and return types therefore cannot interleave their parameters with
the enclosing signature.

- `src/compiler/lexer`
  Tokenisation and source-position helpers.
- `src/compiler/ast`
  Syntax parsing, AST utilities, and AST dumping.
- `src/compiler/sema`
  Name resolution, dependency ordering, constant folding, and type analysis.
- `src/compiler/hir`
  HIR data model, lowering, and rendering.
- `src/compiler/llvm`
  LLVM IR emission.
- `src/compiler/error`
  Structured diagnostics and renderers.
- `src/compiler/format`
  Formatting rules and formatter output.
- `src/lsp`
  LSP message handling and editor-facing features.

HIR expressions that represent implicit runtime work retain the source path and
line of the source construct that caused them. In particular, the synthetic
array expression used to allocate a capacity-bearing dynamic-array local uses
the local declaration location, which LLVM passes to the runtime allocator for
leak diagnostics.

HIR retains source locations for dynamic-array literals too, including empty
literals and literals nested in record fields. Both backends use the literal's
location for its allocation; freeing an outer collection does not free nested
dynamic arrays, whose leaks must still point to their own literal.

Dynamic-array heap storage pads its three-word header to 32 bytes before the
first element. Both LLVM lowering and the compatibility C helper preserve the
allocator's 16-byte alignment across allocation, growth, reserve and pointer
conversions. The former 24-byte prefix misaligned LLVM enums with wide payloads;
optimized Windows Dungeon then faulted on an aligned SIMD store while appending
terminal input events. Regression checks exercise these stores and their values
in debug/release targets at jobs 1/4, including explicit capacity and reserve.

Fixed arrays and slices also implicitly convert to dynamic arrays with matching
element types. Sema accepts the conversion and generic dynamic-array parameters
bind their element type from either source form. HIR retains the actual source
type; the LLVM and C coercion paths call `nrt_array_copy` to allocate a fresh
buffer and copy the payload shallowly. The shared `NrtArray` header is also used
by C growth helpers. The runtime checks payload-size overflow and avoids reading
empty sources. Backend expression emission retains the most recently emitted
expression's source location for allocation diagnostics on these implicit copies.
Dynamic-array literals require runtime allocation even when their elements are
constant, so LLVM excludes them and their enclosing aggregates from static
constant backing generation.

Runtime-declaration discovery includes dynamic arrays nested in aggregate
fields, including unions. LLVM's union and enum storage conversions recognise
dynamic-array handles as pointer values in both directions.

Implicit fixed-array-to-slice call arguments are lowered from the address of the
original HIR array expression. This preserves the language's borrowed-view
semantics and avoids directing mutations through a copied LLVM temporary.
Generic argument inference applies the same fixed-array-to-slice compatibility
while binding element parameters. It defers empty array arguments until other
arguments or the expected return type have supplied their generic element type,
then checks those literals with the substituted parameter type.

Method receivers declared as `^Self` are lowered by taking the address of the
receiver value. When `Self` is a slice and the call receiver is a fixed array,
method resolution applies the normal fixed-array-to-slice borrow first and then
passes a pointer to that slice value. Inside the method, the receiver therefore
retains its declared pointer type; `self^[i]` explicitly indexes the slice,
while `self[i]` uses Nerd's ordinary pointer-indexing semantics.

The AST and CST Pratt parsers use binary `~` for XOR and prefix `~` for bitwise
NOT. XOR retains its former binding power and left associativity; `~=` has
its own `TK_TildeEqual` token and lowers to the existing XOR assignment path,
including atomic read-modify-write operations. Both parsers treat an expression
caret as an unconditional postfix dereference when there is a left operand.
This removes the old lookahead/attachment rules, allowing `p^ - 1`, `p^^`,
`p^[i]` and `callback^(arg)` without extra parentheses. The lexer always splits
`^=` into caret and ordinary assignment, in compiler and formatter modes;
`p^=>...` similarly becomes dereference followed by the branch arrow. The
formatter prints binary `~` with spaces and prefix `~` without an operand gap.

When an expression-bodied function omits its return annotation, semantic
analysis records any postfix `?` failure channel while inferring the body. It
then wraps the inferred success type in the corresponding optional or result
type. Nested expression-function inference saves and restores this context, and
multiple propagations must use compatible failure channels.

Inferred expression returns also unwrap atomic storage to its ordinary value
type, matching the language's implicit atomic-load semantics.

The install recipe copies the standard modules before atomically replacing the
watched compiler executable. The VS Code extension also stages those companion
modules beside its uniquely named server copy. This keeps implicit `core`
resolution independent of the staged executable's location and ensures an
editor-triggered LSP restart cannot observe a missing or partially installed
`core.n` module.

The parser recognises a same-line `arena name` sequence as a reversed built-in
type declaration and reports Nerd's name-first declaration forms. The formatter
preserves that malformed sequence on one line so formatting cannot obscure the
source relationship used by the diagnostic.

While Sema checks a plex bitfield value, it records the root value node, field
symbol, and expected value type as temporary mismatch context. The generic type
mismatch path uses that context only for the root expression, adding the
bitfield note without annotating unrelated errors inside nested expressions.

FFI and intrinsic signatures retain compulsory parameter names in their normal
`AstParam` rows. The ABI-facing semantic function type remains name-independent,
while hover and signature help read the AST names for editor-visible labels.

The multiline-array formatter associates an element's trailing comment with
the separating comma when one is present, or with the element's final token
otherwise. It emits and consumes that comment alongside the reconstructed
element so formatting cannot discard comments between array values.
The token-stream recovery formatter applies the same rule when a later syntax
error prevents CST formatting of the file.

The missing-plex-fields code action resolves an empty literal from either its
inline type annotation or the type of an assignment target. This allows the
action at the cursor in both `value: Type = { }` and a later `value = { }`
assignment.
Function-typed fields use `nil` as their generated default, just like pointer
fields. Both AST-based generation (including callback type aliases) and the
semantic fallback support them, so a missing callback does not suppress the
entire action for an imported FFI plex.

Deferred variable and constant declarations reuse the formatter's compact
header-item rendering. This preserves declaration syntax after `defer` without
routing statement-only CST nodes through expression rendering.

The CST formatter preserves explicit function return annotations and their block
bodies. An independently typed return expression does not prove that its type
matches the annotation: returning a scalar may require widening, optional or
result wrapping. Formatting cannot remove that contract without semantic proof.

Typed plex-literal lookahead, in both the AST parser and the CST used by the
formatter and LSP, recognises a shorthand field followed by `...`
(`Piece { kind ... }`), matching the prefix-literal parser and the formatter's
shorthand field output. Without the CST check, the formatter fell back to
recovered token layout for the whole enclosing block.

Plex bit-field blocks remain grouped in the CST and AST so the formatter can
reconstruct the storage block and align its `:` separators. Semantic analysis
flattens named bits into the record's ordinary member arrays and records
parallel width, offset, and group-start metadata; `_` padding advances the
offset without creating a member. Enum-typed bits store the enum as their
logical member type and keep the block's unsigned integer in parallel physical
storage metadata. The LSP uses the grouped AST for declaration locations,
logical types, and documentation, while semantic member completion sees the
flattened fields.

Semantic dependency ordering excludes a function's references to its own
callable symbol. Function declarations establish that symbol before their
bodies are ordered, so direct recursion is not a declaration-initialisation
cycle. Other self-references continue through the normal cycle checks.

Semantic pointer comparison accepts compatible pointee types, including a
`^void` side, for equality and ordering. HIR retains the ordinary comparison
operation and operand types; LLVM selects unsigned `icmp` predicates for
ordered pointer comparisons.

Generic implementation parameters are parsed from an explicit list immediately
after `impl`, for example
`impl [T] Display for Box[T] where T: Display { ... }`. Keeping declaration
separate from target matching permits parameters used only in member signatures
or bodies, such as `impl [T] Stack[i32]`. Method resolution first binds any
parameters present in the receiver target, then binds remaining parameters from
method arguments before instantiating the member. Callback signatures and pointer
arguments with unbound method parameters are inferred without an expected type
first, then checked against the substituted signature. This permits
`queue.async(^task)` to infer the result parameter through `^Task[T]` rather than
rejecting the concrete pointer against `^Task[<unknown>]`. Concrete parameters
still supply expected types, including integer literals before a generic pointer
argument.

## Range Assignment

Range writes keep the existing AST assignment/slice shapes. Sema validates
root mutability and recursively checks that element values can be duplicated;
`sema_range_assignment_is_copy` shares the element-first compatibility decision
with HIR. HIR emits `HIR_EXPR_SliceFill` or `HIR_EXPR_SliceCopy` as value
expressions, and marks directly participating slice views `slice_checked`.
Both backends evaluate those views and the right-hand value once. Checked
views call `nrt_slice_check` before pointer arithmetic. Fills capture one typed
value in a reusable function-entry stack slot and call `nrt_slice_fill`; copies call
`nrt_slice_copy`, which checks equal counts before `memmove`. No hidden heap
buffer is required. These runtime checks are independent of release mode.

## Related Documents

- [FORMAT.md](FORMAT.md) for formatter rules
- [../learn/Appendix-A-Syntax-and-Pragmas.md](../learn/Appendix-A-Syntax-and-Pragmas.md)
  for the source-level syntax reference
- [build-directives.md](build-directives.md) for build-system metadata
# Atomics

Semantic types represent `atomic[T]` with `STK_Atomic` and retain the element
type in `first_param_type`. Semantic analysis validates scalar/thin-pointer
elements and treats ordinary reads and assignments as element transfers. Sema
attaches an internal operation identity to the inherent methods supplied by
`std.atomics`; HIR therefore contains explicit atomic load, store, exchange,
fetch, and compare-exchange expressions rather than rediscovering operations
from method names. The standard-library declarations carry explicit
`compiler_intrinsic("atomic.*")` identities which Sema validates against an
`atomic[T]` target. LLVM lowering emits the corresponding `load atomic`, `store
atomic`, `atomicrmw`, and `cmpxchg` instruction with the order already resolved
to a compile-time value. Function parameters marked `::` are recorded in the
AST/CST and checked against the constant-expression model before HIR generation.
Their canonical value tuples form specialisation identities; specialised HIR
substitutes the constants and omits them from the runtime ABI.

The LSP keeps editor-facing metadata for compiler-provided dynamic-array,
arena, and atomic methods in `src/lsp/builtin.c`. Hover and signature help share
that catalogue, which supplies call-site parameter names, documentation, and
signatures with the implicit method receiver removed. The same catalogue models
the built-in `arena(...)` construction syntax, since it has no source-level
function declaration from which the LSP could recover parameters.

Signature-help recovery retains declaration-error semantic results, as normal
document analysis does. An unfinished argument must not discard the receiver's
type or turn a bound method into an ordinary function signature. Member calls
retry receiver-aware lookup after source repair; declaration fallbacks use the
source member name rather than a generated implementation symbol. Type-qualified
calls retain their explicitly supplied receiver parameter.

Arena allocation methods carry call-site `@file` and `@line` defaults into
`nrt_arena_alloc`. When a zero-initialised arena is first used, the runtime uses
that metadata while lazily initialising its storage, so leak reports identify
the allocation method call. An arena created explicitly with `arena(...)`
retains the constructor's source location instead.

### Named default arguments

`sema_call_arg_value_node` validates explicit arguments against their source
`AstParam` before unwrapping named assignments. A parameter with a default
requires `name = value` when supplied; positional overrides produce diagnostic
0367. The shared check covers ordinary, imported, generic, and method calls.
Direct aliases retain declaration metadata, while arbitrary function values
without a known declaration retain their full positional function type.
Omitted-default expansion and declaration-order matching are unchanged. Atomic
compare-exchange validation unwraps named arguments before evaluating ordering
constants. Core printing helpers use compound functions with zero-argument and
required-text members to preserve positional printing calls. LLVM import
resolution reads import symbol handles only with the importing lexer, then uses
the source declaration to recover a source-module name. C emission recovers
default metadata from a direct mutable alias initializer while keeping the
actual call indirect, so earlier arguments remain available to omitted defaults.

### Compound functions

The AST records `fn { ... }` member syntax only. Semantic analysis registers
compound declarations, resolves dependency edges, rejects cycles and unsupported
members, and stores a flattened array of concrete declaration indices. It
constructs parameter-only effective signatures, including trailing-default
surfaces, and rejects declaration-time overlaps.

Call and expected-function contexts select exactly one concrete declaration.
Semantic node tables record both that declaration and its lowered symbol; these
tables are also snapshotted for generic caller instantiations. Imported public
compounds materialise local proxies for their signature set while retaining
source-module provenance and private implementation visibility. HIR generation
therefore receives only concrete function types and symbols. There is no HIR or
LLVM compound entity, symbol, wrapper, or dispatcher.

Inferring a function body can import compound overload proxies and grow
`sema->decls`. Call-site inference keeps its result in a stack variable and
reacquires the declaration by index before writing it back. Neither an output
pointer nor a declaration pointer may survive that recursive inference call.
The frontend ownership suite exercises an optional-value `on` expression with
an imported `abort` overload, including AddressSanitizer validation.

### Structural and collection equality

Semantic analysis checks equality recursively for plex fields, tuple members,
enum payloads, arrays, slices, and boxes. Explicit `Eq` methods take precedence
and the same recursive check satisfies generic `T: Eq` constraints. Enum tags
alone do not establish equality when a variant carries a payload. Both backends
compare tags first, then only the active payload, and stop record comparisons
at the first unequal field. HIR marks literal-nil comparisons as presence-only
tests before optional/result coercion so non-comparable payloads remain usable
with `== nil`. LLVM runtime dependency discovery includes aggregate fields and
payloads (for example, nested strings and boxes). Selected custom element methods live in `Sema.equality_methods`, a
compact type/declaration side table. HIR converts these to typed callee
references in `Hir.equality_methods`, so LLVM does not resolve traits itself.
Imported methods are resolved against their source module and imported types.

LLVM retains `slice_eq` for integer and boolean sequences and emits typed,
short-circuiting loops for other elements. Nested comparisons operate on
borrowed element pointers. They do not consume owning boxes. Box comparisons
use `nrt_mem_size` to obtain element counts and distinguish nil from allocated
storage. Box count lowering divides allocation bytes by element storage bytes;
count-based constructors ensure the semantic `usize` type exists for lowering.

The generic-body validator follows receiver `Self`, pointer dereferences, and
indexing to the generic element type. Equality of slices and boxes requires
that element's `Eq` constraint; pointer identity and literal nil checks do not.
Both block and concise generic bodies are validated. Missing-constraint
errors highlight the operator and recommend an explicit `where` clause.

### Module library selection

`module_library_path` centralises library selection for compiler and LSP lookup:
`NERD_LIB_PATH` when defined, otherwise `mods` beside the executable. An empty
configured path disables library search. Explicit imports and implicit `core`
then search the invocation directory, without legacy install or source-root
fallbacks. Bare sibling imports retain their module-relative lookup.

LSP definition requests on import paths fall back to `module_resolve_path`
and return the resolved file at line zero directly. They do not require a
loaded program module view, so an earlier import failure cannot prevent
navigation to another resolvable module (including folder-module `mod.n`).
If that failure discarded the root AST, the request parses the open buffer
without loading its imports and resolves the module path from that scratch AST.

Definition requests for declarations in the open module map both URI and range
through the declaration's source fragment. Folder-module parts share semantic
declarations, but a result type's error declaration can live in `mod.n` or a
sibling file rather than the part under the cursor. In-memory fragment URIs are
preserved; filesystem paths are converted to file URIs only once.

## Receiving Variadic C Calls

AST/CST function signatures retain the final named variadic binder separately
from fixed parameters. Semantic analysis binds it as an `is_variadic` parameter
of opaque `STK_VaList` type. HIR records `varargs_local_index` separately
from the fixed ABI parameter list.
`HIR_EXPR_VaNext`, `HIR_EXPR_VaCopy`, and `HIR_EXPR_VaFormat` represent the cursor
operations. LLVM emits a variadic definition and calls `llvm.va_start` on the
first member of a runtime-allocated `NrtVaList`. The host C compiler determines
`va_list` storage and argument traversal, avoiding hard-coded register offsets.

Copies are linked to the originating cursor. All allocations are released by
`nrt_va_done` after user defers, including early return and propagation paths.
The cursor may be borrowed by Nerd helpers but cannot escape via return,
assignment, addressing, or containers. Formatting uses two temporary `va_copy`
lists and preserves the input cursor. Fixed FFI `VaList` parameters on x86-64
carry `STF_FunctionCVaList` to distinguish native C parameter adjustment.

Runtime linker names consistently use `nrt_`; PIC runtime objects have hidden
visibility. Public root C functions receive plain aliases. Existing public
function bindings provide export-name overrides; generated implementations and
Nerd-only linkage aliases remain compiler-managed. Non-executable builds
validate exported signatures before generating artifacts.

The CST parser buffers each callable parameter list before appending it to the
shared parameter table. This preserves outer parameter names and types when
callback signatures contain nested parameter lists, including variadic callbacks.

Local aliases of built-in types, including `VaList`, are resolved as types.
HIR omits local type-alias declarations because they require no runtime storage.

### Optional/result payload materialisation

`sema_materialise_type` recursively canonicalises enum payload types. When an
earlier enum uses a structurally equivalent plex, this can produce a different
interned enum entry for an optional or result. The new entry must retain
`STF_Optional`/`STF_Result`; otherwise implicit payload conversion and pattern
binding treat the wrapper as an ordinary enum and reject valid initialisers.
The combined `on` runtime regressions exercise both wrapper forms after an
earlier equivalent payload declaration, including LLVM/C differential execution.

Imported default arguments are emitted and coerced using the declaring module's
parameter type before their type indices are mapped into the caller. In
particular, an optional `nil` default must become a zero-initialised tagged value
before that mapping; retagging an unconverted pointer null would produce invalid
LLVM aggregate arguments. The imported optional-default regression covers
functions, methods, scalar aliases and floating payloads.

Signature help finds the leftmost return-type token through result payloads and
applied-type targets, matching hover's source-label handling. This preserves
`bool\Error` and `Container[T]` rather than displaying only `\Error` or `[T]`.
The network readiness signature fixture checks imported function and method
result payloads alongside optional defaulted deadline parameters.

### Fixed loop temporary storage

LLVM range cursors, hidden iteration indices, short-circuit booleans and range
membership results use the entry allocation builder. Their stores remain at the
point of evaluation, so nested loops reuse a fixed slot on each iteration without
changing evaluation order. Emitting these fixed allocations in the loop body
previously grew the stack until function exit, causing overflow in a busy Nexus
readiness retry. The repeated-loop command fixture checks a million evaluations
without optimisation; native Nexus tests force ready-but-would-block I/O.

### Recursive record imports

Semantic record import retains a source-to-destination mapping. Re-entering an
unfinished record through a pointer lazily reserves a stable type index, then
fills it once its fields have been imported. Associated-method receiver imports
back into the original module recover the original record identity. This avoids
stack overflow and missing methods for socket/message ownership cycles. The
mapping is released with its owning Sema. C backend type comparison similarly
tracks pairs along the active traversal and closes repeated pairs, avoiding
exponential rewalking of branching cycles. The imported recursive-record fixture
and Nexus socket contracts exercise both backends.

### Result propagation and imported display methods

LLVM storage extraction treats a `void` result payload as a successful,
valueless expression. Propagating `void\Error` must continue the success path,
including later statements and deferred cleanup. It must not abort block
emission because the payload has zero storage bits.

Functions returning `?void` use the same valueless-success convention as
`void\Error`: bare `return`, a returned void expression, and falling through
the body produce success. `return nil` produces absence, and `?` propagates
absence while continuing after success. Semantic return checking accepts the
void payload in either wrapper. LLVM and C emit the present tag (1) for an
optional void success; ordinary default-initialised `?void` values remain
absent (tag 0).

Interpolation imports the canonical `core.Display` trait on demand when a
non-primitive value needs it. Imported `show` methods are resolved using the
implementation AST from their defining module, and lowered through their HIR
import; their AST indices are not indices into the caller's module.
Checking a `core.Display` constraint also discovers core's public `show`
methods lazily, covering interpolation and generic bounds without `use core`.
The core implementation for `cstr` scans to the first NUL and returns a
borrowed string view; a null pointer produces an empty string.

Plex `use` conversions share `sema_plex_embedding`, which counts embedding
paths (saturating at two) and reports the first subobject on a unique path.
Semantic compatibility accepts directed value and pointer projections, including
transitive, imported and instantiated uses. Unresolved generic payloads do not
qualify for a conversion; normal generic inference resolves them first.
Compound calls keep existing
non-embedding matches ahead of embedding conversions; equal-tier candidates
remain ambiguous. Actual expression types stay intact for backend coercion.
LLVM walks physical subobjects with `extractvalue` for copies or GEP for
pointers, selecting null for an originally null pointer. Assignment stores
coerce to their destination type. Explicit embedding casts reuse that path.
C output represents each nonempty embedded subobject with an anonymous union:
one member exposes flattened field names, and a named member has the embedded
type. This preserves layout and provides typed value/address projections,
including embeddings whose first field is a bit field. The C backend walks the
same arbitrary-depth path and preserves null pointers.

`llvm_record_storage_order` supplies physical storage order to LLVM and C
emission. It stably sorts unannotated plex storage units by descending alignment,
leaving semantic field tables untouched. A direct `use` and a bit-field block
are each one unit. C-layout/packed plexes, tuples, unions and enums retain their
order. LLVM type rendering, constant aggregates, size computation, field-index
mapping and debugger offsets use this order; embedded debugger offsets recurse
into the actual subobject layout. C declarations emit the same order while
retaining logical `fN` names, including in anonymous embedding overlays. Literal
expressions still evaluate in source order. Alignment uses bit-block storage
types rather than the semantic enum type of a named bit field.

Data pointers implicitly satisfy an expected `^void` type, but the reverse
requires an explicit cast. Address-of inference and call-argument context
seeding do not propagate the erased `void` pointee into the operand. A typed
literal such as `^Info { ... }` retains its concrete plex type when used in
a `^void` field or argument. Other typed pointers, function values, and slices
do not gain implicit conversions from this rule.

LLVM emission for statement-form `on` always places its continuation block
after the branch bodies. A return in the final enum branch does not make that
continuation unreachable: earlier branches may complete normally, and a
partial match may select no branch. Emitting `unreachable` there incorrectly
allows optimisation to redirect those paths into the returning branch.

The `undo` keyword reuses the defer CST/AST nodes with a failure-only bit in
`b`, copied to `HirStmt.failure_only`. This preserves the existing statement
ownership and scope traversal rules. Both backends maintain one ordered cleanup
stack. Ordinary scope exits skip undo entries; return emission tests the returned
optional/result tag, and propagation emits undo actions on the failure path
before returning. The return value is evaluated before cleanup. Undo actions
cannot escape the function or an outer loop, propagate failures, or register
other undo actions. Normal lexical scope exit discards undo registrations.

The host wrappers accept `main -> ?void`, `?i32`, `void\E`, and `i32\E`,
with zero arguments or `[]string`. Sema validates the success payload and error
display support and marks `main_status_wrapper` only for executable entry points.
LLVM emits a separate `$main.status` bridge returning i32; the original function
retains its aggregate ABI, including calls from Nerd code. Optional absence exits
1 silently. Presence/result success returns 0 for void or the i32 payload. Result
failure formats E using ordinary built-in/Display machinery and calls
`nrt_report_main_error`, then exits 1. C emission mirrors the conversion. Normal
function defer/undo cleanup precedes the bridge; core shutdown follows display.
The runtime helper writes one `Error: <message>` line to stderr and enables red
only for a capable terminal without nonempty `NO_COLOR` or `TERM=dumb`. Reset
precedes the newline, and redirected output contains no ANSI sequences.

## Compiler performance instrumentation

`NERD_PROFILE=1` emits JSON records on stderr for whole-program front-end module
phases, HIR, module LLVM rendering, LLVM combining, C rendering and each external
LLVM tool. Dependency records include implicit imports. The opt-in probes live
in `src/timing/timing.c` and avoid compiler arenas so active string builders are
unaffected. Thread CPU and elapsed wall time are separate; subprocess CPU and
peak process RSS come from the benchmark runner. Workers capture value-only
records in fixed result slots; the coordinator emits the stream. See
[profiling and benchmarking](../compiler-profiling.md).

Semantic scope predicates query the parser's completed conditional, trait and
implementation tables rather than scanning all AST nodes for each expression.
An empty implementation table rules out an enclosing implementation immediately.
Function-body membership searches backward for an enclosing function start,
which keeps local queries within the nearby function rather than repeatedly
walking earlier functions. Conditional keyword evaluation and disabled-node
flags retain their existing meaning; no mutable scope cache is shared by workers.

Semantic inference and HIR lowering also traverse eager arithmetic trees with
explicit frames. Inference retains the expected type for each parent, derives
the right operand's expectation from the completed left type, and runs the same
result validation and diagnostic logic at each node. Traversal results are not
reused across inference contexts. HIR indices retain recursive postorder. Simple
operators take an allocation-free path; nested arithmetic uses storage proportional
to expression depth. This permits the 6,000-term regression in debug, release and
ASan without increasing the native stack. Other expression forms keep their
existing handling; this is not a universal arbitrary-depth guarantee.

LLVM emission walks nested eager arithmetic/bitwise binary expressions with an
explicit array of traversal frames. Each frame holds its HIR index and the
completed left operand while the right subtree is evaluated. This preserves
left-to-right side effects, parenthesization, pointer arithmetic and temporary
numbering without one native expression-emitter frame per binary operator.
Single operators with non-arithmetic children keep an allocation-free path.
The traversal array is freed on success or failure. Comparisons, range tests,
short-circuit operators and other expression kinds retain their existing
lowering; this does not eliminate recursion from every compiler phase.

The LLVM text combiner uses string hash maps for defined and already-declared
symbol membership, avoiding repeated linear scans as module/function counts grow.
It never iterates those maps for emission: module and line order still determine
output and the first retained external declaration. Maps own their key storage
and are freed after combination.

The LLVM text combiner reuses one line scratch arena per input module. Each
rendered line is copied into the combined output or named metadata builders
before scratch reset. The arena retains capacity for that input's longest line
and is freed at the end of the input, avoiding per-line virtual-memory churn.
Metadata remapping scans for numeric references but appends each unchanged span
in one operation. This preserves the remapped text while avoiding an arena
allocation and shared bookkeeping-lock acquisition for every unchanged byte.
Adjacent references, empty lines and trailing spans retain their old behavior.

Before LLVM emission, the backend builds a program-wide table of function-name
counts. Names come from each function's first HIR binding, preserving the
existing qualification rules: aliases count once, unbound functions do not
count, and repeated spellings within or across modules require qualification.
Counts saturate at two. `ProgramInfo.llvm_function_name_counts` borrows this
read-only table throughout module and sidecar rendering; the backend clears
the pointer and frees the table after successful or failed emission. C emission
and checking do not build it. Standalone HIR rendering without an index retains
the scan fallback. Index construction still resolves canonical bindings by
scanning each module's bindings once per function; repeated conflict queries
now look up the resulting spelling instead of rescanning the whole program.

Immediately before whole-program HIR generation, the front end builds line-start
arrays for source snapshots and mapped fragment buffers. `ProgramInfo` owns the
table; lexer and module layouts are unchanged. Equal buffer pointer/length pairs
share one index. HIR source locations and LLVM local debug locations use
`lex_indexed_offset_to_line_col`, which finds the buffer's index then binary
searches its line starts. Zero-based lines and byte columns, LF handling, EOF
positions and invalid-offset behavior match the original scanner. Fragment
mapping still happens before lookup. Other source buffers and standalone HIR
without a program index fall back to scanning. The table is read-only after
construction and freed by `program_info_done` before source snapshots are
released. Checking does not allocate an index. Entries use 32-bit byte offsets;
external fragments larger than that range retain scanning. Diagnostic, formatter
and LSP callers of the source-only API keep their existing behavior. Storage
grows with indexed line count, including separate fragment indexes when their
buffer views differ from the combined source.

Usage-context local-type inference filters AST node kinds before checking
whether nodes belong to disabled or generic bodies. Those scope predicates
scan AST ranges, so nodes that cannot contribute constraints bypass them.
Eligible nodes retain their traversal order and scope exclusions on every
fixed-point pass. Local-declaration constraints, convergence and final seeding
are unchanged; no inference results are cached.

Declaration collection filters non-declaration AST kinds before querying their
enclosing conditional bodies. Its FFI wrapper search resolves a binding's
payload and compares the exact target node before checking function scope.
These read-only checks avoid repeated AST scans for unrelated nodes while
preserving recursive traversal, first-wrapper selection and diagnostic order.

LLVM rendering lazily initializes three private scratch arenas per module:
temporary values, entry-block text and body text. Global initialization and each
function body reuse this set, resetting cursors before the next body. Declarations
without bodies do not initialize scratch. Entry/body text, including annotated
debug text, is copied into the module output before reset; function-local arrays
are still freed after each body. Debug metadata and module output use separate
longer-lived arenas. The scratch set is destroyed after the function loop,
before export wrappers, and is never shared across module tasks. Committed
capacity follows each arena's largest function in the module, rather than
reserving/committing/unmapping three arenas per function. This trades temporary
high-water retention within a module for fewer virtual-memory operations.

LLVM module outputs use fixed result slots, each with its own arena. The slot
array is fully sized before rendering; LLVM text and any alternate sidecar
render belong to that module's arena. Output paths, runtime glue and combined
LLVM belong to the coordinator arena. Combining copies the module text, so
render-result arenas and borrowed module views are released before writing
combined LLVM or invoking tools. Cleanup tolerates unstarted slots and already
released results. Module order, sidecar writes, timings and initialization-order
collection remain serial. `build --jobs N` dispatches module rendering into
these fixed slots; the default is one job.

Each result slot also owns an `ErrorContext`. A thread-local binding selects
the context used by the existing diagnostic APIs, with a default context for
ordinary callers. Contexts own message scratch, rendering mode, output settings,
last-rendered text and a deferred queue. Arenas are allocated lazily. Capturing
deep-copies diagnostic messages, references, notes, help and source/fragment
snapshots, so queued records survive scratch resets and input-storage release.

LLVM rendering binds the module context, captures diagnostics, restores the
previous binding and replays on the coordinator in module order. Replay consumes
the queue using the destination context's rendering and output settings; cleanup
also handles discarded queues and unstarted slots. The diagnostic renderer still uses the
global temporary arena and must remain on the coordinator. Fatal internal
compiler errors remain immediate process exits. Workers capture diagnostics;
the coordinator alone invokes the diagnostic renderer after joining workers.

Memory bookkeeping uses a statically initialized process-wide lock (SRW lock on
Windows, pthread mutex on POSIX). It protects counters, coherent snapshots and
the debug allocation list/index. Live and peak bytes remain process-wide, so a
block can be allocated, reallocated and freed by different threads after an
ownership handoff. Debug list removal is constant-time using previous/next
links; application-lifetime blocks remain accounted for but are excluded from
leak reports. Headers preserve `max_align_t` alignment for returned pointers in
both build configurations. The allocator releases the lock around libc
allocation calls; an in-flight reallocation is temporarily absent from debug
list queries.

Leak reporting uses libc output while holding the bookkeeping lock, avoiding
recursive allocation through Nerd's formatted-output buffer. Individual blocks
and arenas still require exclusive ownership or caller synchronization. Global
counter deltas include all concurrent work and cannot attribute memory to a
task. A separate set of thread-local activity counters counts events on the
executing thread, including frees and reallocations of handed-off blocks.
Its live/peak fields stay zero; those values are only meaningful process-wide.

`TimingProbe` compares thread-local activity snapshots around non-yielding
work that begins and ends on one OS thread. Nested probes include nested work;
future tasks must not migrate or execute unrelated queued tasks inside a probe.
`timing_probe_finish` returns a value-only `TimingProbeResult` with wall time,
thread CPU time, activity deltas and process-wide live/peak observations. It
does not render output or retain source pointers. LLVM result slots own primary
and optional sidecar records, finished before diagnostic replay. The coordinator
supplies labels/paths and emits records in stable module order. Other serial
callers use the existing finish-and-emit wrapper. Dependency records, human
timing tables and legacy memory-profile output still require coordinator or
serial use. Per-module wall times can overlap with multiple jobs: use their
start/end envelope for render elapsed time, not their sum. `NERD_PROFILE_LOCKS=1`
adds scoped thread-local acquisition counts/timings to enabled probes, preserving
nested settings. Two clock reads measure native-lock acquisition duration;
accounting/conversion occurs after unlock. Disabled scopes perform no extra
clock reads. This intrusive measurement includes uncontended overhead and
scheduler delays, so collect it separately from latency samples. The Windows
performance-counter frequency cache is thread-local to avoid lazy-init races.

Core worker primitives use pthread threads/conditions on POSIX and
`_beginthreadex` plus Windows condition variables on Windows. `Thread` is
zero-initialized storage owned by one coordinator. Its address and callback
arguments must remain stable from start through successful join; do not copy
or move a live thread. Failed creation resets the slot, duplicate starts fail,
and joins release/reset successfully joined slots. Joining unstarted or already
joined slots succeeds, allowing partial-start cleanup. Join failure retains the
handle so callers cannot silently free live worker storage. Workers are never
detached or asynchronously cancelled.

Condition waits release and reacquire the associated mutex. Callers protect a
predicate with that mutex and recheck it in a loop, including a stop predicate
for shutdown. The coordinator wakes stopped workers and joins them before
destroying synchronization objects or task input/result storage. These are
also used by the bounded LLVM task batch in normal builds with `--jobs N`.

LLVM render semantic snapshots own all ten mutable type arrays: types,
parameter types/symbols/values, braced-payload flags, four bitfield metadata
arrays and plex uses. `sema_materialise_type` can mutate these despite its
const parameter. Imported constants and default-argument expressions also use
private snapshots, with default snapshots allocated only when needed. The rest
of the program is borrowed read-only and must outlive every render task.
The internal concurrent-render harness checks serial/worker output identity,
input type-array fingerprints and serial reuse after worker cleanup, including
two workers rendering the same module. It joins all workers before releasing
the emission-scoped name index or input program. Production builds preserve
the same input lifetime until all task workers have joined.

`task_run` dispatches a finite range of task indices. It clamps the requested
execution slots (1–256, including the calling thread) to the task count. One
slot runs inline without native threads or synchronization allocation. Multiple
slots share a mutex-protected next-index counter and fixed stack-owned thread
slots. A condition-variable startup gate prevents any callbacks until every
worker starts successfully. Partial startup wakes and joins started workers
without executing tasks. Callback failure stops further dispatch; active tasks
finish before all workers are joined. No worker waits for another queued task.
A failed join aborts rather than returning with live pointers into stack storage.

`NerdBuildConfig.jobs` flows into `NerdArtifactConfig.jobs`; zero in an internal
configuration means the serial default. `build --jobs N` / `-j N` validates the
range before compilation. Each callback owns one module's arena, diagnostics,
primary LLVM text and optional alternate sidecar render. All parallel callbacks
finish before diagnostic/metric replay, sidecar writes, initialization-order
collection, combining, tool invocation or program teardown. The inline path
processes one result at a time so an early sidecar-write failure still stops
before rendering subsequent modules. Parallel mode may have completed later
modules by then; their results are safely discarded. The current LLVM callback
always completes or raises a fatal internal error; recoverable renderer errors
will need to return failure explicitly before task cancellation applies there.
Profiled parallel builds also capture callback entry/exit points in stable
result slots. After joining, the coordinator emits a scheduler record with
batch wall time, first-dispatch and drain intervals, and summed task dispatch
delays. These intervals include startup and waiting for earlier tasks; they do
not isolate queue-mutex contention or pure native-thread API costs. Startup
failure emits zero completed tasks before the normal error. Single-job mode
retains per-module profiles without a parallel-batch record.

C rendering, tool-option queries and `run` remain serial; `build --cgen` can
use the scheduled front end. There is no automatic memory budget or worker sizing;
the M8 adoption review retains one job by default. Batches with fewer than two
tasks run inline; explicit larger job counts remain bounded by available work.
Source-size thresholds and sharing imported semantic state are deferred because
measurements do not justify default parallel adoption. `build/test_jobs.py`
exercises production CLI parity and failure cleanup, including optional full-compiler
ThreadSanitizer/AddressSanitizer builds.

Record-literal semantic inference copies the enclosing record's type layout
before checking field expressions: recursive inference may grow and relocate
the type array. Keeping a pointer into that array caused a use-after-free
detected by AddressSanitizer on Quill.

### Front-end task ownership

`build --jobs N` also bounds module HIR lowering after all semantic analysis
and line-index preparation finish. Each task owns its module's HIR and captures
diagnostics and phase measurements; the coordinator publishes those records in
module order after joining. Compile-time HIR specialization selection is
thread-local. Foreign symbol interning writes only the destination lexer;
imported symbol reads use existing handles in stable reserved arenas, whose
data pointers and existing strings do not move. Verbose dumps and the legacy
process-wide memory report retain serial lowering. The default remains one job.

The loader can preparse resolved sibling imports into private source arenas and
front-end states. It registers and adopts those results only at their original
depth-first visit, so completion order cannot change module IDs, pragmas,
exports, or the first diagnostic. Pending parse failures are captured, not
printed. Source-loader callbacks, verbose output and legacy memory reporting
keep the serial loader. Cache cleanup also destroys unvisited results when an
earlier module fails. Folder-module expansion uses the parse entry's arena.

For scheduled builds, discovery records the original DFS checking order and
then freezes the registry. Dependency-ready semantic tasks exclusively own
their transitive import closure, including implicit core: generic checking can
append types, symbols and instantiations to imported modules. Overlapping
closures retain DFS order. Disjoint closures use task-local program views and
publish changed module records only after joining. The active type substitution
and semantic scratch arena are thread-local, with scoped task cleanup. Common
core imports currently serialize checking; this deliberately preserves generic
instantiation order rather than promising parallel checking for every graph.

### Pruning unreachable imported declarations

Executable builds (`build`, `run`, `test`) and `check` set
`FrontEndOptions.prune_unused_decls`, which sends even single-job builds through
scheduled discovery. Once every module is parsed and before any is checked,
`src/compiler/build/front/prune.c` finds the top-level declarations of imported
modules that the program could reach, so large generated bindings such as
`std.vulkan` cost close to nothing when mostly unused.

The parser records each outermost top-level item's token and node extents in
`Ast.top_items`. Reachability is a name-based fixpoint over those items: roots
are every item in the root module and `core` (which the compiler references
implicitly), plus every imported item that is not a plain declaration (impls,
uses, tests, build blocks, top-level `on` blocks, traits, globals and constants
whose initialisers contain calls). A prunable constant, function, type or FFI
function becomes reachable when any reachable item contains a symbol token with
its name, in any module. Pragmas stay attached to the item they precede, and
`ffi` blocks are split into one unit per foreign function. The rule ignores
scoping, so it can only keep too much.

Unreachable items are blanked with spaces in a copy of the module source;
newlines are kept, so offsets, lines and columns are unchanged, and folder-module
fragments still view the original text. The pruned modules are lexed and parsed
again, and checking, HIR and LLVM never see the removed items. If the pruned
attempt fails for any reason, the serial retry below runs without pruning, so
failing programs report exactly the diagnostics of a full analysis and a pruning
mistake can only cost time. Errors inside unreachable library declarations are
therefore not reported by successful builds. Library outputs (`--obj`, `--lib`,
`--dll`) keep full analysis because public re-exports can export names that do
not appear in their source; tooling, verbose dumps and legacy memory profiling
keep the serial loader. `NERD_PRUNE=0` disables pruning for comparison.

The coordinator buffers phase records at their original DFS positions. Failed
scheduled attempts discard captured output and retry the original serial loader;
this preserves the first diagnostic even when discovery reaches a later parse
error before an earlier semantic error. Error-only global suggestions also use
the serial retry. Custom source loaders, partial-result tooling, verbose dumps
and legacy memory profiling keep the original serial front end.

### Imported generic identity

HIR keeps the semantic analyzer's selected specialization symbol on generic
symbol references and explicit type-argument indexes. LLVM emission resolves
imported specializations by that symbol's text in the source lexer; type IDs
are module-local and cannot be compared across caller and source tables.
Explicit specializations also resolve as function values, not just direct calls.
The front-end scheduling suite exercises distinct specializations of a shared
import, inferred calls and function values through LLVM and generated C, with
runtime checks at each worker count.

### Automatic worker ceiling (M9)

`build --jobs auto` resolves through `thread_available_cpu_count()` and
`task_auto_jobs()` to `max(1, min(256, floor(logical CPUs / 2)))`. The calling
thread counts as a worker. This opt-in ceiling flows through the existing
front-end and LLVM task paths; batch readiness still limits actual concurrency.
Numeric jobs remain explicit overrides even under restricted affinity. Omitted
jobs remain one until adaptive dispatch and native performance gates pass.

Linux counts the calling thread's allowed CPUs using `sched_getaffinity`, growing
the CPU mask for sparse CPU IDs and large machines. Allocation/query failure
falls back to one (the mask-growth bound is 1,048,576 CPU IDs). Windows counts
`GetProcessAffinityMask` bits, conservatively restricted to its primary processor
group on machines with multiple groups. Other supported POSIX platforms query
online CPUs with `sysconf` when available, otherwise use one. CPU quotas,
Windows CPU Sets/job-object CPU budgets and macOS affinity are not accounted
for; this is not a memory budget. Windows/macOS paths require native validation
before default adoption. The platform-specific Windows behavior follows the
[GetProcessAffinityMask contract](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getprocessaffinitymask).

Core lifecycle tests cover rounding, zero/one-CPU fallback and the 256-worker
cap. Production jobs tests restrict inherited affinity to exercise available-CPU
counts, verify numeric overrides and the unchanged serial default, and compare
LLVM/C output and executable results. M10 adds work estimation and dispatch
thresholds below; shared semantic ownership is unchanged.

### Adaptive dispatch experiment (M10)

Automatic mode retains its CPU ceiling separately from numeric overrides.
`compiler/build/schedule.h` collects saturating work estimates: source bytes for
prefetched parses, AST nodes for HIR, and HIR expressions plus statements for
LLVM rendering. `task_jobs_for_work` limits a batch by its task count, ceiling,
total work and work outside its largest task. Small or dominated batches run
inline. Numeric jobs bypass this policy. Shared semantic closures retain their
existing exclusive ownership rule.

The second opt-in calibration uses grains of 16,384 source bytes, 2,048 AST
nodes and 1,024 HIR nodes. These are experimental policy parameters, not universal
crossover claims or a memory budget. `NERD_PROFILE=1` reports
`scheduler-policy` records with phase, ceiling, selected jobs and work estimates.
Front-end decisions are buffered with phase results so a discarded speculative
load does not leak profile records. Workers still join before publication;
there is no persistent pool. Omitted jobs remains one pending the adoption gate.

Grouped enum payload patterns stop parsing their field list at the current
closing brace before considering a following comma. That comma belongs to the
enclosing alternative list. Explicit payload patterns without binders may share
one branch body; alternatives that introduce payload bindings retain the existing
restriction, since another alternative may not initialize those bindings. The
formatter splits grouped braced payload patterns onto separate lines in block
`on` expressions and excludes these multiline heads from arrow alignment.

Address-of accepts intermediate expressions and named constants as well as
existing storage. It forwards an expected pointer's non-void pointee type into
operand inference, including `^Info { ... }` and contextual `^{ ... }`.
Parenthesized addressable operands retain their addressability. Semantic storage
classification is shared with HIR lowering: existing storage uses `address_of`,
while computed values and constants use `address_of_value`. The latter evaluates
the operand once, coerces it to the concrete pointee type, and materializes a
mutable stack copy in both LLVM and generated C. This distinction prevents
addressing a constant from aliasing its original storage. Numeric pointees are
materialized to runtime types; void, bare nil, types, modules, and bit fields
remain rejected.
LLVM reserves these fixed temporary slots in the entry allocation builder and
stores their values at evaluation time, so loop iterations reuse storage without
growing the stack. Distinct evaluations whose scopes overlap retain distinct
slots.
Arena copy validation uses the same storage classification, so borrowing a
variable remains valid while materializing a copy of an arena-bearing constant
is rejected.
The lifetime guarantee is the enclosing scope; taking the address does not make
the value heap-owned or safe to return from the function.

FFI block formatting emits leading, inter-declaration, trailing and closing
comments through the structured formatter's trivia helpers. This keeps comments
accounted for without falling back to token formatting, which cannot align FFI
parameter continuations. Alignment groups detect blank lines from the previous
signature's end, including when the next declaration starts with `pub`.

Runtime-sized local fixed arrays use `STK_Slice | STF_RuntimeArray` internally.
The flag survives materialisation/import and distinguishes immutable array
shape from ordinary borrowed slices, while retaining collection indexing and
iteration. Type resolution permits runtime lengths only for direct local array
declarations; the bound participates in reference resolution and definite
assignment as a value expression. HIR lowers creation to `HIR_EXPR_RuntimeArray`
with one bound operand. Its `.size` is computed from the captured count rather
than the internal header size.

Block-statement return checking routes through the same return-node inference
as expression returns, so returning a local runtime-sized array is diagnosed
before lowering. Resolving a runtime-sized array also interns `usize`, allowing
LLVM to widen smaller integer lengths even in programs with no imports.

Both backends call `nrt_local_array_bytes` to validate the signed address range
and multiplication overflow before reserving zeroed stack storage. The helper
does not allocate. LLVM emits a dynamic, 16-byte-aligned `alloca` at the declaration.
Scopes containing runtime arrays save the stack on entry and register restoration
before their defers/undos, so all deferred bodies run while the scope's arrays
remain alive. Early exits use the same cleanup path; loops restore their body
stack each iteration. The loop-expression wrapper also scopes header arrays.
Generated C uses aligned byte VLAs within native lexical blocks, reserving one
byte when the logical length is zero; loop headers get their own C block.
Slices and raw pointers borrow this storage without transferring ownership.
The [LLVM stack intrinsics](https://llvm.org/docs/LangRef.html#llvm-stacksave-intrinsic)
provide scope-based reclamation rather than waiting for the function to return.

Assigned-local collection visits deferred bodies as well as ordinary blocks.
Otherwise a variable mutated only by a defer/undo can remain an SSA constant
until the first emitted cleanup, losing accumulated changes across loop paths.
Such locals must have slots from their declarations, including release builds.

LLVM's C-style loop update block resets `block_terminated` on entry: an
unconditional `again` or `break` in the body must not suppress update code in a
separate control-flow block.

The formatter CST parser uses a dedicated loop-body boundary when parsing a
`for ... in` iterable, matching the AST parser. The opening brace (or body
label) terminates the iterable even when the body starts with a typed local
declaration that resembles a plex literal field. This prevents valid loops
from forcing the surrounding file through token-only formatting and losing
field alignment.

LLVM loop lowering retains index slots by value across creation of item slots
and loop-body emission. The local-slot table can reallocate when locals are
added, so pointers into that table must not survive those operations. This
applies to range, iterator, and collection loops, including release builds
whose slot allocation differs from debug builds.

Generic function calls propagate resolved type arguments from earlier call
arguments into the expected types of later arguments, for both local and
imported functions. Once all generic parameters are bound, the parameter
type is substituted before inferring the next expression. This allows
contextual literals such as `fill(items, ^{ field: value, ... })` to obtain
their pointee type from the element type of `items`.

LLVM declaration-based generic calls also match the instantiated function
signature: different specializations share the same template declaration,
so selecting solely by declaration can call a function for the wrong type.

The C backend borrows the original fixed-array storage when lowering an
array-to-slice cast, including a synthesized slice method receiver. Copying
the array before creating that slice would discard mutations made by methods.

Unknown-field diagnostics for plex and union literals include the resolved
target type in the primary message. Semantic analysis supplies the type after
contextual and generic inference, so editor diagnostics also identify the
expected type for anonymous literals and pointer-to-literal arguments.

Type-bearing semantic diagnostics explicitly pass their type text to the active
`ErrorTypeResolver`. Semantic analysis binds this resolver to its declaration
tables and restores the previous binding on every exit (including nested module
analysis). Named types inside compound type text resolve to their original
declaration, following imports and re-exports. Non-type diagnostic arguments
such as field names are not resolved. Each declaration appears only once per
diagnostic. Definition locations are mapped through source fragments before
being stored separately from the primary-source references. Console output
prints a `note` with `path:line:column`; LSP output uses `relatedInformation` with
the declaration's URI and range. Captured diagnostics own copies of definition
sources and messages, so deferred replay does not borrow semantic state.

## Source build configuration

The AST parser recognizes contextual `build { ... }` declarations and lowers
validated entries into `AK_Pragma` metadata tagged `build_entry`. Nested guards
reuse `AK_TopOn`; entries have no runtime representation. Each parsed
`FrontEndState` owns a keyword array initialized from invocation defines and
collects active build entries in source order before local conditional
selection. Semantic checks and dependency discovery use the owner's local
keywords; child module loads retain invocation options so defines cannot leak.
Build guards are evaluated once while collecting settings, preventing later
defines from retroactively enabling earlier configuration entries.

After module discovery, stable topological composition orders native library
paths with every importer before its dependencies, including diamonds. Scalar
`windowed` settings compose in reverse order: local values override inherited
ones, and unresolved sibling conflicts propagate to the root for diagnosis.
An explicit ancestor setting resolves those conflicts. Source fragments retain
the declaring file for paths contributed by folder-module parts.

The backend resolves environment paths only when linking or printing linker
options, deduplicates paths, and quotes platform linker arguments without
mutating ambient toolchain variables. Its temporary path arena is separate
from the command StringBuilder arena. `--cgen`, analysis, object and archive
output do not require link SDK variables. The CST retains a validated build
block token range; its formatter preserves path spelling and comments, and
error recovery recognizes `build {` as a declaration boundary.

`build/test_build_settings.py` checks module isolation, guards, diamond path
order, sibling conflicts, folder parts, lazy environment resolution and actual
native library precedence. Formatter fixtures cover valid blocks and recovery
beside a malformed function. Legacy pragma fixtures remain compatibility tests.

## Windows windowed standard streams

The generated native and C `WinMain` wrappers call `nrt_windows_init_stdio`
before module initialization and the user's entry point. This helper in
`data/nrt.c` preserves valid inherited stdin/stdout/stderr handles independently.
If any are missing, it tries `AttachConsole(ATTACH_PARENT_PROCESS)`; it never
calls `AllocConsole` or detaches from an existing console. Failure to find a
parent console is normal for Explorer launches and produces no diagnostic.

Attachment can change the Windows standard-handle table, so the helper restores
inherited redirections before reconnecting missing CRT streams. GUI startup can
leave `_fileno` at the CRT's special -2 value: guard this before `_get_osfhandle`
and reopen only unusable streams. Each repaired stream owns a duplicated handle
through `_open_osfhandle`/`_dup2`, with temporary handles closed after transfer.
A missing standard handle can be obtained from CONIN$/CONOUT$ only when an
existing console connection is confirmed. Connected console output uses
unbuffered stdio because the Windows CRT does not provide terminal line
buffering; redirected files and pipes retain their normal buffering.

`nerd run` and `nerd test` start the program through `shell()` in
`src/core/shell.c`, which passes Nerd's own stdin, stdout and stderr to it as
inheritable duplicates. A piped stdin is inherited as the pipe itself: copying
it to a temporary file first would wait for the writer to close, hanging a
program that never reads stdin and withholding input from one that does.
`build/test_windows_stdio.py` runs both cases under a pipe that stays open.
Console executables, library initialization and non-Windows startup are unchanged.

`build/test_windows_stdio.py` creates a hidden native parent console and checks
live output before child exit, explicit inherited console handles, mixed
console/file redirection, all-stream pipe redirection including input, and
Explorer-style detached launches with no console allocation. It exercises
native LLVM and generated C output in both debug and release modes, and is
included in `just test`. The Vulkan Just recipe is also checked in a Windows
pseudoterminal; redirected capture alone cannot establish console attachment.

Repository formatting (`build/format.py`, including `just install`) first builds
the current release compiler, then uses that exact executable for Nerd files.
It does not prefer an existing debug compiler or fall back to PATH: either may
predate syntax in the checkout and silently rewrite it through formatter
recovery. A failed compiler build stops the workflow before any source file is
formatted. VS Code also invokes `nerd format`, using its configured executable.

## Atomic initializer inference

Integer literals are range-checked when a concrete integer context is selected.
`sema_literal_magnitude` follows literal/negation/constant aliases, retaining a
`u64` magnitude separately from the sign; the existing `i64` constant folder
cannot distinguish a large positive `u64` from a negative number. Signed minima
are checked as whole negative expressions, including named literal constants;
usage inference must not prematurely narrow their positive operands. After
usage inference, variable initializers are checked against materialised storage
types too, including default `i32` array/tuple elements. Constants remain
untyped until used in a concrete context.

Explicit casts preserve large untyped literal operands in `u64`/`i64` storage
before conversion, avoiding premature `i32` truncation in LLVM. They do not use
implicit destination-range rules; concrete integer arithmetic still wraps.
The atomics diagnostic group covers range errors, while its runtime feature file and
the C differential integer-wrapping probe cover valid boundaries/conversions.

At the entry to `sema_infer_node_type`, an expected `atomic[T]` supplies `T` as
the expression's value context before literal or arithmetic inference runs.
The declared storage type remains atomic. This prevents an untyped initializer
such as `7` from materialising as `i32` before matching `atomic[usize]`, and
preserves ordinary literal validation and explicit-type compatibility.
The same path handles assignments and atomic fields. Regression 349 exercises
these contexts through LLVM and generated C; 350/351 reject oversized literals
and incompatible typed values.

## Typed native callbacks

`sema_type_is_ffi_safe` accepts `STK_Function` through a recursive callback ABI
check. Callback parameters/results must be scalars, pointers, or compatible
function types (with `void` allowed for results). Aggregates are excluded because
Nerd's internal aggregate calling convention is not a general C callback ABI.
Function pointers nested in signatures are also checked, with bounded recursion.
Ordinary function-type matching diagnoses incompatible callback arguments.

Existing HIR and backends already represent these function values: LLVM emits
native pointer values and generated C uses function-pointer typedefs. No new AST,
HIR instruction, cast, or callback trampoline is required. Windows and Linux
thread bindings use their existing `NativeThreadEntry` aliases directly.
`341-run-typed-ffi-callback.cmd` exercises C `qsort` invoking a Nerd callback;
the C differential suite and thread lifecycle harness cover both backends.

## Runtime worker-thread prerequisite

Worker entry wrappers must pair `nrt_thread_init` and `nrt_thread_done` around
user callbacks. The latter releases only the current thread's string builder
and temporary arena and is idempotent. `nrt_core_done` still performs main-thread
cleanup and process leak reporting after all workers are joined. Debug heap and
arena list/index mutations are serialised with a runtime atomic flag; payloads
and arena cursors still require ownership or application synchronisation.
Live-list pointers used by `std.memory.print_leaks` require quiescent workers.

`core.current_temp_arena()` returns the calling thread's arena. The existing
`core.temp_arena` binding is evaluated at each use and also returns the calling
thread's arena; it is not a cached main-thread pointer. No general data-race or
move-safety guarantee is implied.
`build/test_runtime_threads.py` exercises native debug/release runtime allocation,
cross-thread frees, arena tracking and per-worker cleanup before process exit.

Objects allocated in a worker's temporary arena must not outlive worker cleanup.
Use explicit owned storage when transferring results across threads; do not infer
whole-library thread safety from runtime bookkeeping locks.

## Imported constant evaluation in generated C

HIR distinguishes `HIR_VALUE_Constant` expression bindings from mutable
`HIR_VALUE_Global` storage. Generated C expands constant expressions at each
reference, including imported and module-qualified references, matching its
local-constant path and LLVM. Only mutable globals receive module initialisers;
unused constant expressions must not introduce startup side effects.

`cgen_binding` evaluates an imported constant in the defining module's type/HIR
context and restores the caller afterwards. Each expansion receives distinct
local names and separate local-type, cleanup, target and override bookkeeping,
so an `on` payload binder cannot overwrite a caller local with the same HIR
index. Temporaries remain in the enclosing generated function's declaration
scope. `tests/cgen/imported-constant-calls.n` compares repeated calls, aggregate
constants, qualified references, one-time mutable initialisation and binder
isolation against LLVM at both C optimisation levels.

## Public mutable declaration formatting

Standalone mutable declarations carry visibility independently of their type
and initializer. Both top-level and guarded statement formatting must emit the
`pub` prefix and include it in wrap-column accounting, just as grouped variable
formatting already does. The regression checks typed, inferred, zero-initialised,
undefined and guarded declarations alongside constants and private declarations.
See `tests/format/modules.f` for the idempotence regression.

## Imported mutable globals in LLVM

Mutable imports resolve through declaration provenance to their defining HIR
value. Reads, writes, addresses and calls through mutable function pointers use
that storage; they must not take the constant-expression expansion path.
Standalone module IR declares imported globals; the textual module combiner
removes declarations satisfied by definitions and deduplicates unresolved ones.
Globals whose names collide across modules receive module/value-qualified
internal names. A public root global retains its exported symbol spelling.

A failed function lowering now emits a module/function diagnostic and rejects
the rendered module. Only successful unterminated functions receive implicit
returns. The backend checks rejected primary and sidecar results before writing
or linking them. The `llvm-lowering-failure` internal test constructs an invalid
binding reference and requires an empty result plus one diagnostic; command
fixture 340 runs it in the normal gate. The modules runtime group covers imported and
re-exported storage, mutation, addresses, aggregate fields, atomics, function
pointers and two same-named globals from distinct modules. Generated C also
resolves module-qualified fields to their storage before borrowing them.

The stricter failure path exposed two formerly hidden lowering gaps. Optional
`void` success carries only a presence tag, but a returned void expression must
still execute exactly once; it must not be packed into nonexistent payload
storage or omitted by generated C. Packed bit-field assignment through a pointer
must locate the containing value's storage and evaluate the owner once before
loading, masking and storing the field. The records and error-handling runtime groups assert
completion and observable side effects, so an implicit early return cannot make
their success checks disappear.

## Compiler construct repairs (20 October 2026)

Default and undefined initializer AST nodes are expression children. HIR emits
them through their declarations rather than as additional effect statements.
This prevents a Default call, its allocation and its side effects from running
twice. HIR snapshots intentionally remove the former standalone default no-ops.

Type application and tuple-type parsers collect arguments in temporary arrays
before appending them to the shared AST item array. Recursive parsing therefore
cannot interleave an inner application's arguments into the outer list. Expression
brackets keep the existing Index/tuple argument representation; semantics resolves
a generic application when its receiver denotes a generic type or callable and
continues checking ordinary value indexes separately. Applied type receivers and
qualified exported generic declarations are resolved before runtime member lookup.
Both backends preserve explicit imported function specialization selection.
LLVM associated-function lookup also matches the selected function type, so
same-named constructors from different generic types or specializations cannot
accidentally call the first `init` in the module. This matters when ordinary plex
storage order differs from declaration order.

Plex and tuple destructuring lower to one source expression plus arena-owned
projection paths. `HirStmt.destructure_count` is separate from `body_block_index`:
using an item count as a block index could make the addressed-local traversal
recurse into itself. Both backends capture all selected fields once, move selected
box slots before overwriting destinations, release replaced owned boxes, and
register extracted box locals for normal cleanup. Addressable owning sources are
evaluated through one retained address; literal sources consume selected leaves.
This follows existing explicit aggregate-field lifetime rules rather than adding
a recursive destructor for records. Semantic checking rejects repeated selections.

Tuple field assignment passes the same root-mutability checks as named fields.
The assignment parser recognises tuple projections, and the lexer preserves
chained numeric selectors. Immutable tuple targets have a field-specific diagnostic.

Both backends finish a direct interpolated argument to `arena.pr` or
`arena.prn` in the receiving arena instead of calling the copying method.
For `prn`, the newline goes into the builder before finishing. Nested
expressions do not inherit this destination.

Integer interpolation formats live in the unused `b` field of AST/CST
`InterpPartExpr` nodes: base selector in the low byte, minimum width in bits
8–18, and zero padding in bit 19. Zero means ordinary interpolation. HIR carries
the descriptor in `HirCallArg.interpolation_format` for interpolation parts;
ordinary call arguments leave it zero. LLVM and C evaluate each part once and
call `nrt_string_builder_append_integer` after widening its checked integer type
to 64 bits with the appropriate signedness. The helper writes directly to the
existing string builder and handles signed minima without signed overflow.
The formatter renders the descriptor and the LSP treats the format token as
string syntax. AST node size and literal-table cursor alignment are unchanged.

Impl declaration collection and trait-member lookup exclude bindings inside
function bodies. Those bindings remain method-local constants or helper
functions; they must not enter the impl method table or satisfy trait members.
In particular, collecting a nested helper twice would leave orphan parameter
locals and produce false unused-parameter diagnostics.

Canonical Display includes the exact types supported by builtin interpolation.
Builtin `.show()` lowers to a single-argument HIR interpolation; this is callable
formatting support, not a constraint-only exception. Explicit implementations use
normal method resolution. The shared semantic predicate defines the boundary for
constraints, interpolation and builtin show calls, including builtin aggregates.
Pointers are builtin-displayable through `nrt_to_string_ptr` (`0x` hex, or
`nil`). Interpolation never dereferences: sema accepts a Display method for a
pointer operand only when it borrows the operand (`Self` is the pointer type,
as for `cstr`), not when `show(self: ^T)` matches the pointer directly. C erases pointees,
so C Display selection compares pointee chains as well as canonical C types;
otherwise every pointer would match the core `cstr` implementation.

Condition-only presence conversions accept optional/result values in logical
operators, chains and guards. LLVM extracts the success/presence tag, including
for optional bool; C uses its existing truth predicate. Ordinary bool assignment
matching is unchanged. Decimal exponent literals bypass integer accumulation,
retain untyped float/contextual conversion rules, validate exponent syntax, and
include the exponent in token spans for formatting and diagnostics.


## Feature fixture consolidation and C regressions

Feature runtime files retain independent programs when merging namespaces would
change declarations or entry points. The Python harness executes every named
block, and the C differential runner discovers those same blocks. Formatter
pairs and LSP triples are grouped without dropping their source/range/session
assertions. Teaching-contract discrepancies and verification are recorded in
`docs/test-features.md` and `docs/compiler-issues.md`.

Expanded C coverage found two pre-existing implementation omissions. C box
consumption now clears a HIR global-value binding as well as local storage,
matching the LLVM ownership path after calls, assignment and return. Nested
string continuation expressions can have no inferred type; C emission selects
the builtin string representation, as literal and LLVM emission already do,
instead of treating the result as void and generating `&0`. This also fixes C
compilation of the existing image decoder's three-part messages.

Plex `on` patterns record an explicit `has_rest` flag in AST/CST when their
field list ends with `...`. Sema requires all declared fields unless this flag
is set, rejects duplicates independently of the marker, and recursively checks
nested plexes and enum payloads. `for expression`, field binders, field shorthand,
`field: _`, and branch-level `as` keep their existing meanings. Destructuring
bindings are unchanged. The formatter emits the trailing marker canonically.
AST/CST field lists and HIR pattern child lists are assembled locally before
being appended to shared storage, keeping each parent's range contiguous across
recursive patterns. Typed nested plex qualifiers receive the enclosing scope
and are marked as type syntax. LLVM named enum payload matching uses the record
field extraction helper so physical storage reordering preserves field identity.
C emission uses each HIR child's field-name marker to distinguish matching a
whole plex enum payload from matching a named payload field, independently of
whether the variant declaration used braces or parentheses.


### LLVM call-local default parameter bindings

Call argument lowering leaves the caller's local values and slots intact.
Explicit calls do not seed callee parameter bindings in the caller. When trailing
defaults are needed, LLVM emission uses a temporary local-value/slot/assignment
context, seeds earlier arguments there, and restores the caller on success or
failure. This also separates debug-backed caller parameter slots from recursive default
arguments, whose values must derive from the new call's arguments. Without that
boundary, recursive slice arguments could replace caller parameters with SSA
values defined only on a conditional path, failing LLVM dominance verification
or returning the wrong original parameter after recursion.

Array indexing recognises the built-in `box[T]` constructor only when the
indexed target is a symbol reference. For an AST field node, `a` is the base
expression index and `b` is the field symbol; never interpret its base as an
interned symbol handle. Ordinary array-field indexing remains a value operation.

LSP positions use the lexer’s explicit UTF-16 conversion helpers, separate from
compiler byte-coordinate helpers. Diagnostics in LSP format share this conversion;
normal JSON/text compiler diagnostics retain their existing source coordinates.

## Editor compiler integration

Loop bodies may begin with typed declarations without being parsed as record
literals. Nested record literals inside a loop condition retain their expression
context, and loop references wait for enclosing pattern scopes to be available.
Comparison-pattern lookahead stops at a following statement-form `on`.

Scoped imports are compile-time module bindings. Re-exported function defaults
and methods resolve in their original module; public implementation methods stay
exported. Record fields named `size` remain distinct from the type-size property.
Dynamic-array pointer receivers are explicitly dereferenced before lowering.

Optional/result constructors recursively wrap payloads, including record fields
and enum payloads. Recursive calls preserve caller bindings, generic inference
retains local indices across table growth, and numeric operands carry their
expected context. Slice-return locals wait for pattern inference. Indexed
compound assignments keep value indexing separate from box-type syntax.

Platform-scope formatting retains implementation blocks and emits each comment
once. Regression fixtures cover these contracts in both parsers and backends.

LLVM assertions use required-value lowering for their condition and explicit
message. A discarded enclosing loop must not suppress nested conditional values;
operands are evaluated once and the caller's discard context is restored.

### Stable branch scopes during reference resolution

Repeated loop/body collection reuses each `on` branch's scope and reparents it
when necessary. Creating a fresh empty branch scope while retaining its binder
indices would resolve shadowing references to outer locals and report the real
binder as unused. Branch scope indices live beside binder indices in semantic
side tables, including generic snapshots/instantiations and their cleanup.

### Generic iteration and ordering

Block-bodied generic functions publish a provisional concrete signature before
body inference so recursive calls reuse the same specialisation. Completed
instantiations replace the provisional record with their node-table snapshots.
Numeric/pointer built-in ordering satisfies `Order`; imported Order evidence is
resolved in its defining module, as with Eq. Optional/result tuple payloads
remain whole values during pattern binding in both LLVM and C emission.
