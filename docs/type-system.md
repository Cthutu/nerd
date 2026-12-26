# Type System

This document describes implementation details for type information in the
semantic layer. Source-level type rules belong in the manual; this note is for
the compiler representation and should be checked against the code and tests
when it is used for implementation work.

The main code is in
[src/compiler/sema/sema.h](../src/compiler/sema/sema.h) and
[src/compiler/sema/sema.c](../src/compiler/sema/sema.c).

## Design Goal

The current design keeps the AST compact and stores type facts in semantic side
tables instead of growing AST nodes.

That means:

- the parser recognises syntax
- semantic analysis decides what the syntax means
- type rows live in `Sema.types`
- AST nodes are linked to inferred or declared types through side tables

## Anonymous records

Anonymous plex/union members share the embedded-record representation with
`use`: logical fields are flattened into the record's member table, and
`SemaPlexUse` rows retain the containing storage groups. A group may now be a
plex or a union, regardless of its enclosing record kind. Interning compares
these groups as well as field names/types, so equal flattened signatures with
different physical layouts remain distinct. Imports and materialisation copy
and canonicalise each group's type before interning the containing record.

Literal checking counts physical alternatives rather than promoted names when
selecting a union view. Inactive views satisfy completeness checks without
being evaluated or written. Anonymous union storage also prevents automatic
value equality, as a named union field would; an enclosing explicit `Eq`
implementation can define the intended comparison.

## Type Representation

Each semantic type is stored as a compact `SemaType` row:

- `kind`
- `param_count`
- `first_param_type`
- `return_type`

The current `SemaTypeKind` set includes:

- `void`
- `untyped integer`
- `string`
- `bool`
- integer primitives such as `i32`, `u16`, `isize`, and `usize`
- floating-point primitives `f32` and `f64`
- function types
- tuple types
- fixed array types
- slice types
- pointer types
- plex types
- raw union types
- enum types

Function types store their parameter list in the flattened
`Sema.type_param_types` side table and keep the return type in
`return_type`. The representation is intentionally table-oriented rather than
pointer-heavy.

Function values currently reuse the same canonical signature rows. Named
functions therefore have a semantic function type such as `fn (i32, i32) ->
i32`, and when they are used as runtime values the back end lowers them through
function-pointer-compatible storage in LLVM IR.

Tuple types also use the flattened `Sema.type_param_types` side table. The
tuple row stores its element count in `param_count` and the first element type in
`first_param_type`; `return_type` is unused. Tuple syntax is `(T1, T2, ...)`,
with `(T,)` for a one-element tuple and `(T)` remaining ordinary grouped type
syntax.

Fixed array types are written `[N]T`, where `N` is a compile-time integer
length and `T` is the element type. The current implementation stores the
element type and length in the canonical semantic type row so `[2]i32` and
`[3]i32` are distinct types.

Slice types are written `[]T`. A slice is a fat pointer containing a data
pointer and a count. The element type is part of the canonical type, so `[]i32`
and `[]u8` are distinct types.

The built-in `string` type uses the same data/count representation as `[]u8`,
but it is intentionally a distinct type. A `string` carries the extra invariant
that its contents are valid UTF-8.

Pointer types are written `^T`. The pointee type is part of the canonical type,
so `^i32` and `^[3]i32` are distinct types.

Plex types are written `plex { field Type ... }`. A plex row stores its named
field types in source order, with field symbols carried alongside field types in
semantic side tables. The current layout is source-order for predictable
lowering, FFI compatibility, and debugging; compiler-reordered layouts are
deferred.

Raw union types are written `union { field Type ... }`. They share the same
named-field storage model as plexes, but lower to overlapping storage: all
fields overlap and the programmer is responsible for knowing which field is
currently valid. A union value selects one storage alternative, such as
`Value { i: 42 }`, and fields are read with dot notation. Multiple promoted
fields from the same anonymous plex alternative may be initialised together.
Raw unions are meant for low-level and FFI-facing code, so they are intentionally
not supported in pattern matching.

Enum types are written `enum { Variant ... }`. Unit variants have no payload.
Tuple-like payload variants write their payload types after the variant name,
such as `enum { None Some(i32) Pair(i32, i32) }`. Named-field payload variants
use an inline plex body, such as `Resized { width u16 height u16 }`, and values
use the same shape: `Event.Resized { width: 80, height: 25 }` or
`Resized { width } => ...` in an `on` branch. A bare variant name can be used
where the expected type is already known to be that enum, such as
`colour: Colour = Red` or an `on colour { Red => ... }` branch. When no context
is available, use the qualified form `Colour.Red`, or `Maybe.Some(1)` for a
tuple-like payload variant. Enums lower as a tag plus a union of payload storage. The
generated tag uses the smallest practical unsigned integer width for the number
of variants. Variant names must be unique within one enum. Explicit enum
discriminants must be non-negative integer constants, and every variant in one
enum must have a distinct final discriminant value.

A payload-free variant explicitly defined with `= integer-expression` can
supply its discriminant in a numeric context. Thus `number: i32 = Colour.Green`
is valid for `Green = 4`, with integer literal range checking, while
`colour := Colour.Green` still infers `Colour`. Unannotated constant aliases
preserve this behaviour; runtime enum variables require an explicit cast.
Implicitly numbered variants and payload constructors remain enum values.

At the current milestone boundary, source-level function-valued annotations also
reuse that same function type syntax:

- `adder: fn (i32, i32) -> i32 = add`
- `sink: fn (i32) = log_value`
- `sink: fn (value: i32) = log_value`

Omitting `-> Type` in a function type means the function returns `void`.
Parameter names in function types are optional documentation and are not part of
type identity.

Explicit `^fn (...) -> ...` pointer syntax is deferred until the wider pointer
type system is introduced.

Function-body style is also part of the type rules:

- fat-arrow functions infer their return type from the body expression
- block-bodied functions without `-> Type` return `void`, except unannotated
  `main` may still infer an integer process status
- block-bodied functions with a value-producing `-> Type` return values through
  explicit `return`; explicit `-> void` permits fallthrough and bare `return`
- mixing `->` with `=>` is rejected with a dedicated semantic diagnostic

Short-form `on` expressions also participate in semantic typing:

- the condition must have type `bool`
- both branches must produce exactly the same type
- no implicit casts are inserted between branches

Expression blocks and value-producing loops use the same explicit control-flow
value model:

- a `break <expr>` targeting the block or loop supplies the result value
- all value-producing breaks for the same target must merge to one type
- a finite value-producing loop must include `else { break <expr> }` for the
  normal loop-exhaustion path
- loop `else` is only valid when the loop body has a reachable value-producing
  `break`

Infinite loop expressions do not need an `else` because they cannot exhaust
normally.

Block-form `on` currently supports:

- value patterns, including literals, constants, and explicit `for` runtime
  values
- comma-separated alternatives
- integer ranges through `..` and `..=`
- explicit comparison patterns through `==`, `!=`, `<`, `<=`, `>`, and `>=`
- unit enum variants through expected enum context, such as `Red` in
  `on colour { Red => ... }`
- enum payload patterns, such as `Some(x)` and `Pair(left, _)`
- tuple and plex structural patterns, such as `(0, _)`, `{ x: 3 }`, and
  `Point { x: 3 }`

Range endpoints and explicit comparison values are checked semantically against
the scrutinee type. Empty integer ranges are rejected with a dedicated semantic
error when both endpoints are compile-time constants. Relational comparison
patterns require numeric scrutinees.

Bare names in patterns bind by default. To compare against an existing runtime
variable, write `for name`.

Scrutinee-less condition-chain `on` is written `on { condition => expr ... }`.
Each non-`else` branch condition must have type `bool`. Value-producing
condition chains require an `else` branch because arbitrary conditions are not
exhaustiveness-proven.

For enum scrutinees, a value-producing block-form `on` can omit `else` only
when unguarded branches cover every variant.

Source-level boolean values are also available as literal keywords:

- `yes`
- `no`

## Canonicalisation

`sema_add_type(...)` interns type rows by value. If the same type row already
exists, the semantic pass reuses its index.

This keeps type equality cheap:

- equal rows share one canonical index
- side tables can compare type indices directly in many cases

Empty C-layout plex declarations are the opaque-record exception to structural
interning. They reserve separate semantic rows, reuse the declaration's cached
type on repeated resolution, and remain unchanged during materialisation. Imports
retain the defining module/type identity through re-exports and round trips, so
distinct foreign handle pointer types cannot accidentally share a trait method.
The C backend carries that defining identity into its type keys and cross-module
type comparisons instead of collapsing opaque records by their empty C layout.

## Declaration And Node Tables

`Sema` stores several related tables:

- `decls`
  Top-level declarations.
- `locals`
  Function-local declarations.
- `types`
  Canonical semantic types.
- `node_type_indices`
  Per-AST-node inferred or declared type.
- `node_is_type_expr`
  Marks AST subtrees that should be interpreted as type syntax during resolution.

This is the main mechanism that keeps type facts out of the AST itself.

## Built-In Types

Built-in primitive types are materialised through helper functions such as
`sema_builtin_type(...)`.

They are semantic facts, not parser keywords with hard-coded AST payloads. The
parser mostly sees symbols and type syntax; semantic analysis resolves them.

## Untyped Integers

Integer literals begin life as `untyped integer`. This lets the semantic pass
delay commitment until surrounding context is known.

When an integer destination is selected, the literal must fit that type. For
example, `value: u8 = 256`, `value: i8 = 128`, and `value: u8 = -1` are semantic
errors; `value: i8 = -128` is valid. The same rules apply to atomic element types,
arguments, returns, fields, arrays and inferred variable storage. Positive
literals retain their full unsigned magnitude, so `u64` accepts
`18446744073709551615` but `i64` does not. Hexadecimal notation does not bypass
the destination range check.

Explicit `.as(...)` conversions keep their conversion behavior, including integer
narrowing: `256.as(u8)` yields zero. A large literal is preserved before the
conversion, rather than truncated through the default `i32` type. Arithmetic on
concrete integer values retains its existing wrapping behavior.

When a concrete runtime type is required, `sema_materialise_type(...)` currently
maps `untyped integer` to `i32`.

Use `nil` for null pointers. Integer address constants must be explicitly cast:

```nerd
base: ^void = nil
same := 0x1000.as(^void)
```

Concrete integer values do not implicitly become pointers. A concrete `usize`
or `isize` can be explicitly cast to a pointer when platform APIs encode an
address or resource identifier as a pointer-sized integer.

## Untyped Floats

Floating-point literals begin life as `untyped float`.

As with untyped integers, the semantic pass can adopt a concrete destination
type from surrounding numeric context. When no narrower type is forced,
`sema_materialise_type(...)` currently maps `untyped float` to `f64`.

## Type Aliases

Type aliases are normal top-level bindings whose right-hand side resolves to a
type:

- `Price :: u16`
- `MainFn :: fn () -> i32`

Alias classification is a semantic pass, not a parser special case. The parser
still records a normal binding shape and semantic analysis decides whether the
binding names a runtime value or a type alias.

Alias cycles are diagnosed during type classification before normal dependency
ordering. They have a dedicated semantic error so alias cycles are kept distinct
from value dependency cycles. A record alias may refer to itself through a
pointer field, because the field has pointer-sized storage. Direct unboxed
cycles, such as a plex field whose type is the same plex, remain invalid.

## Variables And Storage

Variables are represented semantically rather than through wider AST nodes.
Current storage-eligible types are:

- concrete integer types
- `bool`
- `string`
- `f32`
- `f64`
- tuples whose elements are all storage-eligible
- fixed arrays whose element type is storage-eligible
- slices whose element type is storage-eligible
- pointers
- enum values
- plexes whose fields are all storage-eligible
- raw unions whose fields are all storage-eligible

Zero-initialised declarations such as `count: i32` and `name: string` are
checked in sema and then lowered using type-aware zero values.

## Tuples

Tuple literals use the same comma rule as tuple types:

- `(1, "one")` has type `(i32, string)` once stored
- `(value,)` is a one-element tuple
- `(value)` is just a grouped expression

Tuple fields are accessed with zero-based dot indices:

- `pair.0`
- `pair.1`

The semantic pass checks that field access is applied to a tuple and that the
index is within range. Tuple values currently lower to aggregate storage with
numbered fields.

## Plexes

Plex declarations are ordinary type aliases whose right-hand side resolves to a
plex type:

- `Point :: plex { x i32 y i32 }`
- `Person :: plex { name string age u32 }`

Plex values are constructed with a named instance literal:

- `point := Point { x: 3 y: 4 }`
- `point := geometry.Point { x: 3 y: 4 }`

Every field must be supplied exactly once. Unknown fields, duplicate fields,
missing fields, and field value type mismatches are rejected during semantic
analysis. Literal field order does not have to match declaration order because
lowering maps each named field back to its declared storage slot.

Existing plex values can be copied with selected fields replaced:

- `moved := point with { x: point.x + 1 }`

The left-hand side of `with` must be a plex value. Updated fields must exist,
must not be repeated, and their values must match the declared field type. Fields
not mentioned in the update are copied from the source value.

Plex fields are accessed with dot syntax:

- `point.x`
- `person.name`
- `point_ptr.x`

Field access on `^Plex` automatically dereferences the pointer for the field
lookup.

Plex aliases may be recursively linked through pointer fields:

- `Node :: plex { value i32 next ^Node }`

The recursive edge must be boxed behind a pointer. Direct recursive storage such
as `Node :: plex { next Node }` is rejected as a type-alias cycle.

Top-level constant pointer aliases can point into a top-level collection and be
used by that collection's initializer:

- `first :: ^nodes[0]`

Dependency analysis treats that shape as an address constant rather than an
ordinary value edge from the collection to the pointer alias. HIR/backend
lowering then inlines the address expression while generating the collection
initializer, so the collection does not read the alias before it has been
initialized.

Plex layout annotations are written after `plex`:

- `WirePoint :: plex #c { x i32 y i32 }`
- `PackedHeader :: plex #packed { tag u8 length u32 }`

`#c` requests explicit source-order C-compatible layout. `#packed` emits a
packed storage layout and implies `#c`. Ordinary plex layout is compiler-controlled:
the compiler may reorder fields or insert padding to reduce wasted space, improve
cache behavior, or optimize access. Field alignment and named access must remain
correct. Source order, field offsets, and total size are not stable ABI promises.
Both backends currently use source-order layout; that is an implementation choice,
not a language guarantee. Use `#c` when native interoperability requires C layout.

## Fixed Arrays

Fixed array literals use square brackets:

- `[1, 2, 3]`
- `["red", "green"]`

If there is no expected type, sema infers the element type from the first item
and checks the remaining items against it. Untyped numeric elements materialise
as needed when an expected array type is present:

- `values: [3]i32 = [1, 2, 3]`

The array length is part of the type, so `[2]i32` and `[3]i32` do not match.
Empty array literals currently require an expected fixed-array type because
there is no element from which to infer a type.

Fixed arrays are indexed with square brackets:

- `values[0]`
- `values[i]`

The index expression must be an integer type. In debug builds, the backend emits
a bounds check before each fixed-array index and aborts with a fatal message if
the index is outside the fixed length. Release builds may omit those checks.

Fixed arrays implicitly coerce to same-element slices when a slice is expected.
The slice borrows the array's original storage, so mutations through the slice
remain visible through the array:

- `consume(values)` where `consume` takes `[]i32` and `values` is `[3]i32`

Slicing syntax remains available when an explicit view or subrange is useful:

- `all: []i32 = values[..]`
- `literal: []i32 = [1, 2, 3][..]`

## Slices

Slice values are written with `[]T` types and are constructed explicitly from
fixed arrays or other slices:

- `values[..]`
- `values[1..4]`
- `values[..3]`
- `values[2..]`

The result is a view over the original storage. The generated representation is
a struct with:

- `.data`, a pointer to the first element in the slice
- `.count`, the number of elements in the slice

Slices do not own storage and do not imply allocation. Slice literals containing
only constant data use compiler-emitted constant backing data; other slices
borrow storage from arrays, dynamic arrays, strings, pointer-to-slice casts, or
other existing storage. Lowering must not allocate hidden heap storage to make a
slice work.

Those fields are available from source when lower-level interop is needed:

- `slice.count`
- `slice.data[0]`

Slices are indexed with the same square-bracket syntax as fixed arrays:

- `slice[0]`
- `slice[i]`

The index expression must be an integer type. In debug builds, the backend emits
a bounds check before each slice index and aborts with a fatal message if the
index is outside `slice.count`. Release builds may omit those checks.

An explicit slice on the left of `=` fills or copies its underlying elements.
An element-compatible value fills; otherwise a same-element slice (including
the usual fixed-array borrow) copies, with equal lengths and overlap-safe
semantics. Nested slice values prefer filling when compatible with one element.
Bounds and copy lengths are checked before writing, including in release
builds. Direct string ranges and non-copyable/atomic elements are rejected.
See [the learning guide](learn/06-Arrays-Slices-and-Dynamic-Arrays.md#assigning-a-range) for examples.

Strings share the same field and slicing surface where it preserves the string
type:

- `text.count`
- `text.data`
- `text[1..4]`
- `text[..]`

String slicing returns `string`, not `[]u8`. The backend checks that string
slice bounds are within range and on UTF-8 codepoint boundaries before producing
the result. Byte-oriented access remains explicit through `.data`, whose type is
`^u8`.

## Pointers

Pointer types use `^T`, and address-of expressions use the same prefix marker:

- `item_ptr: ^i32 = ^values[0]`
- `array_ptr: ^[3]i32 = ^values`
- `literal_ptr: ^[3]i32 = ^[1, 2, 3]`

Address-of refers to existing storage for variables, parameters, dereferences,
and addressable fields and elements. For an intermediate expression, it evaluates
the expression once, stores the result in an anonymous mutable stack variable,
and returns its address. For example, `sum := ^(a + b)` and
`point := ^make_point()` keep their results available through a pointer.
`^constant_name` likewise creates a mutable copy; writes through the pointer
do not change the constant. Each evaluation creates its own temporary.
The usual copy restrictions still apply, including the prohibition on copying
an existing arena or an aggregate containing one.

An expected pointer type supplies the temporary's type, so
`small: ^u8 = ^42` creates a `u8`. Without context, numeric literals use their
normal variable defaults (`i32` and `f64`). Void expressions, bare `nil`, type
and module names, and bit fields cannot be addressed. Taking the address of an
array literal produces a pointer to the whole fixed array, not a slice.

Plex literals are also addressable. `^Info { value: 1, ... }` creates an
anonymous local value and returns `^Info`. When an expected pointer type is
available, `^{ value: 1, ... }` infers the plex type from its pointee. This works
in pointer-valued fields and function arguments. Each evaluation initializes
an anonymous mutable value; no heap allocation is performed. For all addressed
temporaries, the pointer remains
valid within the enclosing scope and must not escape that scope, just like a
pointer to a named local variable.

Pointer indexing uses the same `value[index]` syntax as fixed arrays:

- `item_ptr[0]`
- `array_ptr[0][2]`

The index expression must be an integer type. Raw pointer indexing has no known
length in the type system, so the backend does not emit bounds checks for it.

Pointer arithmetic follows C-style element offsets for sized pointee types.
`ptr + n`, `n + ptr`, and `ptr - n` return the same pointer type and move by
`n` elements, not by raw bytes. Subtracting two compatible pointers returns an
`isize` element distance. Arithmetic on `^void` is rejected because `void` has no
element size.

Compatible pointers support `<`, `<=`, `>`, and `>=`. LLVM lowers these as
unsigned address comparisons. As with pointer subtraction, ordering is
meaningful when both pointers refer into the same allocation.

Local variables are resolved through semantic scope rows, not through AST node
payloads. A function body creates a root scope, and each nested block statement
creates a child scope. Locals enter their scope after their initializer has been
resolved, so an initializer cannot reference the variable being declared and
later locals are not visible before their declaration.

Duplicate local names are rejected within the same scope. Inner block scopes may
shadow outer locals, and references resolve to the nearest visible declaration.

Scoped constant declarations are tracked separately from mutable locals. This is
what allows nested function declarations and other scoped `::` bindings to be
predeclared for forward reference within one scope.

## Nested Functions

Nested functions are non-closures. Semantic analysis allows a nested function to
reference:

- globals
- its own parameters
- its own locals

It may not capture parameters or locals from an enclosing function. Capture
attempts produce a dedicated semantic error instead of being lowered through a
hidden environment object.

The lowering strategy keeps this simple:

- semantic analysis records a lowered symbol handle for each function node
- HIR gives each function an internal identity
- LLVM generation emits a generated implementation symbol and binds any
  Nerd-visible name with an alias

This keeps HIR and LLVM generation closure-free while still allowing nested
functions and function values.

## Casts

Explicit casts use postfix syntax:

- `value.as(u8)`
- `128.as(u8)`

Cast validity is semantic and table-driven. The parser only records a cast node
with a source expression and optional destination/count arguments. `.as()` uses
the concrete expected type, retaining explicit cast semantics. `.as(count)`
uses the expected slice type and an explicit `usize` count. A single argument
naming a type remains an explicit destination. Missing destinations are errors
when context cannot supply a concrete type. Fixed and runtime-sized arrays can
cast to same-element slices without a count, borrowing their original storage.

The current milestone allows explicit casts across compatible primitive
numeric/bool types, from integers to pointers, and rejects unsupported casts
such as `string.as(u8)` with structured semantic diagnostics.

## Primitive Operators

Primitive operators are checked semantically and require exact type agreement
within their operator family:

- `+`, `-`, `*`, `/` require matching numeric operands
- `%`, `&`, `^`, `|` require matching integer operands
- `==` and `!=` require matching numeric or `bool` operands, matching slices
  of integer or `bool` elements, or a type implementing `Eq`. Slice equality
  compares lengths and element contents; comparisons with `nil` retain nil
  identity semantics.
- `<`, `<=`, `>`, `>=` require matching numeric operands
- `!`, `&&`, `||` require `bool` operands

No implicit casts are inserted between operands. Untyped numeric literals may
still be adopted by a surrounding concrete numeric type before that exact-match
check is applied.

## Interpolated Strings

Interpolated strings are typed as `string`, but each `{expr}` segment is
checked independently in sema.

Today sema accepts interpolation of:

- `string`
- `bool`
- concrete integer types
- `f32`
- `f64`
- `untyped integer`, which materialises to `i32` for runtime conversion
- tuples whose elements are all interpolatable
- fixed arrays whose element type is interpolatable
- slices whose element type is interpolatable

Unsupported segment types, such as function values, produce a dedicated
semantic error.

Tuple interpolation renders the value in tuple literal shape, such as
`(1, "one")` or `(1,)` for a one-element tuple. Nested tuples use the same rule
recursively.

Fixed array interpolation renders the value in array literal shape, such as
`[1, 2, 3]`. Nested arrays and tuples use their own literal-shaped rendering
recursively.

Slice interpolation renders the visible slice contents in the same bracketed
shape, such as `[1, 2, 3]`.

Runtime interpolated strings are allocated from the temporary string arena and
may be returned, assigned, or stored like ordinary `string` values. They remain
valid until that arena is reset. If every part of an interpolated string is
compile-time, IR lowers it to an ordinary string literal instead, so it can be
used in top-level bindings and other escaping positions.

## Type Names

`sema_type_name(...)` renders source-facing type text. It is used by:

- semantic error messages
- LSP hover text
- other tooling that needs human-readable type names

That function should stay aligned with the actual semantic representation.

## Current Scope

Today the semantic type system is focused on:

- built-in primitive types
- function signatures
- alias resolution
- variable storage eligibility
- tuple literals, tuple types, and tuple field access
- fixed array literals, fixed array types, and fixed array indexing
- slice types, explicit slicing, slice fields, and slice indexing
- pointer types, address-of, and pointer indexing
- plex type aliases, named construction, and direct field access
- untyped integer materialisation
- exact-match type checks for the implemented arithmetic surface
- explicit cast validation

HIR lowering and both code generators consult semantic type tables. Keep those
tables alive through generation; HIR is not a standalone serialised type system.
A VM would require a separate representation and lifetime design.

### Borrowing dynamic arrays as slices

A dynamic array `[..]T` implicitly converts to `[]T` when a slice is expected,
including function arguments, initialisers, assignments and returns. Generic
`[]T` parameters infer the element type from dynamic-array arguments. Element
types must match exactly: this does not convert individual elements.

The source is evaluated once. The slice borrows the current data and count;
no allocation, element copy or ownership transfer occurs. A nil array produces
a null, empty slice. Its count is a snapshot, and growth or freeing the array
can invalidate the view. Mutating elements through the slice changes the array.
