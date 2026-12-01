use std.map
use std.hash

CollisionKey :: plex { id u32 note u32 }
hash_calls: usize = 0
impl Hash for CollisionKey {
    hash :: fn (_self: ^Self) -> u64 { hash_calls += 1 return 7 }
}
impl Eq for CollisionKey {
    eq :: fn (self: Self, other: Self) -> bool { return self.id == other.id }
}

sum_values :: fn [K] (map: ^Map[K, u32]) -> u32
where K: Hash, K: Eq {
    result: u32 = 0
    for entry in map.items() { result += entry.value^ }
    return result
}

basics :: fn () {
    map: Map[string, u32]
    defer map.free()
    assert map.count == 0 && map.slots.count == 0
    assert map.get("missing") == nil && map.get_ptr("missing") == nil
    assert !map.contains("missing")
    map.reserve(0)
    map.delete("missing")
    map.clear()
    assert map.slots.count == 0
    map.set("gnoll", 3)
    map.set("wolf", 7)
    assert map.count == 2 && sum_values(^map) == 10
    storage := map.slots.data
    map.set("gnoll", 4)
    assert map.count == 2 && map.slots.data == storage
    assert (map.get("gnoll") \ 0) == 4
    on map.get_ptr("wolf") { value => value^ += 1 else => { assert no } }
    assert (map.get("wolf") \ 0) == 8
    visited: usize = 0
    for entry in map.items() { entry.value^ += 1 visited += 1 }
    assert visited == 2 && sum_values(^map) == 14
    map.reserve(100)
    assert map.count == 2 && sum_values(^map) == 14
    capacity := map.slots.count
    map.clear()
    assert map.count == 0 && map.slots.count == capacity
    assert map.get("gnoll") == nil
    for _entry in map.items() { assert no }
    map.set("again", 9)
    map.free()
    map.free()
    assert map.count == 0 && map.slots.count == 0
    map.set("after free", 10)
    assert (map.get("after free") \ 0) == 10
}

collisions :: fn () {
    map: Map[CollisionKey, u32]
    defer map.free()
    for i in [0 .. 6] { map.set({ id: i.as(u32) note: 1 }, i.as(u32) + 10) }
    assert map.slots.count == 8 && map.count == 6
    map.delete({ id: 0 note: 99 })
    map.delete({ id: 3 note: 99 })
    map.delete({ id: 5 note: 99 })
    map.delete({ id: 99 note: 99 })
    assert map.count == 3
    assert !map.contains({ id: 0 note: 1 }) && !map.contains({ id: 3 note: 1 })
    assert !map.contains({ id: 5 note: 1 })
    for i in [1 .. 5] {
        on i == 3 => again
        assert (map.get({ id: i.as(u32) note: 0 }) \ 0) == i.as(u32) + 10
    }
    map.set({ id: 1 note: 99 }, 77)
    assert map.count == 3
    for entry in map.items() { assert entry.key.note == 1 }
    before := hash_calls
    map.reserve(200)
    assert hash_calls == before
    assert (map.get({ id: 1 note: 0 }) \ 0) == 77
    for i in [6 .. 100] { map.set({ id: i.as(u32) note: 1 }, i.as(u32)) }
    assert map.count == 97
    for i in [6 .. 100] { assert (map.get({ id: i.as(u32) note: 0 }) \ 0) == i.as(u32) }
}

borrowing :: fn () {
    first: [3]u8 = [97, 0, 98]
    second: [3]u8 = [97, 0, 98]
    key := first[..].as(string)
    other := second[..].as(string)
    assert key == other && key.hash() == other.hash()
    assert key.hash() != "a".hash()
    map: Map[string, u32]
    defer map.free()
    map.set(key, 1)
    map.set(other, 2)
    assert map.count == 1 && (map.get(other) \ 0) == 2
    for entry in map.items() { assert entry.key.data == key.data }
    map.delete(other)
    first[0] = 99
    map.set(key, 3)
    assert (map.get(key) \ 0) == 3

    a: i32 = 4
    b: i32 = 4
    pointers: Map[^i32, u32]
    defer pointers.free()
    pointers.set(^a, 1)
    pointers.set(^b, 2)
    assert pointers.count == 2 && (pointers.get(^a) \ 0) == 1
    a = 9
    assert (pointers.get(^a) \ 0) == 1

    values: [..]u32 = [4, 5]
    defer values.free()
    owners: Map[u32, [..]u32]
    owners.set(1, values)
    owners.free()
    assert values[0] == 4 && values[1] == 5

    optional: Map[u32, ?u32]
    defer optional.free()
    optional.set(1, nil)
    assert optional.contains(1)
    on optional.get(1) { value => { assert value == nil } else => { assert no } }
    assert optional.get(2) == nil
}

randomized :: fn () {
    map: Map[u32, u32]
    defer map.free()
    expected: [97]u32
    present: [97]bool
    count: usize = 0
    state: u32 = 12345
    for _step in [0 .. 2000] {
        state = state * 1664525 + 1013904223
        key := state % 97
        on (state >> 8) % 4 {
            0 => {
                map.delete(key)
                on present[key] => { present[key] = no count -= 1 }
            }
            else => {
                map.set(key, state)
                on !present[key] => { present[key] = yes count += 1 }
                expected[key] = state
            }
        }
        assert map.count == count
        for i in [0 .. 97] {
            assert map.contains(i.as(u32)) == present[i]
            on present[i] => { assert (map.get(i.as(u32)) \ 0) == expected[i] }
        }
    }
    seen: [97]bool
    visited: usize = 0
    for entry in map.items() {
        assert !seen[entry.key] && present[entry.key]
        assert entry.value^ == expected[entry.key]
        seen[entry.key] = yes
        visited += 1
    }
    assert visited == count
}

hash_basics :: fn () {
    assert 0.as(u64).hash() == 0
    assert 1.as(u64).hash() == ((0x5692161d.as(u64) << 32) | 0x100b05e5)
    assert 1.as(u8).hash() == 1.as(u16).hash()
    assert 1.as(u32).hash() == 1.as(u64).hash()
    assert 1.as(usize).hash() == 1.as(u64).hash()
    assert 1.as(i8).hash() == 1.as(i16).hash()
    assert 1.as(i32).hash() == 1.as(i64).hash()
    assert 1.as(isize).hash() == 1.as(i64).hash()
    assert yes.hash() == 1.as(u64).hash() && no.hash() == 0
    signed: Map[i32, bool]
    defer signed.free()
    signed.set(-1, yes)
    signed.set(0, no)
    assert signed.get(-1) == yes && signed.get(0) == no
    flags: Map[bool, u32]
    defer flags.free()
    flags.set(yes, 1)
    flags.set(no, 2)
    assert flags.count == 2
}

main :: fn () {
    basics()
    collisions()
    borrowing()
    randomized()
    hash_basics()
    prn("hash map passed")
}
¬
0
¬
hash map passed
¬

¬
