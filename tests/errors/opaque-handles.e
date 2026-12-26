InstanceTag :: plex #c {}
DeviceTag :: plex #c {}
Instance :: ^InstanceTag
Device :: ^DeviceTag
main :: fn () {
    instance: Instance = nil
    _device: Device = instance
}
¬
{
  "message": "Type mismatch: expected `^DeviceTag`, found `^InstanceTag`",
  "source_file": "tests/errors/opaque-handles.e",
  "primary_location": {
    "line": 7,
    "column": 23
  },
  "references": [
    {
      "kind": "primary",
      "line": 7,
      "column": 23,
      "length": 8,
      "message": "This expression has type `^InstanceTag`"
    },
    {
      "kind": "secondary",
      "source_file": "tests/errors/opaque-handles.e",
      "line": 2,
      "column": 1,
      "length": 9,
      "message": "Type `DeviceTag` is defined here"
    },
    {
      "kind": "secondary",
      "source_file": "tests/errors/opaque-handles.e",
      "line": 1,
      "column": 1,
      "length": 11,
      "message": "Type `InstanceTag` is defined here"
    }
  ],
  "notes": [],
  "help": [
    "Change the expression or annotation so both sides use the same type."
  ]
}
¬
handles :: use opaque_handles
other :: use other_opaque_handles
main :: fn () {
    instance: handles.Instance = nil
    _other: other.Instance = instance
}
¬
{
  "message": "Type mismatch: expected `^InstanceTag`, found `^InstanceTag`",
  "source_file": "tests/errors/opaque-handles.e",
  "primary_location": {
    "line": 5,
    "column": 30
  },
  "references": [
    {
      "kind": "primary",
      "line": 5,
      "column": 30,
      "length": 8,
      "message": "This expression has type `^InstanceTag`"
    }
  ],
  "notes": [],
  "help": [
    "Change the expression or annotation so both sides use the same type."
  ]
}
