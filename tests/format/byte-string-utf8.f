main::fn(){
plain:="\xff\x80"
valid:="café 😀"
bytes:=c"\xfe\xff"
bad:="\xc0\xaf\xe0\x80\x80\xed\xa0\x80\xf4\x90\x80\x80\xf0\x9f"
text:=$"bad \xff {1} good café 😀"
triple:="bad\xff\n"
mixed:="\xe2(\xa1"
}
¬
main :: fn () {
    plain := "\xff\x80"
    valid := "café 😀"
    bytes := c"\xfe\xff"
    bad   := "\xc0\xaf\xe0\x80\x80\xed\xa0\x80\xf4\x90\x80\x80\xf0\x9f"
    text  := $"bad \xff {1} good café 😀"

    triple :=
        """
        bad\xff
        """
    mixed := "\xe2(\xa1"
}
¬
main::fn(){on yes{yes=>assert yes else=>assert no}
text:=$"bad \xff {1} good café 😀"
plain:="\xff"
}
¬
main :: fn () {
    on yes {
        yes => assert yes else => assert no
    }
    text := $"bad \xff {1} good café 😀"
    plain := "\xff"
}
