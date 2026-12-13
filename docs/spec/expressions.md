# Expressions

Expression parsing is Pratt-based in `src/compiler/ast/expr.c`; semantic typing
and lvalue checks are in `src/compiler/sema/sema.c`.

## Primary Expressions

Primary expression starts include literals, identifiers, module labels, grouping,
arrays, blocks, function values, `on`, `for`, and interpolated strings.

```bnf
primary ::= INT | FLOAT | STRING | CSTRING | interpolated-string
          | 'yes' | 'no' | 'nil'
          | built-in-macro
          | IDENT | '$' IDENT
          | '(' expression ')' | tuple
          | array-literal | range-literal
          | block | function-value | on-expression | for-statement
```

Blocks and loops are expression-capable. If their result is used, semantic
analysis requires compatible value-producing control flow.

An expression-bodied function without a return annotation infers its return
type from the body. Postfix `?` contributes its optional or result failure
channel to that inferred type, while the remaining expression determines the
success type.

## Operators

From lowest binding power to highest:

| Operators                                                                       | Notes                               |
| ------------------------------------------------------------------------------- | ----------------------------------- |
| `=`, `+=`, `-=`, `*=`, `/=`, `%=`, `&=`, `~=`, `|=`, `<<=`, `>>=`, `&&=`, `||=` | Assignment and compound assignment. |
| `else [error] { ... }` | Failure handler; success yields its payload, fallthrough propagates. |
| `||`                                                                            | Boolean OR.                         |
| `&&`                                                                            | Boolean AND.                        |
| `|`, `~`, `&`                                                                   | Bitwise operators.                  |
| `==`, `!=`                                                                      | Equality.                           |
| `<`, `<=`, `>`, `>=`, `in`                                                      | Ordering and range membership.       |
| `<<`, `>>`                                                                      | Shifts.                             |
| `+`, `-`                                                                        | Additive operators.                 |
| `*`, `/`, `%`                                                                   | Multiplicative operators.           |
| `\`                                                                             | Lazy fallback, right associative.   |
| prefix `-`, `!`, `~`, `^`                                                            | Negation, logical NOT, bitwise NOT, address-of.  |
| calls, indexing, slicing, fields, casts, plex literals, `with`, postfix `^`     | Postfix operators.                  |

The `==` and `!=` operators are built in for primitive equality, strings,
enums, pointers, slices, and dynamic arrays where supported. For other values,
the analyser accepts equality when the type implements the canonical `core.Eq`
trait, and lowering calls `Eq.eq(lhs, rhs)`. `!=` negates that result.

The `<`, `<=`, `>`, and `>=` operators are built in for numeric values and
compatible pointers. Pointer ordering compares addresses as unsigned values and
is meaningful when both pointers refer into the same allocation. For other
values, the analyser accepts ordering when the type implements the canonical
`core.Order` trait. Lowering calls `Order.compare(lhs, rhs)` and compares the
returned `i32` with zero.

The `in` operator tests an integer against a bracketed integer range:

```nerd
digit := value in ['0'..='9']
index_valid := index in [0..count]
```

`value in [start..end]` means `value >= start && value < end`, while `..=`
includes the end. The value and lower bound are evaluated once. The upper bound
is evaluated only when the lower comparison succeeds.

Assignments require assignable targets. Compound assignments lower through the
corresponding binary operation before assigning.

An explicit slice target `collection[start..end] = rhs` writes underlying
elements, and has the destination slice type. If `rhs` is assignable to one
element, it fills the range; otherwise it must coerce to a same-element slice
and copies exactly that many elements. Element compatibility takes priority,
including nested slices and optional elements. Ordinary fixed-array-to-slice
borrowing applies. The result is the destination view after the write.

Evaluation order is collection, start, end, then `rhs`, once each; omitted
bounds default to zero and collection count. Bounds are checked before forming
the view. Require `0 <= start <= end <= count`, and equal source/destination
counts for copies, before writing any element. These checks remain enabled in
release builds. Empty ranges still evaluate `rhs`. Fills capture the original
element value; copies have `memmove` overlap semantics.

Targets may slice mutable fixed arrays, slices, runtime-sized fixed arrays or
dynamic arrays. The ordinary index root-mutability rules apply. String targets
and compound range assignments are rejected. Element types must not contain
boxes, arenas, runtime-array owners, variadic cursors or atomic storage by value;
this check descends fixed arrays, records, tuples and enum payloads, and stops
at borrowed slices, dynamic-array handles and pointers.

## Lazy Fallback

`wrapped \ fallback` extracts the success value from `T\E` or the present
value from `?T`. The left operand is evaluated once. On error or absence, only
the fallback is evaluated; the error is discarded. The expression has type `T`,
and the fallback must produce a compatible `T` (or exit control flow). Numeric
literals are checked against `T`, including its range. `void` payloads are
supported with a void fallback, so handled failures can continue execution.

`\` binds more tightly than multiplication and less tightly than prefix and
postfix operators. It is right associative:

```nerd
value := first() \ second() \ 42 -- first() \ (second() \ 42)
scaled := first() \ 2 * 3        -- (first() \ 2) * 3
computed := first() \ (2 * 3)     -- computed fallback
```

Mixed optional/result chains follow the same rules, with each fallback evaluated
only if needed. Parentheses can explicitly group a left-associated extraction.
Fallbacks may be calls or value blocks, and may use ordinary propagation or
other control flow. Error inspection remains available through `on` extraction.

The AST parser normalises this operator to extraction branches with a private
success binder; the CST preserves the operator for formatting. HIR and both
backends use existing branching to preserve lazy evaluation.
Formatting places spaces around expression `\`, while result types retain
adjacent `T\E`. Token recovery uses the CST type parser to identify type
separators even when other syntax in the declaration is malformed.

## Calls And Fields

```bnf
call        ::= expression '(' call-arg-list? ')'
call-arg    ::= expression | IDENT '=' expression
field       ::= expression '.' IDENT
tuple-field ::= expression '.' INT
cast        ::= expression '.as' '(' type [ ',' expression ] ')'
```

Named call arguments are checked against the resolved function signature in
declaration order. Explicit arguments for parameters with defaults must use
`name = expression`; positional overrides are errors. Omitted trailing arguments
still use their defaults. This rule applies whenever the compiler knows the
declaration, including direct aliases, methods, and generic calls. Defaults do
not belong to arbitrary function types, so calls through values without a known
declaration use the full positional signature.

Tuple fields use integer selectors. Generic functions and
methods can provide explicit type arguments before the call parentheses, as in
`id[i32](value)` or `arena.alloc[i32]()`.

Casts are explicit semantic conversions. `.as()` takes its destination from a
concrete expected type at its position. Expected types come from annotations,
assignments, resolved parameters, returns and aggregate elements, and flow through
arithmetic operands in the normal left-to-right inference order. An unresolved
or conflicting destination is an error; conversion validity is identical to
`.as(Type)`.

A concrete later use of an inferred local can constrain an empty `.as()` in
its initialiser, including through local aliases, arithmetic and tuple fields.
Resolved imported function parameters supply context in the same way as local
function parameters. Constraints apply to the cast's result, not its operand;
conflicting result types are errors and unconstrained casts remain errors.

`.as(count)` infers the destination slice type for a pointer-to-slice cast, with
a `usize` count. A single named argument is resolved as a type when it names a
type, otherwise as a count expression. `.as(Type, count)` remains explicit.
Fixed arrays and runtime-sized fixed arrays can cast to matching-element slices
without a count, borrowing the original storage and its stored/known length.
The source and optional count are evaluated once, in source order.

Generic inference defers arguments containing contextual casts until other
arguments, explicit type arguments or an expected return type establish the
parameters. The cast supplies no evidence for an unbound generic parameter.

Pointer-to-slice casts use the optional
count operand. Fixed arrays, slices, and dynamic arrays whose element type is
`i8` or `u8` can be cast to `string`; the cast creates a counted view over the
existing bytes and does not copy, null-trim, or validate the data.

## Addresses

Prefix `^` takes the address of existing variable storage or materializes an
intermediate value in anonymous mutable stack storage. The operand is evaluated
once. Addressing a named constant copies its value, subject to the usual copy
restrictions. An expected pointer type supplies a type context for literals;
otherwise their normal runtime defaults apply. The temporary lives through its
enclosing scope, including deferred code, and its pointer must not escape that
scope. Bit fields and expressions without a storable value cannot be addressed.

## Indexing And Slicing

```bnf
index ::= expression '[' expression ']'
slice ::= expression '[' [ expression ] '..' [ expression ] ']'
```

Indexing is supported for arrays, slices, dynamic arrays, strings, and pointers.
Pointer arithmetic supports `ptr + integer`, `integer + ptr`, `ptr - integer`,
and compatible `ptr - ptr`. Pointer offsets are measured in elements of the
pointee type; `ptr - ptr` returns an `isize` element distance. Arithmetic on
`^void` is invalid because `void` has no element size. Slicing with `..` is
parser-supported. Inclusive `..=` range syntax is used in array range literals
and patterns, but slice postfix parsing currently accepts only `..`.

Postfix operations can continue directly after a postfix dereference:
`ptr^[i]` is equivalent to `(ptr^)[i]`, and `callback^(arg)` calls the
dereferenced function. Caret is never XOR, so `ptr^ - 1` subtracts from the
dereferenced value and `ptr^^` dereferences twice. Whitespace does not select
between pointer and bitwise operations. Binary `~` is XOR; prefix `~` is
bitwise NOT. For example, `a ~~b` means `a ~ (~b)`. XOR retains its precedence
between bitwise AND and OR, and `~=` performs XOR assignment.

## Aggregate Expressions

```bnf
tuple         ::= '(' expression ',' expression-list? ')'
array-literal ::= '[' expression-list? ']'
range-literal ::= '[' expression '..' expression ']'
                | '[' expression '..=' expression ']'
plex-literal  ::= target '{' plex-literal-field-list? '}'
plex-update   ::= expression 'with' '{' plex-literal-field-list? '}'
plex-field    ::= IDENT ':' expression | IDENT | '...'
```

Plex literal fields can be explicit (`x: value`) or shorthand (`x`) when the
field name is also the local expression name. Missing plex literal fields are
default-initialised by semantic analysis only when the literal includes `...`.

## Interpolated Strings

Interpolated strings type as `string`. Literal-only interpolations can fold to a
compile-time string. Runtime interpolations allocate their result from the
temporary arena, so the result remains valid until `temp_arena.reset()`.
Primitive values and built-in aggregate values have structural formatting.
Pointers format as `0x` followed by lowercase hexadecimal digits without
padding, and a nil pointer formats as `nil`. Interpolation never dereferences:
a `^T` operand formats as an address even when `T` implements `Display`. Only a
`Display` implementation whose `Self` is the pointer type itself, such as the
core implementation for `c_string`, replaces address formatting. Other
values may be interpolated when their type implements the canonical
`core.Display` trait; interpolation calls `Display.show(value)` and inserts the
returned string.

An interpolation hole may end in `:format`. Integer formats accept
`[0][width][d|b|o|x|X]`, with optional width and kind (default `d`), but at least
one character. Width is a decimal minimum field width no greater than 1024.
The first `0` requests zero padding; otherwise padding is spaces. Signed values
use a sign and magnitude in every base, including the minimum signed integer;
the sign precedes zero padding. Formatting never truncates digits. Non-integer
operands, including pointers, and unsupported format syntax are diagnosed. Each hole evaluates once,
in source order, including inside nested interpolation and continuations.
Constant operands and runtime operands follow the same formatting rules.

## Built-In Macros

Built-in macro expressions start with `@`.

```bnf
built-in-macro ::= '@file' | '@line' | '@embed' '(' string-literal ')'
```

`@file` expands to a `string` literal containing the current source filename.
`@line` expands to an untyped integer literal containing the current source line
number. Line numbers are 1-based.
`@embed("path")` embeds the referenced file as static binary data and expands
to a `[]u8` slice backed by that data. Relative embed paths are resolved against
the source file containing the `@embed` expression. Missing, unreadable, or
directory paths are compile-time errors reported at the macro expression.

When a built-in macro appears in a default parameter expression, it is evaluated
at the call site where that default argument is inserted.

## Optional and result postfix expressions

Postfix `!` injects a value into the error channel of an expected `T\E` type
and must be adjacent to that value. A separated `!operand` starts a logical-not
expression instead.
Postfix `?` extracts success from an optional or result value. On failure it
returns `nil` from an optional-returning function or forwards the error from a
result-returning function. The enclosing return channel must be compatible.
`expression else [error] { ... }` performs the same propagation after running
its failure handler, while implicitly yielding success. The subject is evaluated
once and the original failure is forwarded. For an optional, omit the error
binder; explicit control-flow exits in the handler override propagation.

Expected optional/result construction applies recursively to the selected
payload. For example, returning a string from `?string\string` constructs a
successful result containing a present optional; returning `nil` constructs a
successful result containing an absent optional. An injected error remains in
the outer result's error channel. This also applies to locals and other
expressions with an expected wrapper type.

## Compound Function Selection

Calling a compound function filters its flattened concrete members using the
ordinary argument-count, named-argument, default-argument, and type
compatibility rules. Exactly one candidate is required. Candidates are not
ranked and expected return type is ignored. Defaults are inserted only after
selection.

In a function-value or address context, the expected function type performs
the same parameter-only selection. A missing, zero-match, or multiple-match
context is ill-formed. The resulting expression is the selected concrete
function, never a compound runtime value.

Logical `&&` and `||` use condition truthiness for bool, box, optional and result
operands and return bool. Evaluation short-circuits. Optional truthiness tests
presence, including a present bool payload of `no`; result truthiness tests the
success variant. Condition chains and pattern guards use the same boundary.
This does not introduce implicit optional/result conversions in bool assignments
or parameters; `!!value` explicitly produces the condition's boolean value.
Pointers have no truthiness: `!`, `on`, `&&`, `||`, chains and guards reject
pointer operands, and code compares with `nil` instead. This keeps `?^T`
unambiguous, since its truthiness and `== nil` always test the optional's
presence rather than the inner pointer.

Explicit generic function arguments use comma-delimited brackets, including on
receiver methods and qualified functions. Applications can nest as type arguments.
Applied generic types are valid associated-member receivers. Ordinary value
indexing still requires one integer index; a comma argument list is not a
multidimensional indexing operation.
