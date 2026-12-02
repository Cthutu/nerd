# Sorting and iterators

`std.sort` provides `qsort(slice)` and `qsort_by(slice, before)`. Both sort the
borrowed slice in place without allocating. `qsort` uses ascending `Order`;
`qsort_by` takes `fn (a: T, b: T) -> bool`, true when a belongs before b.
The predicate must provide a consistent strict weak ordering. Equal items
may change order: this quicksort is not stable. Three-way partitioning handles
duplicate-heavy data; recursion visits only the smaller partition, bounding
stack use to O(log n). Average running time is O(n log n), worst case O(n^2).
Floating-point callers must supply a consistent policy for NaNs.

`std.iterator` provides typed `Iter[I, T]` adapters. `slice.iter()` yields
shallow values, unlike native array loops which yield pointers. Dynamic arrays can call
`values.iter()` and `values.take(n)` directly through slice value-method fallback.
For fixed arrays, write `values[..].iter()`. `Map.iter()` yields `(key, value)`
copies; the existing `Map.items()` still yields borrowed value pointers.
Custom sources can construct `Iter[State, Item] { source, step }`, with
`step: fn (source: ^State) -> ?Item`. Iterator copies copy state, not allocation
ownership; borrowed storage must outlive consumption.

- `.take(n)` lazily limits source reads. Zero does not read at all. The adapter
  stays exhausted after its first nil and never reads an extra item at its limit.
- `.to_dynamic_array()` consumes a copy of iterator state into a caller-owned
  dynamic array of shallow values. Free that array once with `defer values.free()`.
- `.sorted()` and `.sorted_by(before)` eagerly consume a copy of iterator state,
  sort shallow values and return an iterator borrowing arena storage. Their
  default is `temp_arena`; pass `storage = ^my_arena` for an explicit lifetime.
  Resetting or releasing that arena invalidates the output. Sorting an infinite
  iterator never completes; bound it with `take` first when appropriate.

Sorting uses a temporary owned dynamic array, frees it before returning, and
retains the sorted snapshot in the selected arena. Early `break`, `take(0)` and
partial consumption do not leak an untracked heap owner. Arena storage is
reclaimed on reset/done (temporary arena at normal program shutdown); repeated
sorts in a long-running application should use a scoped arena or reset an arena
only after every iterator borrowing it is finished. No destructor or automatic
per-loop arena reset is implied. Sorting costs O(n) additional snapshot memory.

`source.sorted_by(before).take(3)` sorts the entire source before taking three.
For a map ranking example, see [hash maps](stdlib-map.md#ranking-entries).
