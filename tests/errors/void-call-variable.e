f :: fn () {}
main :: fn () {
    x := f()
    prn($"{x}")
}
¬
{
    "message": "`f` returns no value",
    "source_file": "tests/errors/void-call-variable.e",
    "primary_location": {
        "line": 3,
        "column": 10
    },
    "references": [
        {
            "kind": "primary",
            "line": 3,
            "column": 10,
            "length": 1,
            "message": "This call produces no value"
        },
        {
            "kind": "secondary",
            "line": 3,
            "column": 5,
            "length": 1,
            "message": "`x` needs a value to store"
        },
        {
            "kind": "secondary",
            "source_file": "tests/errors/void-call-variable.e",
            "line": 1,
            "column": 1,
            "length": 1,
            "message": "`f` is defined here"
        }
    ],
    "notes": [
        "Functions written without `-> Type` return no value."
    ],
    "help": [
        "Add `-> Type` to the declaration of `f` if it returns something, or call it as a statement without assigning it to `x`."
    ]
}
¬
main :: fn () {
    window := create_window(1,
                            2)
    prn($"{window}")
}

ffi "c" {
    create_window (width  : i32,
                   height : i32)
}
¬
{
    "message": "`create_window` returns no value",
    "source_file": "tests/errors/void-call-variable.e",
    "primary_location": {
        "line": 2,
        "column": 15
    },
    "references": [
        {
            "kind": "primary",
            "line": 2,
            "column": 15,
            "length": 13,
            "message": "This call produces no value"
        },
        {
            "kind": "secondary",
            "line": 2,
            "column": 5,
            "length": 6,
            "message": "`window` needs a value to store"
        },
        {
            "kind": "secondary",
            "source_file": "tests/errors/void-call-variable.e",
            "line": 8,
            "column": 5,
            "length": 13,
            "message": "`create_window` is defined here"
        }
    ],
    "notes": [
        "Functions written without `-> Type` return no value."
    ],
    "help": [
        "Add `-> Type` to the declaration of `create_window` if it returns something, or call it as a statement without assigning it to `window`."
    ]
}
¬
Point :: plex { x i32 }

impl Point {
    nudge :: fn (self: ^Point) { self.x += 1 }
}

main :: fn () {
    p := Point { x: 1 }
    z := p.nudge()
    prn($"{z}")
}
¬
{
    "message": "`nudge` returns no value",
    "source_file": "tests/errors/void-call-variable.e",
    "primary_location": {
        "line": 9,
        "column": 12
    },
    "references": [
        {
            "kind": "primary",
            "line": 9,
            "column": 12,
            "length": 5,
            "message": "This call produces no value"
        },
        {
            "kind": "secondary",
            "line": 9,
            "column": 5,
            "length": 1,
            "message": "`z` needs a value to store"
        },
        {
            "kind": "secondary",
            "source_file": "tests/errors/void-call-variable.e",
            "line": 4,
            "column": 5,
            "length": 5,
            "message": "`nudge` is defined here"
        }
    ],
    "notes": [
        "Functions written without `-> Type` return no value."
    ],
    "help": [
        "Add `-> Type` to the declaration of `nudge` if it returns something, or call it as a statement without assigning it to `z`."
    ]
}
¬
main :: fn () {
    inner :: fn (a: i32) { prn($"{a}") }
    y := inner(3)
    prn($"{y}")
}
¬
{
    "message": "`inner` returns no value",
    "source_file": "tests/errors/void-call-variable.e",
    "primary_location": {
        "line": 3,
        "column": 10
    },
    "references": [
        {
            "kind": "primary",
            "line": 3,
            "column": 10,
            "length": 5,
            "message": "This call produces no value"
        },
        {
            "kind": "secondary",
            "line": 3,
            "column": 5,
            "length": 1,
            "message": "`y` needs a value to store"
        },
        {
            "kind": "secondary",
            "source_file": "tests/errors/void-call-variable.e",
            "line": 2,
            "column": 5,
            "length": 5,
            "message": "`inner` is defined here"
        }
    ],
    "notes": [
        "Functions written without `-> Type` return no value."
    ],
    "help": [
        "Add `-> Type` to the declaration of `inner` if it returns something, or call it as a statement without assigning it to `y`."
    ]
}
