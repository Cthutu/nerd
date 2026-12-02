use std.iterator
impl [T] []T {
    inspect :: fn (self: Self) -> usize { return self.count }
    reset_view :: fn (self: ^Self) { self^ = [] }
}
main :: fn () {
    values: [..]i32 = [1, 2]
    defer values.free()
    _n := values.inspect()
    _stream := values.iter()
}
¬
[
    {
        "jsonrpc": "2.0",
        "id": 2,
        "method": "textDocument/completion",
        "params": {
            "textDocument": {
                "uri": "file:///test.n"
            },
            "position": {
                "line": 8,
                "character": 17
            }
        }
    }
]
¬
[
    {
        "jsonrpc": "2.0",
        "id": 1,
        "result": {
            "serverInfo": {
                "name": "Nerd LSP",
                "version": "0.1.0"
            },
            "capabilities": {
                "textDocumentSync": {
                    "openClose": true,
                    "change": 2
                },
                "hoverProvider": true,
                "definitionProvider": true,
                "documentSymbolProvider": true,
                "completionProvider": {
                    "triggerCharacters": [
                        ".",
                        "{"
                    ],
                    "resolveProvider": false
                },
                "signatureHelpProvider": {
                    "triggerCharacters": [
                        "(",
                        ","
                    ],
                    "retriggerCharacters": [
                        ",",
                        "\n"
                    ]
                },
                "semanticTokensProvider": {
                    "legend": {
                        "tokenTypes": [
                            "variable",
                            "function",
                            "keyword",
                            "number",
                            "operator",
                            "string"
                        ],
                        "tokenModifiers": [
                            "unnecessary"
                        ]
                    },
                    "full": true
                }
            }
        }
    },
    {
        "jsonrpc": "2.0",
        "method": "textDocument/publishDiagnostics",
        "params": {
            "uri": "file:///test.n",
            "diagnostics": []
        }
    },
    {
        "jsonrpc": "2.0",
        "id": 2,
        "result": [
            {
                "label": "data",
                "kind": 5,
                "detail": "field"
            },
            {
                "label": "count",
                "kind": 5,
                "detail": "field"
            },
            {
                "label": "capacity",
                "kind": 5,
                "detail": "field"
            },
            {
                "label": "append",
                "kind": 2,
                "detail": "method"
            },
            {
                "label": "clear",
                "kind": 2,
                "detail": "method"
            },
            {
                "label": "delete",
                "kind": 2,
                "detail": "method"
            },
            {
                "label": "free",
                "kind": 2,
                "detail": "method"
            },
            {
                "label": "pop",
                "kind": 2,
                "detail": "method"
            },
            {
                "label": "push",
                "kind": 2,
                "detail": "method"
            },
            {
                "label": "reserve_to",
                "kind": 2,
                "detail": "method"
            },
            {
                "label": "reserve_extra",
                "kind": 2,
                "detail": "method"
            },
            {
                "label": "resize_to",
                "kind": 2,
                "detail": "method"
            },
            {
                "label": "swap_delete",
                "kind": 2,
                "detail": "method"
            },
            {
                "label": "resize_undefined_to",
                "kind": 2,
                "detail": "method"
            },
            {
                "label": "extend",
                "kind": 2,
                "detail": "method"
            },
            {
                "label": "extend_undefined",
                "kind": 2,
                "detail": "method"
            },
            {
                "label": "size",
                "kind": 5,
                "detail": "field"
            },
            {
                "label": "inspect",
                "kind": 2,
                "detail": "method"
            },
            {
                "label": "iter",
                "kind": 2,
                "detail": "method"
            },
            {
                "label": "take",
                "kind": 2,
                "detail": "method"
            }
        ]
    },
    {
        "jsonrpc": "2.0",
        "id": 999,
        "result": null
    }
]
