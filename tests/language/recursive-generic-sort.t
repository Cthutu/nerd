-- Recursive generic block signatures must be published before their bodies.
countdown :: fn [T] (value: T, count: u32) -> T {
    on count == 0 => return value
    return countdown(value, count - 1)
}
less :: fn [T] (a: T, b: T) -> bool where T: Order { return a < b }
optional_pair :: fn () -> ?(i32, i32) { return (20, 22) }
result_pair :: fn () -> (i32, i32)\string { return (20, 22) }
main :: fn () {
    assert countdown(42, 8) == 42
    assert countdown("yes", 8) == "yes"
    assert less(1, 2)
    assert less(1.0, 2.0)
    on optional_pair() { pair => { assert pair.0 + pair.1 == 42 } else => { assert no } }
    pair := result_pair() \ (0, 0)
    assert pair.0 + pair.1 == 42
    prn("recursive generics, built-in Order and whole tuple payloads passed")
}
¬
0
¬
recursive generics, built-in Order and whole tuple payloads passed
¬

¬

¬
