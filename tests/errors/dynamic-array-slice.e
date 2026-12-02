main :: fn () {
    source: [..]u32 = [1, 2]
    target: []i32 = source
}
¬
{
    "message": "Type mismatch: expected `[]i32`, found `[..]u32`",
    "source_file": "tests/errors/dynamic-array-slice.e",
    "primary_location": {
        "line": 3,
        "column": 21
    },
    "references": [
        {
            "kind": "primary",
            "line": 3,
            "column": 21,
            "length": 6,
            "message": "This expression has type `[..]u32`"
        }
    ],
    "notes": [],
    "help": [
        "Change the expression or annotation so both sides use the same type."
    ]
}
