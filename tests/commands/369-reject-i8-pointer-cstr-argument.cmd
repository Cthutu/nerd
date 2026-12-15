take :: fn (text: cstr) {
    prn($"{text}")
}

main :: fn () {
    bytes: [2]i8 = [65, 0]
    take(bytes.data)
}
¬
1
¬

¬
delete
¬

¬
check
¬
error: Type mismatch: expected `cstr`, found `^i8`
 --> 369-reject-i8-pointer-cstr-argument.input.n:7:16
  |
5 | main :: fn () {
6 |     bytes: [2]i8 = [65, 0]
7 |     take(bytes.data)
  |                ^^^^ This expression has type `^i8`
8 | }
  |
help: If the bytes are NUL-terminated, convert explicitly with `.as(cstr)`.
