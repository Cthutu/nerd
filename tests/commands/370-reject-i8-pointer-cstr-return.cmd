give :: fn (raw: ^i8) -> cstr {
    return raw
}

main :: fn () {
    bytes: [2]i8 = [65, 0]
    prn($"{give(bytes.data)}")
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
 --> 370-reject-i8-pointer-cstr-return.input.n:2:12
  |
1 | give :: fn (raw: ^i8) -> cstr {
2 |     return raw
  |            ^^^ This expression has type `^i8`
3 | }
4 | 
  |
help: If the bytes are NUL-terminated, convert explicitly with `.as(cstr)`.
