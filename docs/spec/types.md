# Types

Source anchors: `src/compiler/ast/parse.c` parses type syntax,
`src/compiler/sema/sema.h` defines semantic type categories,
`src/compiler/sema/sema.c` materialises and checks types, and
`src/compiler/llvm/llvm.c` lowers runtime representation.

## Built-In Types

The semantic analyser recognises these built-in type families:

| Type                               | Role                                                              |
| ---------------------------------- | ----------------------------------------------------------------- |
| `void`                             | No value. Used for statements and functions with no return value. |
| `!`                                | Never returns. Used for functions that terminate control flow.     |
| `bool`                             | Boolean value, written with `yes`/`no`.         |
| `string`                           | Runtime string slice with string-specific typing.                 |
| `i8`, `i16`, `i32`, `i64`, `isize` | Signed integer types.                                             |
| `u8`, `u16`, `u32`, `u64`, `usize` | Unsigned integer types.                                           |
| `f32`, `f64`                       | Floating-point types.                                             |
| `arena`                            | Opaque allocation state for a pointer-stable arena region.        |
| `cstr`                             | NUL-terminated C string; laid out as `^i8` but a distinct type.   |

A `cstr` supports every `^i8` operation (indexing, `nil`, casts) and converts
implicitly to `^i8`, so it can be passed to C APIs that take `^i8`. The reverse
asserts NUL termination and needs an explicit `.as(cstr)`. `c"..."` literals have
type `cstr`, and only `cstr` interpolates as text; `^i8` formats as an address.

`isize` and `usize` are pointer-sized integer types. Use `usize` for counts,
indexes, byte sizes, and capacities. Use `isize` for signed offsets or other
platform-sized signed integer values.

An `arena` value is noncopyable. This restriction propagates through fixed
arrays, tuples, plexes, unions, and enums containing arenas.
Loading stored arena data into another value, including arguments, returns,
aggregate initializers, and modified copies, is rejected. Fresh construction
and borrowing existing storage remain valid. Inspecting an enum tag or comparing
an optional against `nil` does not copy its payload. Pointers and views do not
inherit the restriction: use `^arena` to share one arena object and its allocation
state.
Its owner releases the backing storage once.

`untyped integer` and `untyped float` are temporary semantic types for numeric
literals. They materialise to concrete types from context, or to `i32` and
`f64` respectively when no stronger destination type is available. Constant
bindings preserve these untyped types. An untyped integer can acquire a
concrete integer or floating-point type from an annotation, parameter,
return type, or numeric operand. An untyped float can acquire a concrete
floating-point type; conversion to an integer requires an explicit cast.
These rules constrain whole untyped compound operands, including their nested
arithmetic nodes, before choosing storage widths. For example, in
`65536 * 65536 + offset` with `offset: u64`, the product is computed as `u64`.
These rules do not allow implicit conversion between concrete numeric types.

An integer-initialised accumulator can take its type from a concrete loop
operand in a compound assignment. For example, `value := 1` followed by
`value *= entry.0` infers `u32` when an iterator yields a tuple whose first
element is `u32`. Dereferenced native array-loop items supply context too.
This is a compile-time choice for the whole variable, not a runtime type
change. Explicit annotations remain authoritative, and the initializer must
fit the inferred type.

For unannotated numeric locals, concrete usage constraints are collected before
materialisation. Known function and FFI parameter types, typed assignments,
explicit return types, and concrete numeric operands in arithmetic and comparisons
can supply context.
Constraints propagate through local initialisers, aliases, arithmetic, and tuple
projections; separate tuple fields may acquire different numeric types.
Unconstrained fields retain the usual defaults. Incompatible concrete constraints
are errors, and explicit annotations and casts are not rewritten. This pass does
not choose generic specialisations or overloads from expected result types.

Contextual plex and union literals in unannotated locals can also acquire their
type from concrete usage. For `draw(state: ^State)`, passing `^draw_state`
constrains the local's `{ ... }` initialiser to `State`. This propagates through
local aliases, address expressions, tuples, and nested literal fields. Declared
field types then provide context for field values. Conflicting record types are
errors; inference does not select a record merely by matching its field names.

Concrete array and slice usages also supply element context through local array
literal initialisers. For example, a returned record field of type `[]Mob` can
determine `Mob` for the elements of a local `mobs := [{ ... }]`. Context passes
through aliases, tuple projections, nested arrays, and both contextual and
explicitly typed record literals. Empty arrays can acquire an element type in
the same way. Unannotated local arrays retain their fixed length and inline
storage; using them as slices borrows that storage and does not extend its
lifetime. Explicit annotations/casts and incompatible element constraints remain
checked normally.

Context can also come from an explicit numeric cast in a later compound assignment.
For example, `total := 0` followed by `total += value.as(u64)` infers `total`
as `u64`; an untyped compound operand does not override the default by itself.

`nil` is a temporary semantic type that materialises as a nil pointer, nil
slice, or nil dynamic array when the destination type is known.

`!` is the never type. A value of type `!` is never produced because evaluation
does not continue. For type checking, `!` can satisfy any expected type. The
reverse is not true: ordinary values do not satisfy an expected `!`.

```nerd
ptr: ^i32 = nil
bytes: []u8 = nil
items: [..]i32 = nil
```

Slices are non-owning views over storage owned elsewhere. `box[T]` is the
language-owned heap pointer form; boxes move ownership through assignment,
box-typed parameters, and return values. A `box[T]` converts implicitly to
`^T` or `[]T` as a borrow, preserving ownership and the exact element type.
Borrowed views expire when the owning allocation is freed. See `runtime-model.md` for the
language-visible ownership rules.

## Type Syntax

```bnf
type            ::= type-name
                  | '!'
                  | '(' type ')'
                  | '(' type ',' type-list? ')'
                  | '[]' type
                  | '[' expression ']' type
                  | '[..]' type
                  | '[' expression '..]' type
                  | '^' type
                  | plex-type
                  | union-type
                  | enum-type
                  | function-type

type-name       ::= IDENT { '.' IDENT } { '[' type-list? ']' }
type-list       ::= type { ',' type }

function-type   ::= 'fn' generic-params? '(' named-param-list? ')' [ '->' type ]
```

Function types require named parameters, such as
`fn (value: i32)`. Parameter names are documentation only and do not participate
in type identity. A function type without `-> type` has return type `void`.
Missing names in callback fields and nested function types produce a diagnostic
with `name: Type` as help.
Trait requirements require parameter names, for example
`show :: fn (self: ^Self) -> string`. Names document the requirement and do not
have to match the names in its implementation.
A trait may use
`trait [Item] { next :: fn (self: Self) -> Item }` to declare generic parameters.
Generic trait declarations, implementations, and constraints are semantic
language features. A trait may use `trait for Value` to name the self type
`Value` instead of `Self`.

Trait implementations attach those required functions to a concrete type:
`impl Display for Point { show :: fn (self: ^Self) -> string { ... } }`.
Language-required traits such as `Display` are canonical declarations from
`core`. The core declarations currently include `Display`, `Eq`, `Order`,
`Default`, and `Iterator[Item]`. Optional and result values are built-in types,
written `?T` and `T\E`; there are no core `Option` or `Result` enums. Core names are
available through the implicit `core` import unless shadowed by a local
declaration. All other public core bindings use the same implicit import.
The canonical `Display.show` requires `fn (self: ^Self) -> string`.
Signature validation follows imported trait declarations in their defining
module; it does not interpret their node indices in the implementing module.
Concrete generic Display methods are checked when specialised. Interpolation
selects an explicit core Display implementation before structural formatting,
borrows addressable operands, and evaluates other operands once into temporary
storage. It does not copy noncopyable arena-containing values to format them.
`Display.show(value)` supplies interpolation for non-built-in values. `Eq.eq`
supplies equality for non-built-in values used with `==` and `!=`.
`Order.compare(lhs, rhs)` supplies ordering for non-built-in values used with
`<`, `<=`, `>`, and `>=`; the returned `i32` is compared with zero.
`Default.default()` supplies local typed-variable initialisation when the
variable has no initializer and a concrete implementation exists.
`Iterator[Item].next(^iter)` supplies user-defined `for in` iteration by
returning `?Item`; `nil` stops iteration and a contextually converted value
supplies the loop item.
The implementation member is callable through the normal receiver method
syntax, for example `point.show()`. Inherent impl methods take precedence over
trait impl methods during receiver lookup. A receiver call is ambiguous when
multiple trait impl methods with the same name are valid for the receiver type.
Use `Display.show(point)` to explicitly select a trait member implementation
when receiver lookup would be ambiguous. Use `Default[Point].default()` when a
trait member has no receiver argument and the implementation type must be named
directly. Trait members are not ordinary top-level functions; use one of the
trait call forms instead of a bare call such as `show(point)`.
Generic functions and generic impl blocks may declare trait constraints with a
`where` clause. The formatter places `where` on a new line and aligns
multi-constraint clauses. Multiple constraints are comma-separated. Constraint
trait names must resolve to known traits, and each concrete instantiation must
have a matching implementation for every required trait.
Imported generic functions and methods retain the caller's trait implementations
for their concrete arguments, including private implementations belonging to the
caller. This does not re-export those implementations from the library module.
For local trait declarations, implementations must provide every required
member with a compatible function signature after substituting the trait self
type with the implementation target type. Duplicate concrete implementations
and overlapping generic implementations for the same trait are rejected. A
trait implementation is atomic: all required members for one trait/type pair
must appear in the same `impl Trait for Type` block. The language does not
merge partial implementations of the same trait for the same type across
multiple impl blocks. Generic implementation parameters are declared explicitly
after `impl`, for example
`impl [T] Display for Box[T] where T: Display { ... }`. They may also be used
only by implementation members, as in `impl [T] Stack[i32] { ... }`.

Generic application uses square brackets on a type name, for example
`Map[string, i32]`. Parser support permits an empty bracket list, but the useful
language form is a non-empty type list.

Impl function signatures must relate to the target type. A first parameter of
the target type or a pointer to it makes a receiver method. Otherwise, a declared
return type containing the target makes an associated factory. `Self`, the
explicit target type, and aliases of that target are accepted consistently;
generic target spellings retain their complete argument list. The existing
pointer, optional/result, tuple and container forms containing `Self` also
accept the explicit target. Unrelated functions are diagnosed at their
declaration even if unused, including in trait implementations after signature
validation. Layout equality with another record does not establish ownership.

Inside an impl body, `Self` in expression position names the impl target, so
`Self.factory(...)` is an associated call on that target. In a generic impl it
resolves per instantiation to the substituted target, matching the explicit
`Target[T].factory(...)` spelling, which generic function bodies may also use. Associated factory calls infer generic parameters from arguments before
validating their substituted signatures. Arguments requiring contextual casts
are deferred until other arguments supply their types.

## Aggregate Forms

| Form                   | Description                                                                      |
| ---------------------- | -------------------------------------------------------------------------------- |
| `(A, B)`               | Tuple type. Tuple fields are accessed with numeric field selectors such as `.0`. |
| `[N]T`                 | Fixed array of `N` elements.                                                     |
| `[]T`                  | Slice: pointer plus count.                                                       |
| `[..]T`                | Dynamic array: owned growable storage.                                           |
| `^T`                   | Pointer to `T`.                                                                  |
| `plex { ... }`         | Record-like aggregate with named fields.                                         |
| `plex #c { ... }`      | Plex with C-compatible field layout.                                             |
| `plex #packed { ... }` | Packed plex with C-compatible layout and packed storage.                         |
| `union { ... }`        | Raw union with named alternatives sharing storage.                               |
| `enum { ... }`         | Tagged enum, optionally with payload variants.                                   |

### Copying into dynamic arrays

A fixed array `[N]T` or slice `[]T` implicitly converts to `[..]T` when a
dynamic-array destination is expected, including initialisers, assignments,
plex fields, function arguments and returns. Generic `[..]T` parameters infer
`T` from either source form. Element types must match; this conversion does not
perform per-element numeric or plex conversions.

The conversion evaluates the source once, allocates a fresh buffer, and copies
its elements shallowly. The source remains unchanged and the resulting count
equals the source count. Empty sources produce an empty owned buffer. Nested
references are not cloned. Existing dynamic-array-to-dynamic-array handle
copying remains unchanged. Replacement assignment does not free the previous
destination buffer; the program is responsible for releasing owned storage.

### Optional and result types

`?T` contains either no value or one value of `T`. `nil` constructs absence;
an expression compatible with `T` constructs presence when `?T` is expected.

`T\E` contains either a successful `T` or an error `E`. An expression
compatible with `T` constructs success when `T\E` is expected. Postfix `!`
injects its operand into the error channel and therefore requires an expected
result type.

Prefix `!` tests wrapper failure without extracting its payload. It is true for
an absent `?T` and for an erroneous `T\E`, and false for present and successful
values respectively. This extends its ordinary boolean-negation meaning.

Optional and result wrappers are tagged values with ordinary value semantics.
They are not aliases for generic enums and do not expose variant names.

Array-like values use these member meanings where semantically valid: `.data`
is a pointer to the payload, `.count` is the number of live elements, `.bytes`
is the byte size of the payload, and `.size` is the byte size of the value
itself.

| Member | Fixed array `[N]T` | Slice `[]T` | `string` | Dynamic array `[..]T` |
| --- | --- | --- | --- | --- |
| `.data` | `^T` | `^T` | `^u8` | `^T` |
| `.count` | `N` as `usize` | live element count | byte count | live element count |
| `.bytes` | `N * T.size` | `.count * T.size` | same as `.count` | no |
| `.size` | same as `.bytes` | header size in bytes | header size in bytes | header size in bytes |
| `.capacity` | no | no | no | allocated element capacity |

## Aggregate Definitions

```bnf
plex-type       ::= 'plex' generic-params? plex-annotation* '{' plex-member* '}'
union-type      ::= 'union' generic-params? '{' union-member* '}'
plex-annotation ::= '#c' | '#packed'
plex-member     ::= plex-field | plex-bit-field-block | 'use' type
                  | plex-type | union-type
union-member    ::= plex-field | plex-type | union-type
plex-field      ::= IDENT type
plex-bit-field-block
                ::= IDENT '{' plex-bit-field* '}'
plex-bit-field  ::= IDENT [ type ] ':' expression | '_' ':' expression

enum-type       ::= 'enum' generic-params? '{' enum-variant-list? '}'
enum-variant    ::= IDENT [ '(' type-list? ')' | plex-field-body ] [ '=' expression ]
plex-field-body ::= '{' plex-field* '}'
```

Plex and union fields are written as `field Type`, not `field: Type`.

A bare `plex { ... }` or `union { ... }` member promotes its fields into the
containing plex or union. Nesting is recursive and duplicate promoted names
are rejected. The anonymous record remains one physical storage group: plex
fields retain their product layout, and union alternatives overlap. Literal
fields must select at most one alternative of each union; multiple promoted
fields of the same anonymous plex alternative may be initialised together.
Unselected views are excluded from missing-field checks. `...` permits default
zero values in the selected view, or a wholly defaulted union group.

Plexes may also contain anonymous bit-field storage blocks. The storage type
must be `u8`, `u16`, `u32`, `u64`, or `usize`; aliases resolving to one of
those types are accepted. Widths are positive compile-time integers and their
sum must not exceed the storage width. Fields are allocated from the least
significant bit in declaration order. `_ : N` reserves padding bits.

Named bits are flattened into the plex namespace. Without an annotation they
use the storage integer type when read or written. A named bit may instead be
annotated with a payload-free enum, as in `kind TokenType : 4`; its reads and
writes then use that enum while its physical storage remains part of the block's
integer. The enum does not declare a representation width: every discriminant
must be non-negative and fit the width at each bit-field use. Constant integer
writes to untyped fields must fit their declared width; runtime writes retain
the low-width bits. Bit fields are not addressable. Each storage block occupies
exactly one ordinary storage integer in the plex layout.
Plex annotations are written after `plex` and before the field body. The parser
recognises `#c` and `#packed`; `#packed` also implies the C-layout flag. These
annotations are not accepted on `union` or `enum`.

An empty C-layout plex is an opaque record identity: each declaration is distinct
even though its field layout is empty. Aliases, imports and re-exports preserve
that identity. Pointers to different opaque records therefore remain different
types, including for trait/method selection. Nonempty records retain their
existing structural canonicalisation.

Unannotated plexes store fields in descending alignment order to reduce padding;
fields with equal alignment retain declaration order. A bit-field storage block
and each direct `use` subobject move as indivisible units. This changes storage
only: field names, literal evaluation order, and semantic field order stay the
same. Tuples keep their declared order. `#c` and `#packed` plexes retain declaration
order; use these annotations when an external ABI requires a particular layout.
For example, `plex { a u8 b u32 c u8 }` occupies 8 bytes on supported targets,
whereas `plex #c { a u8 b u32 c u8 }` occupies 12 bytes. Their field offsets are
respectively `a=4, b=0, c=5` and `a=0, b=4, c=8`.

`use P` requires `P` to resolve to a plex. It exposes the embedded plex's fields
as fields of the containing plex, including through transitive uses. Conflicting
field names are rejected. The same source type declaration cannot be used twice
in one plex, even through distinct generic applications. Backend layout treats
each direct use as an aligned, contiguous subobject; explicit pointer casts to
directly or transitively embedded plex types adjust to the relevant subobject.

Enums support unit variants, payload variants, and explicit discriminant
expressions.
An explicitly numbered payload-free variant retains its enum type without a
numeric expected type. In a concrete integer or floating-point context, that
variant supplies its discriminant as an untyped integer would; integer range
checks apply. Unannotated constant aliases preserve this contextual behaviour.
Implicit discriminants, payload constructors, enum variables, and explicitly
enum-typed constants do not receive this implicit numeric conversion. Explicit
assignment of a discriminant is part of semantic enum type identity and is
preserved across imports and materialisation.
Payload variants with named fields use an inline plex payload body, such as
`Resized { width u16 height u16 }`.
They are constructed and matched with the same braced variant shape:
`Event.Resized { width: 80, height: 25 }` and
`Resized { width } => ...`.

## Dynamic Array Methods

The semantic analyser recognises methods on dynamic arrays:

| Method                | Arguments                       | Result    |
| --------------------- | ------------------------------- | --------- |
| `push`                | item                            | `void`    |
| `append`              | matching slice or dynamic array | `void`    |
| `reserve_to`          | absolute capacity               | `void`    |
| `reserve_extra`       | additional room beyond count    | `void`    |
| `resize_to`           | absolute count                  | `void`    |
| `resize_undefined_to` | absolute count                  | `void`    |
| `extend`              | additional count                | `void`    |
| `extend_undefined`    | additional count                | `void`    |
| `delete`              | integer index                   | `void`    |
| `swap_delete`         | integer index                   | `void`    |
| `pop`                 | none                            | item type |
| `clear`               | none                            | `void`    |
| `free`                | none                            | `void`    |

These are language-recognised method calls rather than ordinary functions from
the standard library.

## Type Aliases And Visibility

A binding whose value parses as type syntax creates a type alias:

```nerd
Score :: i32
Point :: plex { x i32 y i32 }
```

Public plex and union fields are part of the public API. Semantic diagnostics
reject public field types that name private declarations.
# Atomic types

`atomic[T]` is a built-in parametric storage type. Its element is restricted to
`bool`, `i8`/`i16`/`i32`/`i64`/`isize`,
`u8`/`u16`/`u32`/`u64`/`usize`, or a thin `^U` pointer. Atomic values use the
element's LLVM storage representation and alignment, but atomic accesses are
lowered with LLVM atomic instructions. Aggregates, strings, slices, dynamic
arrays, boxes, and function values are rejected as elements.

Atomic storage has identity and is not a copyable value. Passing or returning
it by value is rejected. An atomic-to-atomic initialisation or assignment is a
sequentially consistent load of the source followed by a store to the distinct
destination; the pair is not one indivisible operation. The language guarantees
atomic semantics, not a portable lock-free implementation.
## Compound Function Signature Sets

A compound declaration owns a set of callable signatures rather than a new
runtime type. Each member contributes its full parameter signature and one
shorter signature for each omitted trailing default. Return types are excluded.
Two structurally equal effective signatures make the declaration invalid.
Structurally different signatures may remain ambiguous for a particular
literal or implicit conversion at a call site.

## Equality Capabilities

`[]T`, `[N]T`, and `box[T]` have built-in value equality when `T` supports
`Eq`. Slices require equal counts and pairwise equal elements; fixed arrays
require matching array types and pairwise equality. Boxes require matching nil
presence and, for allocated values, matching counts and pairwise equality.
Allocation identity and spare capacity are not part of content equality.
Comparisons borrow both operands, including boxed elements in borrowed slices.

Integer and boolean element sequences retain the byte-comparison fast path.
Floating-point elements use ordered numeric equality, strings use text equality,
and nested containers recurse. Custom concrete element `Eq` implementations,
including exported imported methods, are selected by semantic analysis.

`arena`, raw unions, and function values do not have equality. Literal `nil`
checks remain valid for nilable containers without requiring element `Eq`.
Generic bodies must state `where T: Eq` before using equality on `T` or
containers of `T`; checks include pointer/dereference/index chains and concise
function bodies. Missing constraints report the operator and suggested bound.

## C Variadic Cursors

`VaList` (`STK_VaList`) is an opaque invocation resource. A final `args: ...`
definition parameter binds it without adding a fixed ABI parameter. `next[T]()`
accepts promoted scalar C types and pointers and consumes exactly one argument;
it neither knows nor checks the remaining length or actual types. `copy()`
creates independent traversal. `format(^i8)` formats a copied list and returns
`string` in the temporary arena. Linux uses runtime-owned, locale-independent
formatting for promoted scalar/pointer arguments, not `vsnprintf`; its supported
conversions and rounding/unsupported-format policy are documented in
[the string runtime](../string-runtime.md).

A `VaList` function parameter borrows the cursor. A local cursor must be
initialised with `copy()`. Cursors cannot be returned, ordinarily assigned,
addressed, or embedded in other storage types. Their original receiving
invocation owns all copies and releases them after defers on exit.

Function types retain `STF_FunctionVarargs`; the source form is
`fn (fixed: FixedType, args: ...) -> ReturnType` (a bare final `...` is
also accepted). The cursor name does not affect type identity. x86-64 FFI declarations may use fixed
`VaList` parameters; `STF_FunctionCVaList` distinguishes their C parameter
adjustment from Nerd's borrowed cursor representation. `VaList` is not an FFI
return type or a value that may be passed in the variadic tail.

## Runtime-Sized Local Fixed Arrays

A local declaration `values: [count]T` may use an integer runtime expression
for `count`. The expression is evaluated once when the declaration executes;
changing its inputs later does not change the array length. Elements initially
have zeroed storage. Zero lengths are valid. Negative lengths and lengths whose
allocation size exceeds the supported address range terminate with a runtime
error before allocation.

These arrays expose `.data`, `.count`, `.bytes`, and `.size`. Count is the
captured length, and both byte-size fields are `count * T.size`, all of type
`usize`. Indexing, element mutation, iteration, and slicing work as for other
arrays. The whole array cannot be reassigned, resized, or explicitly freed.
Runtime lengths are supported on direct local declarations without an explicit
value initializer (the `undefined` opt-out is also accepted), not in fields,
function signatures, aliases, or global storage. Constant lengths keep their
existing fixed-array representation and behaviour.

Like constant-length local arrays, runtime-sized local arrays use stack storage
for their lexical scope. All of that scope's `defer` and applicable `undo` bodies
run while the storage is still alive; their existing reverse registration order
is unchanged. Leaving the scope reclaims the storage, including on `return`,
`break`, `again`, and failure propagation. Loop iterations reclaim their local
storage on each exit; arrays declared in a loop header live for that loop.
Runtime-sized local arrays do not use the heap or fall back to it. Their lengths
are subject to the available thread stack space, as for other stack variables.
A direct return of a runtime-sized local array is rejected. It can be borrowed
as `[]T` or through `.data`; as with other raw pointers and slices, borrowed
views must not outlive the owning scope. Nerd does
not track the lifetimes of such views. The runtime array's internal pointer/count
representation is not an inline C array; use `.data` at FFI boundaries.

`Type.size` returns the type storage size even when a record declares a field
named `size`; `value.size` still reads that record field.

### Borrowing dynamic arrays as slices

A dynamic array `[..]T` implicitly converts to `[]T` when a slice is expected,
including function arguments, initialisers, assignments and returns. Generic
`[]T` parameters infer the element type from dynamic-array arguments. Element
types must match exactly: this does not convert individual elements.

The source is evaluated once. The slice borrows the current data and count;
no allocation, element copy or ownership transfer occurs. A nil array produces
a null, empty slice. Its count is a snapshot, and growth or freeing the array
can invalidate the view. Mutating elements through the slice changes the array.

Dynamic-array method lookup first considers built-in and directly implemented
methods. If none matches, an accessible inherent method on the matching slice
type can be called when its receiver is a slice value (`self: Self` in an
`impl []T`). This uses the same borrow conversion, including generic element
inference. For example, importing `std.iterator` enables `values.iter()` and
`values.take(n)` on a dynamic array. Normal module visibility rules apply.

This fallback does not provide slice trait implementations to dynamic arrays.
Slice pointer receivers (`self: ^Self`) need an explicit slice variable, so
changing the slice header cannot be mistaken for resizing the owning array.
Returned iterators still borrow the array: do not grow or free it while using them.
