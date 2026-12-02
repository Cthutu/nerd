use std.iterator
main :: fn () {
    entries: [..](u32, u32) = [(3, 2), (5, 1)]
    defer entries.free()
    value := 1
    for entry in entries.iter() {
        value *= entry.0
    }
    assert value == 15
    values: [..]u64 = [70000, 80000]
    defer values.free()
    product := 1
    for item in values { product *= item^ }
    assert product == 5600000000
    prn("iterator inference passed")
}
¬
0
¬
iterator inference passed

¬
hir 0
¬
