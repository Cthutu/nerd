-- An unfinished branch forces token fallback for this block.
main::fn(){on yes{yes=>assert yes else=>assert no}
build:=yes
text:=$"No {on build{yes=>"Build" else=>"Run"}} hook"
nested:=$"outer {$"inner {"quoted"}"} tail {"last"}"
plain:=$"escaped \{brace\} {"value"}"
}
¬
-- An unfinished branch forces token fallback for this block.
main :: fn () {
    on yes {
        yes => assert yes else => assert no
    }
    build := yes
    text := $"No {on build{yes=>"Build" else=>"Run"}} hook"
    nested := $"outer {$"inner {"quoted"}"} tail {"last"}"
    plain := $"escaped \{brace\} {"value"}"
}
