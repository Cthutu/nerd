use std.iterator
main :: fn () {
    values: [..](u32, u32) = [(2, 3)]
    defer values.free()
    value: i32 = 1
    for entry in values.iter() { value *= entry.0 }
}

¬
{
    "message": "Type mismatch: expected `i32`, found `u32`",
    "source_file": "tests/errors/iterator-numeric-inference.e",
    "primary_location": {
        "line": 6,
        "column": 49
    },
    "references": [
        {
            "kind": "primary",
            "line": 6,
            "column": 49,
            "length": 1,
            "message": "This expression has type `u32`"
        }
    ],
    "notes": [],
    "help": [
        "Change the expression or annotation so both sides use the same type."
    ]
}

¬
use std.iterator
main :: fn () {
    values: [..](u8, u8) = [(2, 3)]
    defer values.free()
    value := 300
    for entry in values.iter() { value *= entry.0 }
}

¬
{
    "message": "Type mismatch: expected `u8`, found `out-of-range integer literal`",
    "source_file": "tests/errors/iterator-numeric-inference.e",
    "primary_location": {
        "line": 5,
        "column": 14
    },
    "references": [
        {
            "kind": "primary",
            "line": 5,
            "column": 14,
            "length": 3,
            "message": "This expression has type `out-of-range integer literal`"
        }
    ],
    "notes": [],
    "help": [
        "Change the expression or annotation so both sides use the same type."
    ]
}

¬
