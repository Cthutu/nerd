main :: fn () {
    values : [..]u32
    defer values.free()
    choice := yes
    a : u32 = 17
    b : u32 = 42
    values.push(on choice { yes => a else => b })
    assert values[0] == 17
    choice = no
    values.push(on choice { yes => a else => b })
    assert values[1] == 42
    calls : u32 = 0
    values.push(on choice { yes => a else => { calls += 1
 break a + b } })
    assert values[2] == 59 && calls == 1
}

¬
0
¬
¬
¬
