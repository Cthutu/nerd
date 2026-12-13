main :: fn () {
    window := create_window(1, 2)
    prn($"{window}")
}

ffi "c" {
    create_window (width  : i32,
                   height : i32)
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
error: `create_window` returns no value
 --> 367-check-void-call-definition-snippet.input.n:2:15
  |
1 | main :: fn () {
2 |     window := create_window(1, 2)
  |               ^^^^^^^^^^^^^ This call produces no value
  |     ~~~~~~ `window` needs a value to store
3 |     prn($"{window}")
4 | }
  |
note: `create_window` is defined here
 --> 367-check-void-call-definition-snippet.input.n:7:5
  |
7 |     create_window (width  : i32,
  |     ~~~~~~~~~~~~~
8 |                    height : i32)
  |
note: Functions written without `-> Type` return no value.
help: Add `-> Type` to the declaration of `create_window` if it returns
      something, or call it as a statement without assigning it to `window`.
