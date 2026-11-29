take :: fn (_text: string, _number: i32) {}
sample :: fn(_text: string = "é😀", number: i32 = 1) {
    take("é😀", number)
}

¬
[
  {
    "jsonrpc": "2.0",
    "id": 2,
    "method": "textDocument/definition",
    "params": {
      "textDocument": {
        "uri": "file:///test.n"
      },
      "position": {
        "line": 2,
        "character": 16
      }
    }
  },
  {
    "jsonrpc": "2.0",
    "id": 3,
    "method": "textDocument/hover",
    "params": {
      "textDocument": {
        "uri": "file:///test.n"
      },
      "position": {
        "line": 2,
        "character": 16
      }
    }
  },
  {
    "jsonrpc": "2.0",
    "id": 4,
    "method": "textDocument/prepareRename",
    "params": {
      "textDocument": {
        "uri": "file:///test.n"
      },
      "position": {
        "line": 2,
        "character": 16
      }
    }
  },
  {
    "jsonrpc": "2.0",
    "id": 5,
    "method": "textDocument/references",
    "params": {
      "textDocument": {
        "uri": "file:///test.n"
      },
      "position": {
        "line": 2,
        "character": 16
      },
      "context": {
        "includeDeclaration": true
      }
    }
  },
  {
    "jsonrpc": "2.0",
    "id": 6,
    "method": "textDocument/rename",
    "params": {
      "textDocument": {
        "uri": "file:///test.n"
      },
      "position": {
        "line": 2,
        "character": 16
      },
      "newName": "renamed"
    }
  },
  {
    "jsonrpc": "2.0",
    "id": 7,
    "method": "textDocument/documentSymbol",
    "params": {
      "textDocument": {
        "uri": "file:///test.n"
      }
    }
  },
  {
    "jsonrpc": "2.0",
    "id": 8,
    "method": "textDocument/semanticTokens/full",
    "params": {
      "textDocument": {
        "uri": "file:///test.n"
      }
    }
  },
  {
    "jsonrpc": "2.0",
    "method": "textDocument/didChange",
    "params": {
      "textDocument": {
        "uri": "file:///test.n",
        "version": 2
      },
      "contentChanges": [
        {
          "range": {
            "start": {
              "line": 2,
              "character": 11
            },
            "end": {
              "line": 2,
              "character": 13
            }
          },
          "text": ""
        }
      ]
    }
  },
  {
    "jsonrpc": "2.0",
    "id": 9,
    "method": "textDocument/definition",
    "params": {
      "textDocument": {
        "uri": "file:///test.n"
      },
      "position": {
        "line": 2,
        "character": 14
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
        "result": {
            "uri": "file:///test.n",
            "range": {
                "start": {
                    "line": 1,
                    "character": 36
                },
                "end": {
                    "line": 1,
                    "character": 42
                }
            }
        }
    },
    {
        "jsonrpc": "2.0",
        "id": 3,
        "result": {
            "contents": {
                "kind": "markdown",
                "value": "```nerd\nnumber\n```\n\n- Kind: local variable\n- Type: `i32`"
            }
        }
    },
    {
        "jsonrpc": "2.0",
        "id": 4,
        "result": {
            "range": {
                "start": {
                    "line": 2,
                    "character": 16
                },
                "end": {
                    "line": 2,
                    "character": 22
                }
            },
            "placeholder": "number"
        }
    },
    {
        "jsonrpc": "2.0",
        "id": 5,
        "result": [
            {
                "uri": "file:///test.n",
                "range": {
                    "start": {
                        "line": 1,
                        "character": 36
                    },
                    "end": {
                        "line": 1,
                        "character": 42
                    }
                }
            },
            {
                "uri": "file:///test.n",
                "range": {
                    "start": {
                        "line": 2,
                        "character": 16
                    },
                    "end": {
                        "line": 2,
                        "character": 22
                    }
                }
            }
        ]
    },
    {
        "jsonrpc": "2.0",
        "id": 6,
        "result": {
            "changes": {
                "file:///test.n": [
                    {
                        "range": {
                            "start": {
                                "line": 1,
                                "character": 36
                            },
                            "end": {
                                "line": 1,
                                "character": 42
                            }
                        },
                        "newText": "renamed"
                    },
                    {
                        "range": {
                            "start": {
                                "line": 2,
                                "character": 16
                            },
                            "end": {
                                "line": 2,
                                "character": 22
                            }
                        },
                        "newText": "renamed"
                    }
                ]
            }
        }
    },
    {
        "jsonrpc": "2.0",
        "id": 7,
        "result": [
            {
                "name": "take",
                "kind": 12,
                "range": {
                    "start": {
                        "line": 0,
                        "character": 0
                    },
                    "end": {
                        "line": 0,
                        "character": 4
                    }
                },
                "selectionRange": {
                    "start": {
                        "line": 0,
                        "character": 0
                    },
                    "end": {
                        "line": 0,
                        "character": 4
                    }
                },
                "detail": "function"
            },
            {
                "name": "sample",
                "kind": 12,
                "range": {
                    "start": {
                        "line": 1,
                        "character": 0
                    },
                    "end": {
                        "line": 1,
                        "character": 6
                    }
                },
                "selectionRange": {
                    "start": {
                        "line": 1,
                        "character": 0
                    },
                    "end": {
                        "line": 1,
                        "character": 6
                    }
                },
                "detail": "function"
            }
        ]
    },
    {
        "jsonrpc": "2.0",
        "id": 8,
        "result": {
            "data": [
                0,
                0,
                4,
                1,
                0,
                0,
                5,
                1,
                4,
                0,
                0,
                1,
                1,
                4,
                0,
                0,
                2,
                2,
                2,
                0,
                0,
                4,
                5,
                0,
                0,
                0,
                5,
                1,
                4,
                0,
                0,
                2,
                6,
                0,
                0,
                0,
                8,
                7,
                0,
                0,
                0,
                7,
                1,
                4,
                0,
                0,
                2,
                3,
                0,
                0,
                1,
                0,
                6,
                1,
                0,
                0,
                7,
                1,
                4,
                0,
                0,
                1,
                1,
                4,
                0,
                0,
                2,
                2,
                2,
                0,
                0,
                3,
                5,
                0,
                0,
                0,
                5,
                1,
                4,
                0,
                0,
                2,
                6,
                0,
                0,
                0,
                9,
                5,
                5,
                0,
                0,
                7,
                6,
                0,
                0,
                0,
                6,
                1,
                4,
                0,
                0,
                2,
                3,
                0,
                0,
                0,
                6,
                1,
                3,
                0,
                1,
                4,
                4,
                1,
                0,
                0,
                5,
                5,
                5,
                0,
                0,
                7,
                6,
                0,
                0
            ]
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
        "id": 9,
        "result": {
            "uri": "file:///test.n",
            "range": {
                "start": {
                    "line": 1,
                    "character": 36
                },
                "end": {
                    "line": 1,
                    "character": 42
                }
            }
        }
    },
    {
        "jsonrpc": "2.0",
        "id": 999,
        "result": null
    }
]

¬
take :: fn(_text: string, _number: i32) {}
main :: fn() { take("é😀", missing) }

¬
[]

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
            "diagnostics": [
                {
                    "range": {
                        "start": {
                            "line": 1,
                            "character": 27
                        },
                        "end": {
                            "line": 1,
                            "character": 34
                        }
                    },
                    "severity": 1,
                    "source": "nerd",
                    "message": "Unknown symbol `missing`",
                    "relatedInformation": [
                        {
                            "location": {
                                "uri": "file:///test.n",
                                "range": {
                                    "start": {
                                        "line": 1,
                                        "character": 27
                                    },
                                    "end": {
                                        "line": 1,
                                        "character": 34
                                    }
                                }
                            },
                            "message": "help: Add a binding for `missing` or fix the spelling."
                        }
                    ]
                }
            ]
        }
    },
    {
        "jsonrpc": "2.0",
        "id": 999,
        "result": null
    }
]
