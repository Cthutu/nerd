# Part 3: Primitive Types And Expressions

[Manual Index](README.md) | Previous: [Values, Bindings, And Assignment](part02-values-bindings-and-assignment.md) | Next: [Functions](part04-functions.md)

Expressions compute values. Nerd keeps common arithmetic and logical expression
forms familiar, while requiring explicit casts when the type changes.

## Basic Types

Common primitive types include:

| Type family       | Types                                      | Notes                                      |
| ----------------- | ------------------------------------------ | ------------------------------------------ |
| no value          | `void`                                     | used when no value is produced             |
| never returns     | `!`                                        | used when control flow does not continue   |
| truth values      | `bool`                                     | exactly two values: `yes` and `no`         |
| text              | `string`                                   | immutable text value                       |
| signed integers   | `i8`, `i16`, `i32`, `i64`, `isize`         | whole numbers, including negative numbers  |
| unsigned integers | `u8`, `u16`, `u32`, `u64`, `usize`         | whole numbers, zero or positive            |
| floats            | `f32`, `f64`                               | fractional numbers                         |

The number in an integer or float type is its size in bits. For example, `i32`
is a signed 32-bit integer, `u8` is an unsigned 8-bit integer, and `f64` is a
64-bit floating-point value. The `isize` and `usize` types are pointer-sized
integer types.

Use `usize` for counts, indexes, byte sizes, and capacities: values that must be
large enough to describe memory on the target platform. Use `isize` when you
need a signed integer with the same platform-sized range, such as an offset that
may be negative.

Boolean literals are:

```nerd
yes
no
```

Use `bool` for answers to yes/no questions: comparisons, loop conditions,
branch conditions, and flags.

## Optional and result types

Write `?T` for a value that may contain `T`. Assign or return `nil` for
absence; where `?T` is expected, a compatible `T` value constructs presence.

Write `T\E` for a successful `T` or an error `E`. Success is contextual like
optional presence. Postfix `!` constructs the error channel, and postfix `?`
extracts success or returns the absence/error from the enclosing function.

```nerd
parse :: fn (text: string) -> i32\string {
    on text.count == 0 => return "empty"!
    return 42
}

load :: fn (text: string) -> i32\string {
    value := parse(text)?
    return value + 1
}
```

### Supplying A Default

Use `\` to extract a value and supply a default on error or absence:

```nerd
answer := parse("") \ 42
name : ?string
display_name := name \ "unknown"
```

The left side is evaluated once. The fallback is lazy: it runs only when the
result fails or the optional is absent. An error is discarded rather than
propagated. The extracted value and fallback have the same success type.

You can chain optional and result values. Chains group from the right and stop
at the first available value:

```nerd
answer := first_choice() \ second_choice() \ 42
```

`\` binds above multiplication and below prefix and postfix operators.
`parse(text) \ 2 * 3` multiplies the extracted or default value by three.
Use `parse(text) \ (2 * 3)` to make the multiplication part of the fallback.
A fallback can also be a value block: `parse(text) \ ${ break 42 }`.
For a `void` success type, a void fallback handles failure and continues.
Use `on` extraction when you need to inspect the error.

## Numeric Expressions

```nerd
main :: fn () -> i32 {
    value := 2 + 3 * 4  -- multiplication happens before addition
    return value
}
```

Normal precedence rules apply: multiplication, division, and modulo bind more
tightly than addition and subtraction. Parentheses make grouping explicit:

```nerd
main :: fn () -> i32 {
    return (2 + 3) * 4  -- parentheses force addition first
}
```

Integer literals can be written in decimal, hexadecimal, binary, or octal:

| Form          | Base        | Example | Value |
| ------------- | ----------- | ------- | ----- |
| no prefix     | decimal     | `1_000_000` | 1000000 |
| `0x` prefix   | hexadecimal | `0x2a`  | 42    |
| `0b` prefix   | binary      | `0b101010` | 42 |
| `0o` prefix   | octal       | `0o52`  | 42    |

The prefix is part of the literal's spelling. It changes how the digits are
read, not the eventual type. Underscores may be used between digits in integer
and float literals to make large values easier to read; they do not change the
value:

```nerd
mask: u64 = 0xff_ff      -- hexadecimal literal becomes a u64 from context
bits := 0b1010_0101      -- underscores are ignored in integer literals
mode := 0o755            -- octal literal materialises as i32 without context
million := 1_000_000     -- decimal literal with digit separators
seconds := 86_400.0      -- float literal with digit separators
```

Decimal scientific notation is also supported: `1e3`, `1.0e3`, `1e-3` and
`1E+3` are floating-point literals, including when the mantissa has no decimal
point. They remain untyped until context selects `f32` or `f64` (otherwise `f64`).
Exponent signs are optional, exponent digits are required, and underscores may
separate digits. Hexadecimal integers such as `0x1e3` keep their integer meaning.

```nerd
milliseconds: f64 = 1e-3
large: f32 = 1E+3
```

## Operators

Arithmetic operators work with matching numeric operands:

| Operator  | Meaning  |
| --------- | -------- |
| `+`       | add      |
| `-`       | subtract |
| `*`       | multiply |
| `/`       | divide   |
| `%`       | modulo   |
| unary `-` | negate   |

Comparison operators produce `bool`:

| Operator | Meaning               |
| -------- | --------------------- |
| `==`     | equal                 |
| `!=`     | not equal             |
| `<`      | less than             |
| `<=`     | less than or equal    |
| `>`      | greater than          |
| `>=`     | greater than or equal |
| `in`     | inside an integer range |

Use a bracketed range with `in`. The `..` form excludes its upper bound and
`..=` includes it:

```nerd
is_digit := ch in ['0'..='9']
is_index := index in [0..count]
```

The first form is equivalent to `ch >= '0' && ch <= '9'`. The tested expression
is evaluated once.

For non-built-in values, `==` and `!=` use the canonical `core.Eq`
implementation when one exists for the value type. Otherwise, plexes compare
all fields and enums compare the variant and active payload. This structural
`Eq` support requires every field or variant payload to support `Eq`, and also
satisfies generic `where T: Eq` constraints. Explicit implementations take
precedence.

Slices compare their contents: their counts must match and each pair of elements
must compare equal. Fixed arrays of the same type follow the same element rule.
The element type must support `Eq`; this includes strings, floats, nested
slices, boxes, and records with an `Eq` implementation. Storage addresses and
capacity do not participate. Comparison stops at the first unequal element.

Boxes compare owned contents rather than allocation addresses. Two nil boxes
are equal. A nil box and an allocated box are unequal. Allocated boxes require
matching element counts and pairwise equal contents. Equality borrows the
boxes, so both remain owned by their original bindings afterwards. Use `.data`
when pointer identity is intended.

Arena values, raw unions, and function values do not support equality. Slices
and boxes containing such values consequently do not support value equality.
A comparison with the literal `nil` still tests presence without comparing
contents. In particular, an empty slice can equal another empty slice while
only the nil-backed one compares equal to `nil`.

Generic code must declare the required contract, even if its current calls use
only integers:

```nerd
same :: fn [T] (lhs: []T, rhs: []T) -> bool
where T: Eq {
    return lhs == rhs
}
```

This also applies inside generic impls and expression-bodied functions. The
compiler reports a missing constraint at the comparison operator and suggests
`where T: Eq`. Floating-point element equality retains scalar behaviour:
positive and negative zero are equal, and NaN is unequal even to itself.

Logical operators:

| Operator                  | Meaning |
| ------------------------- | ------- |
| `&&`                      | and     |
| <code>&#124;&#124;</code> | or      |
| `!`                       | not     |

Logical `&&` and `||` accept boolean values and box/optional/result presence tests.
They evaluate left to right and skip the right operand when the left decides the
result. For `?bool`, a present `no` is true as a condition: presence is tested,
not the payload. A result tests whether it succeeded. The same presence rules
apply to condition chains and pattern guards. Boolean assignments and function
arguments still require a bool; write `!!value` to turn presence into a bool.

Bitwise operators work with matching integer operands:

| Operator            | Meaning             |
| ------------------- | ------------------- |
| `&`                 | bitwise and         |
| `~`                 | bitwise xor         |
| <code>&#124;</code> | bitwise or          |
| `<<`                | shift left          |
| `>>`                | shift right         |

Binary `~` means XOR; prefix `~` means bitwise NOT, as in `~mask`.

Shift operators require integer operands. Use an explicit cast if the shift
count or shifted value comes from another numeric type.

## Value Size

Use `.size` to ask for the storage size of a type or value in bytes. The result
has type `usize`. For a value, this means the size the variable would have if it
stored that value:

```nerd
i32_bytes := i32.size    -- size of an i32 value
ptr_bytes := nil.size    -- nil itself has size 0
text_header := "hi".size -- size of a string value, not its character count
```

Array-like values use these names consistently where the member is available:

| Member | Meaning |
| --- | --- |
| `.data` | pointer to the first element or byte of the payload |
| `.count` | number of live elements in the payload |
| `.bytes` | byte size of the payload |
| `.size` | byte size of the value itself |

For fixed arrays, `.count` is the fixed element count and `.bytes` is the byte
size of the whole array payload. `.data` points at the first element. Since a
fixed array value is its payload, `.size` and `.bytes` are the same.

For strings, slices, and dynamic arrays, `.size` is the size of the header or
fat-pointer value, not the size of the payload it points at. For `string`,
`.count` and `.bytes` are the same value because strings are byte strings. For
`[]T` slices, `.bytes` is `slice.count * T.size`. Dynamic arrays expose
`.data`, `.count`, and `.capacity`, but not `.bytes`; take a slice when you need
the byte size of their live element payload.

Untyped integer literals use the default materialised integer type for `.size`,
so `128.size` is the same as `i32.size` unless context gives the literal a
different concrete type.

## Casts

A cast is an explicit request to treat a value as another type. Use `.as(Type)`
when the conversion is part of the program's meaning.

```nerd
main :: fn () -> i32 {
    count: usize = 10
    return count.as(i32)  -- convert a usize value to an i32 value
}
```

When the surrounding position already specifies a type, leave the destination
out and write `.as()`:

```nerd
a: u32 = 42
b: u64 = a.as()           -- the annotation supplies u64
c: u64 = a.as() + 1       -- arithmetic passes that expected type to operands

consume :: fn (value: u64) { prn($"{value}") }
consume(3.1415.as())       -- the parameter supplies u64; conversion yields 3

upper := a.as()
consume(upper)            -- this later use supplies u64 through the local
```

Annotations, assignment targets, parameters, return annotations and typed
aggregate elements supply the expected type. Conversion rules remain exactly
the same as `.as(Type)`, including narrowing and truncation. The compiler reports
an error for `b := a.as()` when no concrete destination is available from its
declaration or uses. Later uses can supply the destination through local aliases,
arithmetic and tuple fields; conflicting destinations are errors. Keep
`.as(Type)` when you want the conversion type to remain explicit independently
of its surrounding code.

Generic calls can obtain the destination from other arguments, explicit type
arguments or an annotated result. A contextual cast cannot establish an
otherwise unknown generic type by guessing from its source value.

For a fixed array `[N]T` or runtime-sized array `[n]T`, `view: []T = array.as()`
borrows the original storage and uses its own element count. Writes through the
view change the array. No elements are copied and the array must outlive the
view. The explicit spelling `array.as([]T)` also works.

For a pointer, keep the count explicit: `view: []T = pointer.as(count)` infers
`[]T`, while `pointer.as([]T, count)` specifies it directly. The count has type
`usize`, and the pointer and count expressions are evaluated once, in that order.
A pointer cannot supply its own length, so `pointer.as()` cannot create a slice.

Numeric values can be cast between concrete numeric types, such as `usize` to
`i32` or `f64` to `f32`. Pointer and slice casts are more restricted and are
introduced below, then covered again in Part 8.

Byte collections can be viewed as strings with an explicit cast. The source
must be a fixed array, slice, or dynamic array whose element type is `i8` or
`u8`:

```nerd
log: [512]i8
text := log.as(string)
```

The cast is a view over the existing bytes. It does not copy, trim a trailing
zero byte, or validate UTF-8. The string count is the collection element count,
so slice first when only part of a buffer is meaningful:

```nerd
text := log[..written].as(string)
```

Use `nil` for null pointers. Integer address constants must be written with an
explicit pointer cast:

```nerd
base: ^void = nil
same := 0x1000.as(^void)
```

Concrete integer variables do not silently become pointers. Pointer-sized
integers can be cast explicitly when an API represents a pointer-sized address
or resource ID as `usize` or `isize`:

```nerd
resource: usize = 32512
cursor_name := resource.as(^u8)
```

Keep these casts at FFI or platform boundaries where raw addresses are part of
the interface.

Casts between integers and floats are explicit because they can change the
value. Integer-to-float casts produce the nearest representable floating-point
value. Float-to-integer casts discard the fractional part by truncating toward
zero:

```nerd
whole: i32 = 3.9.as(i32)   -- becomes 3
below: i32 = -3.9.as(i32)  -- becomes -3
```

Nerd does not silently insert broad implicit casts between concrete types. If a
type conversion matters, write it down. Untyped integer and float literals are
one exception: they can become a concrete type from context, such as a
binding annotation or function parameter type. Untyped literals are explained at
the end of this part. Plex `use` declarations also permit conversion to the
embedded plex, by value or pointer, when a destination type is known; see
[Compound Data](part08-compound-data.md).

## Pointer-To-Slice Casts

A pointer is a value that stores the address of another value. A plain pointer
does not carry a length.

A slice is a view over a run of elements in memory. It is represented as a
pointer plus a count, so it knows where the elements start and how many elements
the view contains. This kind of two-part view is often called a fat pointer.

Pointers and slices are covered properly in Part 8. The cast form is shown here
because it uses the same `.as(...)` syntax as primitive casts.

A pointer can be converted to a slice when you provide the element type and the
element count:

```nerd
view := pointer.as([]u8, size)  -- make a []u8 slice from pointer and count
```

The result is a slice view. It does not own the pointed-to storage. The program
must still know where the pointer came from and how long it remains valid.

This form is common at foreign function interface (FFI) boundaries, where C APIs
often return a pointer and a separate length. FFI is the part of Nerd that lets
code declare and run functions from another language.

## Strings

String literals produce `string` values. A Nerd string is an immutable sequence
of Unicode scalar values. It is not null-terminated.

At runtime, a `string` has the same broad shape as a slice: data plus count.
This makes it a fat pointer rather than a single address. A `string` is still a
distinct type, not just `[]u8`.

```nerd
message := "hello"  -- string literal produces a string value
```

Long string literals can be split with continuation string literals. A
continuation starts with `+"` and is joined to the previous string value at
compile time:

```nerd
message := "hello, "
           +"world"  -- continuation literal is joined to the previous one
```

This is equivalent to:

```nerd
message := "hello, world"
```

Bare adjacent string literals are not joined. Use `+"..."` for an intentional
continuation so adjacent string syntax stays unambiguous in other contexts.

Multi-line string literals use triple quotes. If the first character after the
opening delimiter is a newline, that newline is not part of the value. When the
closing delimiter is on its own indented line, that indentation is trimmed from
each body line:

```nerd
message := """
    alpha
      beta
    """
```

This is equivalent to:

```nerd
message := "alpha\n  beta\n"
```

An interpolated string is a string built from literal text and embedded
expressions. Interpolated strings start with `$`:

```nerd
use std.io

main :: fn () {
    value := 42
    prn($"value={value}")  -- insert value's text at {value}
}
```

Each expression inside `{...}` is evaluated, converted to text, and inserted at
that position in the produced string. In the example, the result is the string
`"value=42"`.

Integer expressions accept a format after a colon, for example
`$"{value:02X}"` prints uppercase hexadecimal with at least two digits, padded
with zeroes. The form is `[0][width][kind]`: `d` means decimal (the default),
`b` binary, `o` octal, `x` lowercase hex, and `X` uppercase hex. Width is a minimum
field width from 0 to 1024; longer values are never truncated. Padding uses
spaces unless the width starts with `0`. A minus sign precedes zero padding,
including for non-decimal formats. Formats currently require integer operands;
floating precision, alignment, and custom `Display` formats are not supported.

```nerd
byte: u8 = 10
prn($"{byte:02X}") -- 0A
prn($"{byte:08b}") -- 00001010
```

Use `\{` and `\}` for literal braces in interpolated string text:

```nerd
prn($"literal \{value\}, actual {value}")  -- literal {value}, actual 42
```

Primitive values and built-in aggregate values can be interpolated directly.
Other values can be interpolated when their type implements the canonical
`core.Display` trait; interpolation calls `Display.show(value)` and inserts the
returned string.

Non-built-in values can use `==` and `!=` when their type implements
`core.Eq`. They can use `<`, `<=`, `>`, and `>=` when their type implements
`core.Order`; the operators call `Order.compare(lhs, rhs)` and compare the
returned `i32` with zero.

Continuation literals after an interpolated string are part of the same
interpolated string:

```nerd
message := $"hello {name}, "
           +"again {name}"
```

When every expression inside the interpolation is a compile-time value, the
compiler can produce the string at compile time:

```nerd
name :: "world"
message :: $"hello {name}"  -- compile-time interpolation
```

This is useful for top-level bindings. Runtime interpolated strings use the
temporary string arena and may be returned or stored as ordinary `string`
values. A top-level interpolated binding must still use only compile-time values
inside `{...}` because top-level runtime string building is not available during
module initialisation.

## C Strings

A C string is a pointer to bytes ending with a zero byte. C functions use that
zero byte, called the null terminator, to find the end of the text.

C string literals use the `c"..."` prefix:

```nerd
c"hello"  -- null-terminated C string literal
```

They are mainly for FFI. A C string is not the same thing as a Nerd `string`:
it is null-terminated, does not carry a count, and is passed as a pointer. FFI
is covered in Part 11.

## Untyped Literals

Integer and float literals can begin as untyped values. An untyped literal is a
number that has not yet been fixed to a concrete storage type. Context decides
its concrete type when possible:

```nerd
value: i32 = 10     -- untyped integer literal becomes i32
whole_pi: f64 = 3   -- untyped integer literal becomes f64
```

Here `10` becomes an `i32` because the annotation gives it context. Likewise,
`3` becomes an `f64` because the annotation's type is `f64`. The same untyped
literal can become different types in different contexts:

```nerd
base_value :: 5                  -- base_value is an untyped integer
int_version: i32 = base_value    -- base_value becomes i32 here
float_version: f64 = base_value  -- base_value becomes f64 here
```

The same rule applies to floats:

```nerd
pi: f32 = 3.14        -- untyped float literal becomes f32
whole_pi: i64 = 3.14.as(i64)  -- explicit cast truncates to 3
```

An untyped float can acquire a concrete floating-point type from context,
but converting it to an integer requires an explicit cast. Untyped integers
can acquire either an integer or floating-point type from context.

Without other context, an integer literal materialises as `i32`, and a float
literal materialises as `f64`.

```nerd
default_int   := 42    -- default_int is an i32
default_float := 3.14  -- default_float is an f64
```

Concrete parameter types can provide context through local aliases, arithmetic,
and tuple fields before numeric defaults are chosen:

```nerd
single :: fn (value: f32) -> f32 { return value }

main :: fn () {
    colour := (0.1, 0.2, 0.3, 1.0)
    red := colour.0
    single(red)          -- red and colour.0 are f32
    single(colour.1 + 0.1) -- colour.1 is also f32
    -- colour.2 and colour.3 have no stronger context and default to f64
}
```

Assignments to typed destinations and explicit local annotations also provide
context. Constraints are collected before defaulting, so later uses can affect
earlier bindings. Requiring the same binding or tuple field to be both `f32` and
`f64` is an error. An annotation or cast fixes a type; inference does not insert
conversions between concrete types. Generic and overloaded calls still follow
their own argument inference rules.

An explicit function return type can also provide context to a returned local
whose initializer is still untyped:

```nerd
Result :: isize

callback :: fn () -> Result {
    result := 0  -- result is inferred as Result, not defaulted to i32
    return result
}
```

An explicit numeric cast in a later compound assignment can provide the same
kind of context:

```nerd
total := 0
total *= 10
total += byte.as(u64) - '0'  -- total is inferred as u64
```

The untyped `0`, `10`, and character literal adopt `u64`; the explicit cast is
the concrete constraint.

# Atomic values

`atomic[T]` declares independently addressable atomic storage. `T` may be
`bool`, a fixed-width or pointer-width integer, or a thin pointer. Ordinary
reads, assignments, and `+=`, `-=`, `&=`, `|=`, and `~=` use sequentially
consistent ordering; compound assignments are indivisible read-modify-write
operations.

```nerd
counter : atomic[u64] = 0
counter += 1
snapshot : u64 = counter
```

`counter = counter + 1` performs a load followed by a store and is not an
indivisible increment. Import `std.atomics` for explicit `load`, `store`,
`exchange`, fetch, and compare-exchange methods. Atomic storage cannot be
passed or returned by value; pass `^atomic[T]` when a function must operate on
the same storage. Initialising or assigning one atomic from another transfers
the stored `T` with a sequentially consistent load and store.

Atomic pointer storage is non-owning: it does not extend pointee lifetime or
make pointee fields atomic. Load the pointer into an ordinary `^T` before
dereferencing it. Conflicting unsynchronised accesses, mixing atomic and
non-atomic access to the same storage, and accessing a pointer after its
pointee's lifetime ends are invalid program behaviour. Atomic operations are
guaranteed to be atomic, but whether a particular width is lock-free remains
target-dependent.

Assertion conditions and explicit messages may use value-producing `on`
expressions inside loops. Each operand is evaluated once even when the enclosing
loop's result is discarded.
