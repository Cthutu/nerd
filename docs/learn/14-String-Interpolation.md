# Chapter 14: String Interpolation

[Previous: Methods and Traits](13-Methods-and-Traits.md)

[Next: Modules](15-Modules.md)

String interpolation builds text by inserting expression values into a string.
It combines the strings from Chapter 3, the arenas from Chapter 8, and the
`Display` trait from Chapter 13. Runtime interpolation uses the built-in
temporary arena, so understanding the resulting string's lifetime is essential.

## Inserting expressions

Prefix a string literal with `$` and enclose each expression in braces:

```nerd
main :: fn () {
    answer := 42
    enabled := yes
    prn($"answer={answer}, enabled={enabled}")
}
```

This prints `answer=42, enabled=yes`. The result of interpolation is an
ordinary `string`. Interpolation does not print it; `prn` does the printing.
Integer and floating-point values, booleans, strings, and pointers have
built-in text formatting. This syntax does not use C's `%d` or `%s` format placeholders.

Braces contain expressions, rather than only variable names:

```nerd
double :: fn (value: i32) => value * 2

main :: fn () {
    value := 21
    prn($"{value} doubled is {double(value)}")
}
```

This prints `21 doubled is 42`. Calls, field access, arithmetic, and the other
expressions already covered can supply the values. Each inserted expression
is evaluated when the string is built.

Every hole needs a closing `}`. If one is missing, the compiler points to its
opening `{` so you can find the unfinished expression.

## Integer formats

Add a colon and a format inside a hole to choose an integer representation:

```nerd
main :: fn () {
    value: u8 = 10
    prn($"hex={value:02X}, binary={value:08b}, decimal={value:4d}")
}
```

This prints `hex=0A, binary=00001010, decimal=  10`. A format has the form
`[0][width][kind]`, where the bracketed parts are optional but at least one
character must be present:

| Part | Meaning |
| --- | --- |
| `0` | Pad with zeroes instead of spaces. |
| `width` | Minimum field width, from 0 to 1024. Longer values are not truncated. |
| `d`, `b`, `o`, `x`, `X` | Decimal, binary, octal, lowercase hex, uppercase hex. The default is decimal. |

For example, `:x` selects hexadecimal without padding and `:04` selects
zero-padded decimal. Signed values keep a minus sign in every base; it goes
before zero padding. These formats work for compile-time and runtime integers.
They do not support float precision, alignment, strings, or custom `Display`
values. A formatted expression is still evaluated exactly once.

## Literal braces and continuations

Escape literal braces with `\{` and `\}`:

```nerd
main :: fn () {
    value := 42
    prn($"literal \{value\}, actual {value}")
}
```

This prints `literal {value}, actual 42`. The usual string escapes, including
`\n`, still work.

A `+"..."` continuation after an interpolated literal remains part of that
interpolated string:

```nerd
main :: fn () {
    first := 20
    second := 22
    text := $"first={first}, "
            +"second={second}, total={first + second}"
    prn(text)
}
```

This prints `first=20, second=22, total=42`. The continuation also recognizes
embedded expressions. As with ordinary strings, bare adjacent literals do
not join automatically.

## Formatting your own types with `Display`

For a custom type, implement the existing `Display` trait. Interpolation calls
its `show` method with a borrowed pointer and inserts the returned string:

```nerd
Point :: plex { x i32 y i32 }

impl Display for Point {
    show :: fn (self: ^Self) => $"({self.x}, {self.y})"
}

main :: fn () {
    point := Point { x: 3, y: 4 }
    prn($"point={point}")
}
```

This prints `point=(3, 4)`. The `show` method can itself use interpolation;
the outer interpolation incorporates that text into its own result.
There is no need to print inside `show` or manually call it at the insertion.

Interpolation borrows an addressable operand for `show`; for another expression,
it evaluates the expression once into temporary storage. An explicit core
`Display` implementation takes precedence over built-in structural formatting.
The pointer receiver avoids copying a value merely to display it.

Built-in formatting types also satisfy the core `Display` trait, so they can
be passed to generic functions constrained by `Display`, as in Chapter 13.
For example, `describe(42)` uses the same integer representation as interpolation.

## Pointers

A pointer is shown as its address, written as `0x` followed by lowercase
hexadecimal digits. A nil pointer is shown as `nil`:

```nerd
main :: fn () {
    value := 42
    pointer := ^value
    missing: ^i32 = nil
    prn($"missing={missing}")
    prn($"same={$"{pointer}" == $"{^value}"}")
}
```

This prints `missing=nil` and then `same=yes`. Printing `pointer` itself
gives text such as `0x7ffd5a3c1b2c`. The exact address changes from run to
run, so compare or log addresses rather than relying on a particular value.

Interpolation never dereferences a pointer for you, even when the pointee
implements `Display`. For the `Point` above, `{^point}` prints an address,
while `{point}` and `{(^point)^}` print `(3, 4)`. Dereference explicitly when
you want the value. The same holds for pointers inside tuples, arrays and
slices, and for pointers to pointers.

A `cstr` is the exception because `Display` is implemented for that type
itself: the core implementation prints its text rather than its address,
wherever it appears. A plain `^i8` is an ordinary pointer and prints its
address; convert it with `.as(cstr)` when you know it points at
NUL-terminated text.

Integer formats do not apply to pointers. To choose the digits yourself,
convert the pointer first: `{pointer.as(usize):016x}` pads the address to
sixteen hexadecimal digits.

## Compile-time interpolation

When the inserted expressions are compile-time values, interpolation can be
evaluated during compilation:

```nerd
name :: "world"
answer :: 42
message :: $"hello {name}: {answer}"

main :: fn () {
    prn(message)
    temp_arena.reset()
    prn(message)
}
```

This prints `hello world: 42` twice. This particular string is a compile-time
constant, so it does not borrow its bytes from the runtime temporary arena.
A top-level interpolated binding must use expressions the compiler can
evaluate at compile time; module initialization does not build runtime strings.

## Runtime strings outlive the function that builds them

Runtime interpolation places its bytes in the calling thread's temporary
arena, available through `temp_arena`:

```nerd
label :: fn (value: i32) -> string {
    return $"value={value}"
}

main :: fn () {
    first := label(20)
    second := label(22)
    prn(first)
    prn(second)
    temp_arena.reset()
}
```

This prints `value=20` followed by `value=22`. Returning from `label` does
not invalidate its result, and building the second string does not overwrite
the first. Both remain valid until their arena storage is reclaimed.

The lifetime belongs to the arena, rather than the local variable or function
that first held the string. Resetting `temp_arena` invalidates its previous
runtime strings, including strings returned from other functions. It also
invalidates other allocations made in that temporary arena.

Choose a reset boundary where all earlier temporary allocations are finished:
for example, after completing a request or a frame. Until then, arena storage
accumulates as more runtime strings are built. A short-lived program can leave
final reclamation to runtime shutdown.

## Keeping text beyond a temporary-arena reset

Copying a `string` value copies its view of the bytes, not the bytes themselves.
To preserve text across a reset, copy its bytes into storage with a suitable
lifetime. An arena's `.pr` method from Chapter 8 can do this:

```nerd
label :: fn (value: i32) -> string {
    return $"value={value}"
}

main :: fn () {
    storage := arena(4096)
    defer storage.done()
    temporary := label(42)
    view := temporary
    kept := storage.pr(temporary)
    prn(view)
    temp_arena.reset()
    prn(kept)
}
```

This prints `value=42` twice. `temporary` and `view` borrow the same temporary
bytes and must not be read after the reset. `kept` borrows its own copy from
`storage`, so it survives that reset and remains valid until `storage` is
reset, restored past the allocation, or released. `.pr` copies text into the
arena; it does not print to the console.

## Reclaiming only recent temporary strings

Use a mark and restore when earlier temporary allocations must survive:

```nerd
label :: fn (value: i32) -> string {
    return $"value={value}"
}

main :: fn () {
    earlier := label(7)
    mark := temp_arena.mark()
    recent := label(42)
    prn(recent)
    temp_arena.restore(mark)
    prn(earlier)
    temp_arena.reset()
}
```

This prints `value=42` followed by `value=7`. Restoring the mark invalidates
`recent` but preserves `earlier`, which was allocated before the mark. The
final reset invalidates `earlier` too.

The same lifetime rules apply to an interpolated string stored in a plex,
array, or returned error value. Moving or copying the string view does not
move its bytes. Keep its arena alive until every reader has finished.
