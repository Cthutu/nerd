# Hash Maps

`std.map` provides `Map[K, V]`. A zero-initialised map is ready to use and
allocates nothing until an insertion or a nonzero reservation.

```nerd
use std.map

main :: fn () {
    counts : Map[string, u32]
    defer counts.free()

    counts.set("gnoll", 3)
    counts.set("wolf", (counts.get("wolf") \ 0) + 1)

    for entry in counts.items() {
        prn($"{entry.key} -> {entry.value^}")
    }
}
```

## Operations

| Operation | Result and behaviour |
| --- | --- |
| `count` | Number of occupied entries, as `usize`. |
| `set(key, value)` | Insert or replace a value; returns `void`. An equal replacement key retains the original stored key. |
| `get(key)` | Shallow value copy as `?V`; absence means the key was not found. A stored optional value keeps its own separate presence tag. |
| `get_ptr(key)` | Borrowed `?^V` for reading or modifying a stored value. |
| `contains(key)` | Whether the key exists, independently of its value. |
| `delete(key)` | Remove the entry if present; missing keys are harmless. |
| `reserve(count)` | Reserve room for at least this many entries, retaining existing entries. |
| `clear()` | Remove entries while retaining the allocation. |
| `free()` | Release backing storage and restore the allocation-free empty state. Repeated calls are safe. |
| `to_dynamic_array()` | Caller-owned `[..](K, V)` shallow snapshot; call `free()` on the returned array. |
| `iter()` | Allocation-free tuple-value iterator supporting `take`, `sorted` and `sorted_by`. |
| `items()` | Allocation-free borrowed `MapIterator[K, V]`. |

Iteration order is unspecified. `MapEntry[K, V]` contains a copied `key: K`
and a borrowed `value: ^V`; updating `entry.value^` is allowed. Do not insert,
delete, clear, free or grow the map during iteration. Borrowed value pointers
must not survive structural mutation. As with dynamic arrays, copying an
allocated map does not create an independent owner; call `free()` once on the
owning map.

## Keys And Ownership

Keys require `Hash` and `Eq`. `std.hash` defines the non-cryptographic trait:

```nerd
Hash :: trait {
    hash :: fn (self: ^Self) -> u64
}
```

Hashing is provided for `u8`, `u16`, `u32`, `u64`, `usize`, their signed
counterparts, `bool`, `string` and typed pointers. Integers use a 64-bit mixing
function; strings hash all counted bytes using FNV-1a followed by that mixer.
Strings compare and hash by content, including embedded NUL bytes. Pointers
compare and hash by address, so mutating their pointees does not change a key.
Floating-point hashing is not provided in this first pass.

Application-defined keys can implement `Hash`, and use built-in equality or a
custom `Eq` implementation. Generic library calls retain the caller's trait
implementations. Equal keys must produce equal hashes.

The map copies key and value descriptors; it does not copy or free the
allocations they reference. Borrowed string bytes and other data used by key
hashing/equality must remain alive and unchanged until removal. Replacing a
value for an equal key keeps the original key's storage requirement. Deletion,
clearing and freeing never perform cleanup of referenced keys or values;
payload cleanup belongs to the caller.

## Backing Store

The implementation owns one dynamic array of inline slots containing occupancy,
cached hash, key and value. Slot counts are powers of two, starting at eight;
linear probing wraps with a mask. Growth keeps occupancy at or below 75% and
redistributes entries using their cached hashes. Deletion shifts displaced
entries back where required by their probe paths, without tombstones. The
`slots` field is implementation storage and must not be modified by callers.

Allocation failure follows the runtime's normal allocation policy. Capacity
arithmetic is checked before growing. Neither the map nor its iterators provide
internal synchronisation.

## Ranking entries

```nerd
use std.map
use std.iterator
use std.sort

main :: fn () {
    counts: Map[u32, u32]
    defer counts.free()
    counts.set(10, 2)
    counts.set(20, 7)
    counts.set(30, 4)
    counts.set(40, 9)
    for elem in counts.iter().sorted_by(
        fn (a: (u32, u32), b: (u32, u32)) -> bool { return a.1 > b.1 }
    ).take(3) {
        prn($"{elem.0}: {elem.1}")
    }
}
```

This prints keys 40, 20 and 30 with counts 9, 7 and 4. Use `>` for largest
first, `<` for smallest first. A block-bodied comparator requires `-> bool`.
For deterministic ties, compare keys when counts match.

`to_dynamic_array()` copies keys and values, not their referenced allocations.
Its array is independent of subsequent map mutation, but strings and other
borrowed payloads must stay alive. Sort it with `qsort_by(entries[..], before)`.
See [sorting and iterators](stdlib-iteration.md) for allocation and lifetime rules.
