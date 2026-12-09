grow :: fn (target: ^[..]u8, source: [..]u8) {
    target.append(source)
}
main :: fn () {
    target: [..]u8
    defer target.free()
    source: [..]u8 = ['b', 'c']
    defer source.free()
    target.push('a')
    target.append(source)
    assert target[..].as(string) == "abc"
    grow(^target, source)
    assert target[..].as(string) == "abcbc"
    empty: [..]u8
    target.append(empty)
    grow(^target, empty)
    assert target.count == 5
    items: [..]i32 = [1, 2]
    defer items.free()
    more: [..]i32 = [3]
    defer more.free()
    items.append(more)
    items.append(more[..])
    assert items.count == 4 && items[2] == 3 && items[3] == 3
    prn("dynamic array append passed")
}
¬
0
¬
dynamic array append passed

¬
hir 0
¬
