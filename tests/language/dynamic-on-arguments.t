=== case: dynamic-on-method-arguments ===
main :: fn () -> i32 {
    wait := yes
    bytes : [..]u8
    defer bytes.free()
    bytes.append((on wait { yes => "wait" else => "open" }).as([]u8))
    bytes.append(on !wait { yes => "abc".as([]u8) else => "de".as([]u8) })
    prn(bytes[..].as(string))
    bytes.delete(on wait { yes => 0 else => 1 })
    bytes.swap_delete(on wait { yes => 0 else => 1 })
    prn(bytes[..].as(string))
    bytes.reserve_to(on wait { yes => 32 else => 1 })
    bytes.reserve_extra(on wait { yes => 32 else => 1 })
    bytes.resize_to(on wait { yes => 3 else => 1 })
    bytes.extend(on wait { yes => 2 else => 1 })
    prn($"{bytes.count}")
    bytes.resize_undefined_to(on wait { yes => 1 else => 2 })
    bytes.extend_undefined(on wait { yes => 3 else => 1 })
    prn($"{bytes.count}")
    return 0
}
¬
0
¬
waitde
eitd
5
4
¬
¬
