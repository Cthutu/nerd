get :: fn () -> string\string { return "inner" }
exercise :: fn [T] (value: T) -> T {
    result := value
    for _i in [0 .. 2] {
        on yes => {
            k := 0
            for k < 2 {
                optional: ?T = value
                selected := on optional { value => value else => value }
                result = selected
                on optional => [value] { result = value }
                k += 1
            }
        }
    }
    return result
}
main :: fn () {
    path := "outer"
    for _i in [0 .. 2] {
        on yes => {
            k := 0
            for k < 2 {
                result := on get() { path => path _error! => "failure" }
                assert result == "inner"
                k += 1
            }
        }
    }
    assert path == "outer"
    assert exercise(42) == 42
    assert exercise("text") == "text"
    assert exercise(7) == 7
    prn("nested branch scopes passed")
}
¬
0
¬
nested branch scopes passed
¬

¬
