# Compiler issues found during feature-test cleanup

## Fixed: method signature help while typing an argument

An unfinished method call with a partially typed argument could lose receiver
type facts during signature recovery. The declaration fallback then included
the implicit receiver and could expose names such as `__impl_FrameSystem_poll`.
Recovery now retains declaration-error results, retries method lookup after
repairing a member call, and uses the source callable name for member labels.
`method-signature-recovery.lsp` covers local/imported methods, first/later
arguments and explicitly supplied receivers in type-qualified calls.

## Fixed: multiline strings during source-test discovery

The test-command scanner treated a triple-quoted string as ordinary quoted
strings. Embedded quotes could expose braces, comments and apparent test
declarations to discovery, causing truncated test blocks or an "Unterminated
string in test body" error. Discovery now skips triple-quoted literals with
the lexer's escape and closing-delimiter rules. `test-multiline-literals.cmd`
covers ordinary source, test-only declarations and named test bodies.

## Fixed: `on` values in dynamic-array method arguments

`bytes.append(on wait { yes => a else => b })` as a statement produced invalid
LLVM IR: the statement discards the method's own result, and that state reached
the argument, so the branches stored no value. `append`, `reserve_to`,
`reserve_extra`, `resize_to`, `resize_undefined_to`, `extend`,
`extend_undefined`, `delete` and `swap_delete` now always evaluate their
argument for its value, as `push` did. `dynamic-on-arguments.t` guards the
behaviour.

## Fixed: platform block after a module-level constant

A module-level constant directly followed by a platform block (`LIMIT :: 1`,
then `on "linux" { ... }`) was rejected with "Missing operator before Keyword
`on`". The constant's value now ends where a platform block starts on the next
line, as it already did before another declaration. `modules.t`
(`platform-on-after-constants`) guards the behaviour.

## Fixed: statements after an unconditional loop that returns

An unconditional `for { ... }` whose body contained a `return` ended semantic
inference of the enclosing statements, even when the loop could `break`. A
following `return Event.None` (a unit variant of a payload enum) therefore had
no type, and LLVM lowering failed with "LLVM lowering failed in module …". The
loop still satisfies the missing-return check, but inference now continues
through the remaining statements, and a plain block stops inference only when
it returns itself. `loops.t` (`statements-after-returning-unconditional-loop`)
guards the behaviour.

## Fixed: record-field context did not reach local array elements

For a `World` with `mobs []Mob`, a local `mobs := [{ id: 1, name: "Bear" }]`
followed by `return { mobs }` failed with an unknown plex type. Usage inference
propagated record field context but stopped at arrays and slice destinations.
It now carries element context through array literals and their local aliases,
including tuple projections and nested arrays. Fixed-array storage/lifetimes
remain unchanged: returning a slice of a local array still leaves a dangling
view. The original shape is checked without executing that unsafe factory;
runtime regressions keep borrowed arrays alive or return inline arrays by value.

The C comparison exposed a pre-existing empty-array initializer bug: `{0}`
cannot initialise a struct whose first member is a zero-length array. Aggregate
zero initialisation now uses Clang's empty initializer extension, preserving
the declared storage representation. Enum defaults
continue to use their declared first discriminant.

### Open: nested zero-sized array representation in Windows C output

The following explicit-type probe passes LLVM, but generated Windows C is rejected:

```nerd
Mob :: plex { id u32 name string }
main :: fn () {
    values: [2][0]Mob
    assert values.count == 2
}
```

Clang's
Microsoft ABI gives the zero-array wrapper size 4 and alignment 8, so it cannot
be an array element. Packing/alignment experiments do not produce a true
zero-sized record on this target. This needs a deliberate representation for
zero-sized values and embedded fields, including `.size`, indexing, addresses
and FFI layout; dummy bytes or a global ABI switch would change the contract.
It is independent of contextual inference (the probe uses an explicit type).

## Fixed: a missing interpolation brace blamed a later string literal

An interpolation such as `$"{count} location{plural(count), {other} mobs>"`
could consume following source as expression tokens and nested strings, then
report an unterminated literal at an unrelated location name. Diagnostic 0110
now anchors the unfinished expression's opening `{`, identifies a possible
closing quote and gives delimiter-specific help. The interpolation-delimiters
error/runtime fixtures cover the reproduction, EOF, calls, indexes, nested
interpolations and valid quoted/multiline operands.

## Fixed: interpolation ignored a pointer-receiver Display implementation

A `World` plex with `show(self: ^World)` compiled but interpolated structurally.
The previous core requirement was by value; imported trait signature checks
incorrectly used foreign node indices in the local AST and could skip validation.
Backend Display discovery then required an exact by-value receiver match.

Core Display now requires `show(self: ^Self) -> string`. Imported requirements
are checked in their defining module, and mismatched receivers/returns are
diagnosed. Sema selects interpolation methods and HIR emits normal borrowed
calls, with explicit implementations taking precedence over built-in formatting.
`display-borrow.t` checks the World reproduction, receiver identity, exactly-once
evaluation, noncopyable storage and generic dispatch; `display-signatures.e`
checks invalid canonical and imported trait signatures. Both backend paths and
the existing imported-display and result-main tests exercise the new contract.

The teaching reference is now [the learning guide](learn/README.md). Use valid teaching
examples and intended language rules as regression contracts. A transformed
batch failing is not sufficient evidence of a compiler bug. The failed batching
trials included changed names, missing returns and contextual-type changes;
those were fixed by preserving independent source programs, not by changing the
compiler or weakening the language contract.

## Fixed: C does not consume a global box source

The unchanged historical `157-run-box-move-and-cleanup` program returned 42 with
LLVM but 10 with C: after passing `global_map` to a box parameter, C left the
source non-nil. The failure existed before this cleanup and was exposed when
moving the test into language discovery expanded C coverage.

Ownership requires assignment, box parameters and returns to transfer the owner
and clear its source, as taught in chapter 18 and specified in the runtime model.
`cgen_consume` handled local slots only. It now also clears mutable global value
bindings, matching LLVM. The original program and a smaller
`global-box-transfer` scenario in `tests/language/boxes.t` check calls, assignment
and returning a global owner. C differential checks retain both programs.

## Fixed: C cannot compile a three-part string continuation

Minimal valid reproduction, using continuation syntax from the teaching guide:

```nerd
main :: fn () {
    prn("one "
        +"two "
        +"three")
}
```

LLVM printed `one two three`; generated C failed to compile with
`cannot take the address of an rvalue`, at `nrt_string_builder_finish(&0, ...)`.
The inner concat node lacks an inferred type. C emission now selects the builtin
string type rather than treating it as void, matching literal/LLVM handling.
`continued-literal-three-parts` in `tests/language/strings.t` checks three/four
parts and a constant binding. The unchanged PNG/JPEG decode probes also compile
and pass C after this fix. They are not excluded from differential execution.

## Teaching verification and investigation boundaries

The existing `_verify/run_chapters.py` defines 37 run/source-test outcomes and
three object/library/shared-library builds. All **40 checks passed** against
copied, unchanged sources with the current compiler. Inputs and auxiliary assets
were copied to Nerd's ignored `_tmp/cleanup/teaching`; the original scripts and
teaching checkout were not rewritten. The 16 additional plex-destructuring variants, valid issue probes and root
examples also passed through both LLVM and C with their original source intact.
Both C fixes passed ASan, UBSan and leak detection in debug/release target modes.
No valid example in these checks failed the current compiler.

The documentation's `_verify/issues/exponent.n` calls `prn(value)` with an f64;
that call is invalid under the documented string printing API. The corrected
`exponent-current.n` uses interpolation and passes. That older probe's print
error is not evidence that scientific notation regressed. Its original file was
left intact. Likewise the existing probes for default invocation count, nested
applications, explicit arguments, associated calls, Display, tuple mutation and
truthiness exercise previously requested compiler repairs; they are independent
from failures caused by mechanically renaming snippets.

Some prose still describes limitations where these approved features now work.
[The feature inventory](test-features.md#teaching-coverage-and-contract-discrepancies)
records the precise differences without changing the teaching reference or
rolling back approved work. Internal manuals/specs are checked separately and
updated where they omitted established behaviour. Native Windows execution of
the reorganised suite and the two C fixes remains outstanding.

## Fixed: qualified imports invalidate alias-classification pointers

Resolving a qualified generic alias, such as `IntegerCell :: cells.Cell[i32]`,
can append imported declarations. Alias classification retained a pointer into
that resizable declaration table and wrote through it after resolution.
AddressSanitizer identified a heap use-after-free. Classification now reacquires
the declaration by its stable index after recursively resolving the RHS.
The qualified-generic program in [generics.t](../tests/language/generics.t)
retains aliases, nested instantiations, wide values, local module aliases,
associated constructors and explicit/inferred function calls as one regression.


## Fixed: generic maths declarations fail before instantiation

The maths split supplied minimal reproductions for three semantic-analysis bugs:

- `Cell[T]` methods containing `self.value.as(f64)` reported `f64` as an unknown
  symbol. Type-expression marking stopped at expression wrappers, leaving the
  child identifier visible to the generic body's linear validation pass.
- `Outer :: plex [T] { inner Inner[T] }`, followed by a concrete `Outer[f32]`
  alias before the `Inner` declaration, reported an unknown `Inner`. Registering
  generic type declarations before concrete aliases restores forward references.
- Generic array and tuple literals traversed raw AST node offsets instead of
  `tuple_items`, sometimes diagnosing an unrelated function's parameter.

Focused independent cases in `generics.t` exercise all three, including both
floating precisions. The library tests also instantiate them across module parts.

## Fixed: untyped floating constants are not rounded for f32 call arguments

Passing an untyped `pi` constant to an `f32` parameter emitted a `float` operand
with an unrounded f64 hexadecimal payload; LLVM rejected it. The coercion path
now emits `fptrunc`/`fpext` when floating widths differ. Imported untyped float
constants are coerced in the source module's type context before adopting the
caller's type index. `primitives.t` checks local/imported positive and negative
constants; the maths fixture checks an imported quarter-turn in f32 and f64.

## Fixed: compound assignment through nested array indices

Compound assignment to a nested index such as `rows[0][0] /= 2.0` failed to
parse: the parser expected `=` at `/=` because index expressions were not
accepted as compound assignment targets. Index nodes are now valid targets, so
fixed, variable and field-rooted nested indices work with every compound
operator. `arrays.t` (`nested-indexed-compound-assignment`) and the
`nested-indexed-compound.f` format fixture guard the behaviour.

## Fixed: associated calls through Self inside impl functions

```nerd
Cell :: plex [T] { value T }
impl [T] Cell[T] {
    zero :: fn () -> Self { return { value: 0 } }
    make :: fn (_value: T) -> Self { return Self.zero() }
}
main :: fn () {
    cell := Cell[i32].make(42)
    assert cell.value == 0
}
```

The call reported unknown `Self`; spelling `Cell[T].zero()` inside `make`
instead reported unknown `T`. Concrete associated calls from callers worked.
`Self` in expression position was never resolved as a type, so non-generic
impls failed the same way. Separately, the constant-folding probe for enum
variants resolved `Self.f`/`Cell[T].f` over generic templates before any
instance bound `T`, and its "try" path reported the failure as an error; this
also broke `Cell[T].zero()` inside generic functions.

Type-symbol resolution now maps `Self` inside an impl to the target type under
the active substitution, and the folding probe declines `Self` and applied-type
owners in uninstantiated generic bodies. Case
`372-self-associated-calls-in-impls` in `methods.t` covers generic and inherent
impls, several instances, the explicit `Cell[T]` spelling and a generic function.


## Fixed: formatter wraps long source-test names into invalid syntax

Adding maths tests exposed that a long `test "..."` name was rewritten into
multiple string fragments with continuation syntax. Test declarations require a
single string token, so formatting valid source made it fail to parse. The
formatter now suppresses wrapping for the name only and restores normal string
formatting for the body. `tests/format/source-tests.f` preserves a long label;
a format/test round trip verifies the output remains executable.
