Bounds :: plex { start usize end usize }
Event :: enum { Span(Bounds) Empty }
find :: fn () -> ?Bounds { return Bounds { start: 1 end: 4 } }
optional_slice :: fn (source: string) -> string {
    on find() {
        bounds => {
            selected := source[bounds.start..bounds.end]
            alias := selected
            return alias
        }
        else => {}
    }
    return ""
}
enum_slice :: fn (source: string, event: Event) -> string {
    on event {
        Span(bounds) => {
            selected := source[bounds.start..bounds.end]
            return selected
        }
        Empty => return ""
    }
}
loop_slice :: fn (source: string) -> string {
    for index in [1.as(usize), 2] {
        selected := source[index^..index^ + 3]
        return selected
    }
    return ""
}
array_slice :: fn (source: []u8) -> []u8 {
    on find() => [bounds] {
        selected := source[bounds.start..bounds.end]
        return selected
    }
    return source[..0]
}
main :: fn () {
    source := "hello"
    assert optional_slice(source) == "ell"
    assert enum_slice(source, Event.Span(Bounds { start: 2 end: 5 })) == "llo"
    assert loop_slice(source) == "ell"
    assert array_slice(source.as([]u8)).as(string) == "ell"
    prn("pattern return slices")
}
¬
0
¬
pattern return slices
¬
¬
