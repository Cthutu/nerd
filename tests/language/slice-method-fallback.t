use std.iterator
impl [T] []T {
    pick :: fn (_self: Self) -> i32 { return 1 }
    push :: fn (_self: Self, _value: T) { assert 0 == 1 }
    mutate :: fn (self: Self, value: T) { self[0] = value }
    reset_view :: fn (self: ^Self) { self^ = [] }
}
impl [T] [..]T {
    pick :: fn (_self: Self) -> i32 { return 2 }
}
borrow_once :: fn (values: [..]i32, calls: ^i32) -> [..]i32 {
    calls^ += 1
    return values
}
main :: fn () {
    values: [..]i32 = [3, 1, 2]
    defer values.free()
    values.push(4)
    assert values.count == 4
    calls := 0
    once := borrow_once(values, ^calls).iter()
    assert calls == 1 && once.next() == 3
    assert values.pick() == 2
    values.mutate(8)
    assert values[0] == 8
    stream := values.iter().take(2)
    assert stream.next() == 8 && stream.next() == 1 && stream.next() == nil
    short := values.take(1)
    assert short.next() == 8 && short.next() == nil
    empty: [..]i32
    none := empty.iter()
    assert none.next() == nil
    view := values[..]
    view.reset_view()
    assert view.count == 0 && values.count == 4
    prn("slice method fallback passed")
}
¬
0
¬
slice method fallback passed

¬
hir 0
¬
