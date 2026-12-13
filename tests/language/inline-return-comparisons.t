Rank :: plex { tier usize longest usize }
Entry :: plex { rank Rank }
less :: fn (a: Entry, b: Entry) -> bool {
    on a.rank.tier != b.rank.tier => return a.rank.tier < b.rank.tier
    on a.rank.longest != b.rank.longest => return a.rank.longest > b.rank.longest
    return no
}
comparison :: fn (which: usize, a: i32, b: i32) -> bool {
    on which == 0 => return a < b
    on which == 1 => return a <= b
    on which == 2 => return a > b
    on which == 3 => return a >= b
    on which == 4 => return a == b
    on which == 5 => return a != b
    return no
}
guarded :: fn (value: i32, enabled: bool) -> i32 {
    return on value { 0 => return 0 < 0 on enabled => return 1 else => return 2 }
}
Kind :: enum { A B C }
-- Multi-line value tables whose branches end in comparisons: a following
-- branch head (a bare variant here) must not join the comparison's pattern.
tabled :: fn (kind: Kind, value: u8, other: u8) -> bool {
    return on kind {
        A => value == 1 && other != 2
        B => value < other
        C => value >= other
    }
}
main :: fn () {
    prn("begin inline-return-comparisons")
    assert less({ rank: { tier: 1 longest: 0 } }, { rank: { tier: 2 longest: 0 } })
    assert !less({ rank: { tier: 2 longest: 0 } }, { rank: { tier: 1 longest: 0 } })
    assert less({ rank: { tier: 1 longest: 3 } }, { rank: { tier: 1 longest: 2 } })
    assert !less({ rank: { tier: 1 longest: 2 } }, { rank: { tier: 1 longest: 3 } })
    assert comparison(0, 1, 2) && comparison(1, 1, 2)
    assert !comparison(2, 1, 2) && !comparison(3, 1, 2)
    assert !comparison(4, 1, 2) && comparison(5, 1, 2)
    assert guarded(-1, yes) == 1 && guarded(-1, no) == 2
    assert tabled(Kind.A, 1, 3) && !tabled(Kind.A, 1, 2) && !tabled(Kind.A, 2, 3)
    assert tabled(Kind.B, 1, 2) && !tabled(Kind.B, 2, 2)
    assert tabled(Kind.C, 2, 2) && !tabled(Kind.C, 1, 2)
    prn("pass inline-return-comparisons")
}
¬
0
¬
begin inline-return-comparisons
pass inline-return-comparisons
¬

¬
