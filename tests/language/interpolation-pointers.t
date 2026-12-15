-- Pointers interpolate as `0x` plus lowercase hex, or `nil` when null.
-- Interpolation never dereferences, even when the pointee has Display.
-- Addresses vary between runs, so the checks compare shapes and identities.
Point :: plex { x i32 y i32 }

impl Display for Point {
    show :: fn (self: ^Self) => $"({self.x}, {self.y})"
}

Plain :: plex { x i32 }

describe :: fn [T] (value: T) -> string
where T: Display {
    return value.show()
}

is_address :: fn (text: string) -> bool {
    on text.count < 3 || text[0] != '0' || text[1] != 'x' => return no
    on text[2] == '0' => return no
    for i in [2 .. text.count] {
        c := text[i]
        on !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) => return no
    }
    return yes
}

main :: fn () {
    x := 1
    y := 2
    p := ^x
    pp := ^p
    plain := Plain { x: 5 }
    point := Point { x: 3, y: 4 }
    none: ^Plain = nil
    names: [2]cstr = [c"a", c"b"]
    pointers: [2]^i32 = [^x, nil]
    prn($"{is_address($"{p}")} {is_address($"{pp}")} {is_address($"{^plain}")}")
    prn($"{$"{^x}" == $"{p}"} {$"{^x}" != $"{^y}"} {$"{p}" != $"{pp}"}")
    prn($"none={none} pair={(none, none)} {pointers[1]}")
    listed := $"{pointers}"
    prn($"{listed[listed.count - 6 ..]} {is_address(listed[1 .. listed.count - 7])}")
    prn($"{is_address(describe(p))} {describe(none)} {p.show() == $"{p}"}")
    prn($"point={is_address($"{^point}")} value={point} deref={(^point)^}")
    prn($"names={names} c={names[0]}")
    -- A plain `^i8` is an ordinary pointer and prints its address; only `cstr`
    -- (from `c"..."` or an explicit `.as(cstr)`) displays as text.
    bytes: [2]i8 = [65, 0]
    raw := bytes.data
    literal: ^i8 = c"b"
    prn($"raw={is_address($"{raw}")} literal={is_address($"{literal}")} text={raw.as(cstr)}")
}
¬
0
¬
yes yes yes
yes yes yes
none=nil pair=(nil, nil) nil
, nil] yes
yes nil yes
point=yes value=(3, 4) deref=(3, 4)
names=[a, b] c=a
raw=yes literal=yes text=A
¬

¬
