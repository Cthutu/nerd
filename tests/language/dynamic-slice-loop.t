use std.io

main :: fn () {
    values: [..]i32
    defer values.free()
    values.push(7)
    values.push(11)
    total := 0
    for i in [0 .. 400000] {
        tail := values[(i % 2).as(usize)..]
        total += tail[0]
    }
    prn($"{total}")
}
¬
0
¬
3600000
¬

¬
