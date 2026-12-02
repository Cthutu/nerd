impl [T] []T { reset_view :: fn (self: ^Self) { self^ = [] } }
main :: fn () {
    values: [..]i32
    values.reset_view()
}
¬
{
    "message": "Type mismatch: expected `dynamic array field .data, .count, .capacity, or defined method`, found `reset_view`",
    "source_file": "tests/errors/slice-method-fallback.e",
    "primary_location": {
        "line": 4,
        "column": 12
    },
    "references": [
        {
            "kind": "primary",
            "line": 4,
            "column": 12,
            "length": 10,
            "message": "This expression has type `reset_view`"
        }
    ],
    "notes": [],
    "help": [
        "Change the expression or annotation so both sides use the same type."
    ]
}
¬
OnlySlice :: trait { marker :: fn (self: Self) -> i32 }
impl OnlySlice for []i32 { marker :: fn (_self: Self) -> i32 { return 1 } }
main :: fn () {
    values: [..]i32
    _n := values.marker()
}
¬
{
    "message": "Type mismatch: expected `dynamic array field .data, .count, .capacity, or defined method`, found `marker`",
    "source_file": "tests/errors/slice-method-fallback.e",
    "primary_location": {
        "line": 5,
        "column": 18
    },
    "references": [
        {
            "kind": "primary",
            "line": 5,
            "column": 18,
            "length": 6,
            "message": "This expression has type `marker`"
        }
    ],
    "notes": [],
    "help": [
        "Change the expression or annotation so both sides use the same type."
    ]
}
