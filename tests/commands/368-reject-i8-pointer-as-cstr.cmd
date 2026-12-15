main :: fn () {
    bytes: [2]i8 = [65, 0]
    text: cstr = bytes.data
    prn($"{text}")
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
 --> 368-reject-i8-pointer-as-cstr.input.n:3:24
  |
1 | main :: fn () {
2 |     bytes: [2]i8 = [65, 0]
3 |     text: cstr = bytes.data
  |                        ^^^^ This expression has type `^i8`
4 |     prn($"{text}")
5 | }
  |
help: If the bytes are NUL-terminated, convert explicitly with `.as(cstr)`.
