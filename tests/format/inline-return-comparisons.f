Rank :: plex { tier usize longest usize }
Entry :: plex { rank Rank }
less :: fn (a: Entry, b: Entry) -> bool {
    on a.rank.tier != b.rank.tier => { return a.rank.tier < b.rank.tier }
    on a.rank.longest != b.rank.longest => { return a.rank.longest > b.rank.longest }
    return no
}
¬
Rank :: plex {
    tier    usize
    longest usize
}

Entry :: plex {
    rank Rank
}

less :: fn (a: Entry, b: Entry) -> bool {
    on a.rank.tier != b.rank.tier => return a.rank.tier < b.rank.tier
    on a.rank.longest != b.rank.longest => return a.rank.longest > b.rank.longest
    return no
}
