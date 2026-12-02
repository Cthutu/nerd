use std.sort
Item :: plex { value i32 }
count :: fn [T] (items: []T) -> usize { return items.count }
change :: fn (items: []i32) { items[0] = 99 }
view :: fn (items: [..]i32) -> []i32 { return items }
optional_view :: fn (items: [..]i32) -> ?[]i32 { return items }
Reader :: plex { marker i32 }
impl Reader {
    size :: fn [T] (_self: Self, items: []T) -> usize { return items.count }
}
calls: i32
once :: fn (items: [..]i32) -> [..]i32 { calls += 1 return items }
main :: fn () {
    items: [..]i32 = [3, 1, 2]
    defer items.free()
    change(items)
    assert items[0] == 99
    assert count(items) == 3
    assert count(items = items) == 3
    reader := Reader { marker: 0 }
    assert reader.size(items) == 3
    maybe := optional_view(items) else { assert no return }
    assert maybe.data == items.data
    assert count[i32](items) == 3
    qsort(items)
    assert items[0] == 1 && items[2] == 99
    callback := change
    callback(items)
    borrowed: []i32 = once(items)
    assert calls == 1 && borrowed.data == items.data
    assert view(items).data == items.data
    empty: [..]i32
    assert count(empty) == 0
    empty_view: []i32 = empty
    assert empty_view.count == 0 && empty_view.data == nil
    empty.push(1)
    empty.clear()
    defer empty.free()
    assert count(empty) == 0
    reserved: []i32 = empty
    assert reserved.count == 0 && reserved.data == empty.data
    objects: [..]Item = [Item { value: 7 }]
    defer objects.free()
    assert count(objects) == 1
    pairs: [..](i32, i32) = [(1, 2)]
    defer pairs.free()
    assert count(pairs) == 1
    nested: [..][]i32 = [items[..]]
    defer nested.free()
    assert count(nested) == 1
    prn("dynamic array slices passed")
}
¬
0
¬
dynamic array slices passed

¬
hir 0
¬
