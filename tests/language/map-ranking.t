use std.iterator
use std.map
use std.sort

by_count :: fn (a: (string, u32), b: (string, u32)) -> bool {
    return a.1 > b.1
}

main :: fn () {
    counts : Map[string, u32]
    defer counts.free()
    counts.set("wolf", 7)
    counts.set("gnoll", 12)
    counts.set("spider", 3)
    counts.set("boar", 9)
    entries := counts.to_dynamic_array()
    defer entries.free()
    qsort_by(entries[..], by_count)
    for entry in entries[..].take(3) {
        prn($"{entry.0}: {entry.1}")
    }
    for entry in counts.iter().sorted_by(by_count).take(3) {
        prn($"{entry.0}: {entry.1}")
    }
    numbers := [4, 2, 1, 3]
    qsort(numbers[..])
    assert numbers == [1, 2, 3, 4]
}

¬
0
¬
gnoll: 12
boar: 9
wolf: 7
gnoll: 12
boar: 9
wolf: 7
¬

¬

¬
