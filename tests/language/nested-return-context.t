Unit :: enum { None Word }
Record :: plex { value i32 }

decode :: fn (value: i32, enabled: bool) -> void\string {
    unit : Unit
    unit = on enabled {
        yes => on value {
            0 => Unit.None
            1 => Unit.Word
            else => return "invalid unit"!
        }
        else => Unit.None
    }
    prn(on unit { None => "none" Word => "word" })
}

optional :: fn (value: i32) -> ?i32 {
    unit: Unit = on value { 0 => Unit.Word else => return nil }
    return on unit { Word => 42 else => 0 }
}

record :: fn (value: i32) -> Record {
    unit: Unit = on value { 0 => Unit.Word else => return { value: 17 } }
    return { value: on unit { Word => 42 else => 0 } }
}

number :: fn (value: i32) -> i32\string {
    unit: Unit = on value {
        0 => Unit.None
        1 => return "bad number"!
        else => return 23
    }
    return on unit { None => 42 else => 0 }
}

main :: fn () {
    for value in [0 .. 3] {
        on decode(value, yes) { _ok => {} error! => prn(error) }
    }
    on decode(3, no) { _ok => {} error! => { assert no, error } }
    assert optional(0) == 42 && optional(1) == nil
    assert record(0).value == 42 && record(1).value == 17
    for value in [0 .. 3] {
        on number(value) { result => prn($"{result}") error! => prn(error) }
    }
    prn("nested return contexts passed")
}
¬
0
¬
none
word
invalid unit
none
42
bad number
23
nested return contexts passed
¬

¬
