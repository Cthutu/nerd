//------------------------------------------------------------------------------
// Concrete syntax tree implementation
//
// Copyright (C)2026 Matt Davies, all rights reserved
//------------------------------------------------------------------------------

#include <compiler/cst/cst.h>

//------------------------------------------------------------------------------

#define CST_NO_VALUE UINT32_MAX
#define CST_BP_HANDLER 7
#define CST_BP_LOGICAL_OR 10
#define CST_BP_LOGICAL_AND 20
#define CST_BP_BITWISE_OR 30
#define CST_BP_BITWISE_XOR 40
#define CST_BP_BITWISE_AND 50
#define CST_BP_EQUALITY 60
#define CST_BP_COMPARISON 70
#define CST_BP_SHIFT 80
#define CST_BP_ADDITIVE 90
#define CST_BP_MULTIPLICATIVE 100
#define CST_BP_FALLBACK 105
#define CST_BP_PREFIX 110

typedef struct {
    const Lexer* lexer;
    u32          token_index;
    Array(CstPlexField) pending_plex_fields;
    Array(u32) token_integer_indices;
    Array(u32) token_float_indices;
    Array(u32) token_string_indices;
    Array(u32) token_symbol_handles;
    bool  allow_statement_boundary;
    bool  stop_before_on_branch_head;
    bool  stop_before_call;
    bool  stop_before_ffi_name;
    bool  stop_before_block_lbrace;
    bool  stop_before_for_body;
    bool* result_type_tokens;
    Cst   cst;
} CstParseState;

internal bool cst_parse_bind(CstParseState* state, u32* out_node);
internal bool cst_parse_variable(CstParseState* state, u32* out_node);
internal bool cst_parse_destructure(CstParseState* state, u32* out_node);
internal bool cst_parse_expr_bp(CstParseState* state, u8 min_bp, u32* out_node);
internal bool cst_parse_on_branch_expr(CstParseState* state, u32* out_node);

internal bool cst_parse_on_extract_binder(CstParseState* state,
                                          u32*           out_symbol,
                                          u32*           out_token);
internal bool cst_parse_pattern(CstParseState* state, u32* out_pattern);
internal bool
cst_pattern_starts_braced_enum_variant(const CstParseState* state);
internal bool cst_parse_enum_variant_pattern(CstParseState* state,
                                             u32*           out_pattern);
internal bool cst_parse_nested_block(CstParseState* state, u32* out_node);
internal bool cst_parse_for(CstParseState* state, u32* out_node);
internal bool cst_parse_top_level_item(CstParseState* state, u32* out_node);
internal bool cst_token_has_newline_before(const CstParseState* state,
                                           u32                  token_index);
internal bool cst_parse_pragma(CstParseState* state, u32* out_node);
internal bool cst_parse_trait(CstParseState* state, u32* out_node);

//------------------------------------------------------------------------------
// Return the current token, or a synthetic EOF token when the cursor is past
// the end of the lexer token stream.

internal Token cst_current_token(const CstParseState* state)
{
    if (state->token_index >= array_count(state->lexer->tokens)) {
        return (Token){
            .kind   = TK_EOF,
            .offset = (u32)state->lexer->source.source.count,
        };
    }

    return state->lexer->tokens[state->token_index];
}

//------------------------------------------------------------------------------
// Return the tracked integer index for the current token when applicable.

internal u32 cst_current_integer_index(const CstParseState* state)
{
    if (state->token_index >= array_count(state->token_integer_indices)) {
        return CST_NO_VALUE;
    }
    return state->token_integer_indices[state->token_index];
}

internal u32 cst_current_float_index(const CstParseState* state)
{
    if (state->token_index >= array_count(state->token_float_indices)) {
        return CST_NO_VALUE;
    }
    return state->token_float_indices[state->token_index];
}

//------------------------------------------------------------------------------
// Return the tracked string index for the current token when applicable.

internal u32 cst_current_string_index(const CstParseState* state)
{
    if (state->token_index >= array_count(state->token_string_indices)) {
        return CST_NO_VALUE;
    }
    return state->token_string_indices[state->token_index];
}

//------------------------------------------------------------------------------
// Return the tracked symbol handle for the current token when applicable.

internal u32 cst_current_symbol_handle(const CstParseState* state)
{
    if (state->token_index >= array_count(state->token_symbol_handles)) {
        return CST_NO_VALUE;
    }
    return state->token_symbol_handles[state->token_index];
}

internal bool cst_current_symbol_is_cstr(const CstParseState* state, cstr name)
{
    if (cst_current_token(state).kind != TK_Symbol) {
        return false;
    }

    u32 symbol_handle = cst_current_symbol_handle(state);
    if (symbol_handle == CST_NO_VALUE) {
        return false;
    }
    return string_eq_cstr(lex_symbol(state->lexer, symbol_handle), name);
}

//------------------------------------------------------------------------------
// Advance to the next token in the lexer stream.

internal void cst_advance(CstParseState* state) { state->token_index++; }

//------------------------------------------------------------------------------
// Return whether the current token matches the expected kind and consume it.

internal bool cst_consume(CstParseState* state, TokenKind expected_kind)
{
    if (cst_current_token(state).kind != expected_kind) {
        return false;
    }

    cst_advance(state);
    return true;
}

//------------------------------------------------------------------------------
// Append one CST node and return its table index.

internal bool cst_emit_node(CstParseState* state, CstNode node, u32* out_index)
{
    if (array_count(state->cst.nodes) >= UINT32_MAX) {
        return false;
    }

    u32 node_index = (u32)array_count(state->cst.nodes);
    array_push(state->cst.nodes, node);
    if (out_index) {
        *out_index = node_index;
    }
    return true;
}

internal bool cst_emit_symbol_ref(CstParseState* state,
                                  u32            token_index,
                                  u32            symbol_handle,
                                  u32*           out_node)
{
    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_SymbolRef,
                             .token_index = token_index,
                             .a           = symbol_handle,
                         },
                         out_node);
}

internal bool cst_parse_plex_literal_field_value(CstParseState* state,
                                                 u32            field_token,
                                                 u32            field_symbol,
                                                 u32*           out_value)
{
    cst_advance(state);
    if (cst_current_token(state).kind == TK_Colon) {
        cst_advance(state);
        bool previous_allow_statement_boundary =
            state->allow_statement_boundary;
        state->allow_statement_boundary = true;
        bool parsed = cst_parse_expr_bp(state, 0, out_value);
        state->allow_statement_boundary = previous_allow_statement_boundary;
        return parsed;
    }

    return cst_emit_symbol_ref(state, field_token, field_symbol, out_value);
}

//------------------------------------------------------------------------------
// Return whether the current token starts a top-level binding.

internal bool cst_starts_binding(const CstParseState* state)
{
    if (state->token_index + 1 >= array_count(state->lexer->tokens)) {
        return false;
    }

    return state->lexer->tokens[state->token_index].kind == TK_Symbol &&
           state->lexer->tokens[state->token_index + 1].kind == TK_Colon;
}

internal TokenKind cst_peek_kind_at(const CstParseState* state, u32 lookahead)
{
    u32 index = state->token_index + lookahead;
    if (index >= array_count(state->lexer->tokens)) {
        return TK_EOF;
    }
    return state->lexer->tokens[index].kind;
}

internal bool cst_starts_variable(const CstParseState* state)
{
    return cst_current_token(state).kind == TK_Symbol &&
           cst_peek_kind_at(state, 1) == TK_Colon &&
           cst_peek_kind_at(state, 2) != TK_Colon;
}

internal bool cst_token_starts_expression(TokenKind kind)
{
    switch (kind) {
    case TK_Integer:
    case TK_Float:
    case TK_String:
    case TK_CString:
    case TK_InterpolatedStringStart:
    case TK_yes:
    case TK_no:
    case TK_nil:
    case TK_LBracket:
    case TK_LBrace:
    case TK_Symbol:
    case TK_Bang:
    case TK_Minus:
    case TK_Tilde:
    case TK_Caret:
    case TK_LParen:
    case TK_fn:
    case TK_on:
    case TK_for:
    case TK_Dollar:
    case TK_At:
        return true;
    default:
        return false;
    }
}

internal bool cst_token_can_continue_on_branch_head(TokenKind kind)
{
    return kind == TK_FatArrow || kind == TK_as || kind == TK_on;
}

internal bool
cst_current_token_starts_on_branch_head(const CstParseState* state)
{
    Token token = cst_current_token(state);
    if (token.kind == TK_else || token.kind == TK_FatArrow) {
        return true;
    }

    if (token.kind == TK_in || token.kind == TK_EqualEqual ||
        token.kind == TK_BangEqual || token.kind == TK_Less ||
        token.kind == TK_LessEqual || token.kind == TK_Greater ||
        token.kind == TK_GreaterEqual) {
        if (cst_token_has_newline_before(state, state->token_index)) {
            return true;
        }

        u32 depth = 0;
        for (u32 i = state->token_index + 1;
             i < array_count(state->lexer->tokens);
             ++i) {
            TokenKind kind = state->lexer->tokens[i].kind;
            // A same-line comparison pattern keeps its head on one line. A
            // following line (a statement-form on, or the next branch of a
            // value table) owns its own arrow, so its arrow must not turn an
            // inline comparison value into a pattern.
            if (depth == 0 && cst_token_has_newline_before(state, i)) {
                return false;
            }
            if (depth == 0 && kind == TK_FatArrow) {
                return true;
            }
            if (depth == 0 &&
                (kind == TK_Comma || kind == TK_RBrace || kind == TK_else)) {
                return false;
            }
            if (kind == TK_LParen || kind == TK_LBrace || kind == TK_LBracket) {
                depth++;
            } else if (kind == TK_RParen || kind == TK_RBrace ||
                       kind == TK_RBracket) {
                if (depth == 0) {
                    return false;
                }
                depth--;
            }
        }
        return false;
    }

    if (token.kind == TK_Symbol) {
        return cst_token_can_continue_on_branch_head(
            cst_peek_kind_at(state, 1));
    }

    if (token.kind == TK_String || token.kind == TK_CString ||
        token.kind == TK_InterpolatedStringStart) {
        return cst_token_can_continue_on_branch_head(
            cst_peek_kind_at(state, 1));
    }

    return false;
}

internal bool
cst_lbrace_starts_on_value_branch_block(const CstParseState* state)
{
    TokenKind first = cst_peek_kind_at(state, 1);
    if (first == TK_else || first == TK_in || first == TK_RBrace) {
        return true;
    }

    if (first != TK_Symbol) {
        return false;
    }

    TokenKind second = cst_peek_kind_at(state, 2);
    return second == TK_Comma || second == TK_FatArrow || second == TK_as ||
           second == TK_on || second == TK_LBrace;
}

internal TokenKind cst_kind_at_stream_index(const CstParseState* state,
                                            u32                  index)
{
    if (index >= array_count(state->lexer->tokens)) {
        return TK_EOF;
    }
    return state->lexer->tokens[index].kind;
}

internal bool cst_skip_balanced_tokens(const CstParseState* state,
                                       u32*                 io_index,
                                       TokenKind            open_kind,
                                       TokenKind            close_kind)
{
    if (cst_kind_at_stream_index(state, *io_index) != open_kind) {
        return false;
    }
    u32 depth = 0;
    while (*io_index < array_count(state->lexer->tokens)) {
        TokenKind kind = cst_kind_at_stream_index(state, *io_index);
        if (kind == open_kind) {
            depth++;
        } else if (kind == close_kind) {
            depth--;
            (*io_index)++;
            return depth == 0;
        } else if (kind == TK_EOF) {
            return false;
        }
        (*io_index)++;
    }
    return false;
}

internal bool cst_skip_until_matching_rbracket(const CstParseState* state,
                                               u32*                 io_index)
{
    u32 paren_depth   = 0;
    u32 bracket_depth = 0;
    u32 brace_depth   = 0;

    while (*io_index < array_count(state->lexer->tokens)) {
        TokenKind kind = cst_kind_at_stream_index(state, *io_index);
        switch (kind) {
        case TK_LParen:
            paren_depth++;
            break;
        case TK_RParen:
            if (paren_depth == 0) {
                return false;
            }
            paren_depth--;
            break;
        case TK_LBracket:
            bracket_depth++;
            break;
        case TK_RBracket:
            if (paren_depth == 0 && brace_depth == 0 && bracket_depth == 0) {
                return true;
            }
            if (bracket_depth == 0) {
                return false;
            }
            bracket_depth--;
            break;
        case TK_LBrace:
            brace_depth++;
            break;
        case TK_RBrace:
            if (brace_depth == 0) {
                return false;
            }
            brace_depth--;
            break;
        case TK_EOF:
            return false;
        default:
            break;
        }
        (*io_index)++;
    }

    return false;
}

internal bool cst_skip_enum_value_tokens(const CstParseState* state,
                                         u32*                 io_index)
{
    u32 start_index   = *io_index;
    u32 paren_depth   = 0;
    u32 bracket_depth = 0;
    u32 brace_depth   = 0;

    while (*io_index < array_count(state->lexer->tokens)) {
        TokenKind kind = cst_kind_at_stream_index(state, *io_index);
        if (kind == TK_EOF) {
            return false;
        }
        if (paren_depth == 0 && bracket_depth == 0 && brace_depth == 0 &&
            kind == TK_RBrace) {
            return true;
        }
        if (paren_depth == 0 && bracket_depth == 0 && brace_depth == 0 &&
            kind == TK_Comma) {
            return true;
        }
        if (*io_index > start_index && paren_depth == 0 && bracket_depth == 0 &&
            brace_depth == 0 && kind == TK_Symbol &&
            cst_token_has_newline_before(state, *io_index)) {
            return true;
        }

        switch (kind) {
        case TK_LParen:
            paren_depth++;
            break;
        case TK_RParen:
            if (paren_depth == 0) {
                return false;
            }
            paren_depth--;
            break;
        case TK_LBracket:
            bracket_depth++;
            break;
        case TK_RBracket:
            if (bracket_depth == 0) {
                return false;
            }
            bracket_depth--;
            break;
        case TK_LBrace:
            brace_depth++;
            break;
        case TK_RBrace:
            if (brace_depth == 0) {
                return false;
            }
            brace_depth--;
            break;
        default:
            break;
        }
        (*io_index)++;
    }

    return false;
}

internal bool cst_skip_type_tokens(const CstParseState* state, u32* io_index)
{
    TokenKind kind = cst_kind_at_stream_index(state, *io_index);
    if (kind == TK_Symbol) {
        (*io_index)++;
        for (;;) {
            if (cst_kind_at_stream_index(state, *io_index) == TK_LBracket) {
                (*io_index)++;
                if (cst_kind_at_stream_index(state, *io_index) == TK_RBracket) {
                    return false;
                }
                for (;;) {
                    if (!cst_skip_type_tokens(state, io_index)) {
                        return false;
                    }
                    if (cst_kind_at_stream_index(state, *io_index) !=
                        TK_Comma) {
                        break;
                    }
                    (*io_index)++;
                    if (cst_kind_at_stream_index(state, *io_index) ==
                        TK_RBracket) {
                        return false;
                    }
                }
                if (cst_kind_at_stream_index(state, *io_index) != TK_RBracket) {
                    return false;
                }
                (*io_index)++;
                continue;
            }
            if (cst_kind_at_stream_index(state, *io_index) == TK_Dot) {
                (*io_index)++;
                if (cst_kind_at_stream_index(state, *io_index) != TK_Symbol) {
                    return false;
                }
                (*io_index)++;
                continue;
            }
            break;
        }
        return true;
    }
    if (kind == TK_Caret) {
        (*io_index)++;
        return cst_skip_type_tokens(state, io_index);
    }
    if (kind == TK_plex || kind == TK_union) {
        (*io_index)++;
        if (cst_kind_at_stream_index(state, *io_index) == TK_LBracket) {
            (*io_index)++;
            if (cst_kind_at_stream_index(state, *io_index) != TK_RBracket &&
                !cst_skip_until_matching_rbracket(state, io_index)) {
                return false;
            }
            if (cst_kind_at_stream_index(state, *io_index) != TK_RBracket) {
                return false;
            }
            (*io_index)++;
        }
        while (kind == TK_plex &&
               cst_kind_at_stream_index(state, *io_index) == TK_Hash) {
            (*io_index)++;
            if (cst_kind_at_stream_index(state, *io_index) != TK_Symbol) {
                return false;
            }
            (*io_index)++;
        }
        if (cst_kind_at_stream_index(state, *io_index) != TK_LBrace) {
            return false;
        }
        (*io_index)++;
        while (cst_kind_at_stream_index(state, *io_index) != TK_RBrace) {
            if (cst_kind_at_stream_index(state, *io_index) == TK_plex ||
                cst_kind_at_stream_index(state, *io_index) == TK_union) {
                if (!cst_skip_type_tokens(state, io_index)) {
                    return false;
                }
                continue;
            }
            if (kind == TK_plex &&
                cst_kind_at_stream_index(state, *io_index) == TK_use) {
                (*io_index)++;
                if (!cst_skip_type_tokens(state, io_index)) {
                    return false;
                }
                continue;
            }
            if (cst_kind_at_stream_index(state, *io_index) == TK_EOF ||
                cst_kind_at_stream_index(state, *io_index) != TK_Symbol) {
                return false;
            }
            (*io_index)++;
            if (!cst_skip_type_tokens(state, io_index)) {
                return false;
            }
            if (cst_kind_at_stream_index(state, *io_index) == TK_Equal) {
                (*io_index)++;
                if (!cst_skip_enum_value_tokens(state, io_index)) {
                    return false;
                }
            }
            if (cst_kind_at_stream_index(state, *io_index) == TK_Comma) {
                (*io_index)++;
                if (cst_kind_at_stream_index(state, *io_index) == TK_RBrace) {
                    break;
                }
            }
        }
        (*io_index)++;
        return true;
    }
    if (kind == TK_enum) {
        (*io_index)++;
        if (cst_kind_at_stream_index(state, *io_index) == TK_LBracket) {
            (*io_index)++;
            if (cst_kind_at_stream_index(state, *io_index) != TK_RBracket &&
                !cst_skip_until_matching_rbracket(state, io_index)) {
                return false;
            }
            if (cst_kind_at_stream_index(state, *io_index) != TK_RBracket) {
                return false;
            }
            (*io_index)++;
        }
        if (cst_kind_at_stream_index(state, *io_index) != TK_LBrace) {
            return false;
        }
        (*io_index)++;
        while (cst_kind_at_stream_index(state, *io_index) != TK_RBrace) {
            if (cst_kind_at_stream_index(state, *io_index) != TK_Symbol) {
                return false;
            }
            (*io_index)++;
            if (cst_kind_at_stream_index(state, *io_index) == TK_LParen) {
                (*io_index)++;
                if (cst_kind_at_stream_index(state, *io_index) != TK_RParen) {
                    for (;;) {
                        if (!cst_skip_type_tokens(state, io_index)) {
                            return false;
                        }
                        if (cst_kind_at_stream_index(state, *io_index) !=
                            TK_Comma) {
                            break;
                        }
                        (*io_index)++;
                    }
                }
                if (cst_kind_at_stream_index(state, *io_index) != TK_RParen) {
                    return false;
                }
                (*io_index)++;
            }
            if (cst_kind_at_stream_index(state, *io_index) == TK_LBrace) {
                (*io_index)++;
                while (cst_kind_at_stream_index(state, *io_index) !=
                       TK_RBrace) {
                    if (cst_kind_at_stream_index(state, *io_index) == TK_EOF ||
                        cst_kind_at_stream_index(state, *io_index) !=
                            TK_Symbol) {
                        return false;
                    }
                    (*io_index)++;
                    if (!cst_skip_type_tokens(state, io_index)) {
                        return false;
                    }
                }
                (*io_index)++;
            }
            if (cst_kind_at_stream_index(state, *io_index) == TK_Equal) {
                (*io_index)++;
                if (!cst_skip_enum_value_tokens(state, io_index)) {
                    return false;
                }
            }
            if (cst_kind_at_stream_index(state, *io_index) == TK_Comma) {
                (*io_index)++;
                if (cst_kind_at_stream_index(state, *io_index) == TK_RBrace) {
                    break;
                }
            }
        }
        (*io_index)++;
        return true;
    }
    if (kind == TK_LBracket) {
        (*io_index)++;
        if (cst_kind_at_stream_index(state, *io_index) != TK_RBracket &&
            !cst_skip_until_matching_rbracket(state, io_index)) {
            return false;
        }
        if (cst_kind_at_stream_index(state, *io_index) != TK_RBracket) {
            return false;
        }
        (*io_index)++;
        return cst_skip_type_tokens(state, io_index);
    }
    if (kind == TK_LParen) {
        (*io_index)++;
        if (!cst_skip_type_tokens(state, io_index)) {
            return false;
        }
        while (cst_kind_at_stream_index(state, *io_index) == TK_Comma) {
            (*io_index)++;
            if (cst_kind_at_stream_index(state, *io_index) == TK_RParen) {
                break;
            }
            if (!cst_skip_type_tokens(state, io_index)) {
                return false;
            }
        }
        if (cst_kind_at_stream_index(state, *io_index) != TK_RParen) {
            return false;
        }
        (*io_index)++;
        return true;
    }
    if (kind != TK_fn) {
        return false;
    }

    (*io_index)++;
    if (cst_kind_at_stream_index(state, *io_index) == TK_LBracket) {
        (*io_index)++;
        if (cst_kind_at_stream_index(state, *io_index) != TK_RBracket &&
            !cst_skip_until_matching_rbracket(state, io_index)) {
            return false;
        }
        if (cst_kind_at_stream_index(state, *io_index) != TK_RBracket) {
            return false;
        }
        (*io_index)++;
    }
    if (cst_kind_at_stream_index(state, *io_index) != TK_LParen) {
        return false;
    }
    (*io_index)++;
    if (cst_kind_at_stream_index(state, *io_index) != TK_RParen) {
        for (;;) {
            if (cst_kind_at_stream_index(state, *io_index) == TK_Symbol &&
                cst_kind_at_stream_index(state, *io_index + 1) == TK_Colon) {
                *io_index += 2;
            }
            if (!cst_skip_type_tokens(state, io_index)) {
                return false;
            }
            if (cst_kind_at_stream_index(state, *io_index) == TK_Comma) {
                (*io_index)++;
                continue;
            }
            break;
        }
        if (cst_kind_at_stream_index(state, *io_index) != TK_RParen) {
            return false;
        }
    }
    (*io_index)++;
    if (cst_kind_at_stream_index(state, *io_index) != TK_ThinArrow) {
        return true;
    }
    (*io_index)++;
    return cst_skip_type_tokens(state, io_index);
}

internal bool
cst_remaining_bind_value_is_type_syntax(const CstParseState* state)
{
    if (cst_current_token(state).kind == TK_plex ||
        cst_current_token(state).kind == TK_union ||
        cst_current_token(state).kind == TK_enum) {
        return true;
    }
    if (cst_current_token(state).kind == TK_Symbol) {
        u32 cursor = state->token_index + 1;
        if (cst_kind_at_stream_index(state, cursor) == TK_LBracket) {
            cursor++;
            if (cst_kind_at_stream_index(state, cursor) != TK_RBracket &&
                !cst_skip_until_matching_rbracket(state, &cursor)) {
                return true;
            }
            if (cst_kind_at_stream_index(state, cursor) == TK_RBracket) {
                cursor++;
            }
        }
        if (cst_kind_at_stream_index(state, cursor) == TK_LBrace) {
            return false;
        }
    }

    u32 token_index = state->token_index;
    if (!cst_skip_type_tokens(state, &token_index)) {
        return false;
    }

    TokenKind next_kind = cst_kind_at_stream_index(state, token_index);
    if (next_kind == TK_LBrace) {
        return false;
    }
    return next_kind == TK_EOF ||
           (cst_token_has_newline_before(state, token_index) &&
            (next_kind == TK_impl || next_kind == TK_pub ||
             next_kind == TK_use || next_kind == TK_on || next_kind == TK_ffi ||
             next_kind == TK_intrinsic)) ||
           (next_kind == TK_Symbol &&
            cst_kind_at_stream_index(state, token_index + 1) == TK_Colon);
}

internal bool cst_starts_annotated_bind(const CstParseState* state)
{
    if (cst_current_token(state).kind != TK_Symbol ||
        cst_peek_kind_at(state, 1) != TK_Colon) {
        return false;
    }
    if (cst_peek_kind_at(state, 2) == TK_Colon) {
        return true;
    }

    u32 type_index = state->token_index + 2;
    if (!cst_skip_type_tokens(state, &type_index)) {
        return false;
    }
    return cst_kind_at_stream_index(state, type_index) == TK_Colon;
}

internal bool cst_starts_assignment(const CstParseState* state)
{
    if (cst_current_token(state).kind != TK_Symbol) {
        return false;
    }

    switch (cst_peek_kind_at(state, 1)) {
    case TK_Equal:
    case TK_PlusEqual:
    case TK_MinusEqual:
    case TK_StarEqual:
    case TK_SlashEqual:
    case TK_PercentEqual:
    case TK_AmpEqual:
    case TK_TildeEqual:
    case TK_PipeEqual:
    case TK_AmpAmpEqual:
    case TK_PipePipeEqual:
    case TK_ShiftLeftEqual:
    case TK_ShiftRightEqual:
        return true;
    default:
        return false;
    }
}

internal bool cst_token_is_assignment_operator(TokenKind kind)
{
    switch (kind) {
    case TK_Equal:
    case TK_PlusEqual:
    case TK_MinusEqual:
    case TK_StarEqual:
    case TK_SlashEqual:
    case TK_PercentEqual:
    case TK_AmpEqual:
    case TK_TildeEqual:
    case TK_PipeEqual:
    case TK_AmpAmpEqual:
    case TK_PipePipeEqual:
    case TK_ShiftLeftEqual:
    case TK_ShiftRightEqual:
        return true;
    default:
        return false;
    }
}

internal bool cst_node_can_be_assignment_target(const Cst* cst, u32 node_index)
{
    const CstNode* node = &cst->nodes[node_index];
    switch (node->kind) {
    case CK_SymbolRef:
    case CK_Field:
    case CK_Index:
    case CK_Slice:
    case CK_Deref:
        return true;
    case CK_Group:
        return cst_node_can_be_assignment_target(cst, node->a);
    default:
        return false;
    }
}

//------------------------------------------------------------------------------
// Return the infix binding powers for the given token kind.

internal bool
cst_infix_binding_power(TokenKind kind, u8* out_left_bp, u8* out_right_bp)
{
    switch (kind) {
    case TK_Equal:
    case TK_PlusEqual:
    case TK_MinusEqual:
    case TK_StarEqual:
    case TK_SlashEqual:
    case TK_PercentEqual:
    case TK_AmpEqual:
    case TK_TildeEqual:
    case TK_PipeEqual:
    case TK_AmpAmpEqual:
    case TK_PipePipeEqual:
    case TK_ShiftLeftEqual:
    case TK_ShiftRightEqual:
        *out_left_bp  = 5;
        *out_right_bp = 5;
        return true;
    case TK_else:
        *out_left_bp  = CST_BP_HANDLER;
        *out_right_bp = CST_BP_HANDLER;
        return true;
    case TK_LParen:
    case TK_LBracket:
    case TK_LBrace:
    case TK_with:
    case TK_Caret:
    case TK_Bang:
    case TK_Question:
        *out_left_bp  = CST_BP_PREFIX + 10;
        *out_right_bp = CST_BP_PREFIX + 10;
        return true;
    case TK_Dot:
        *out_left_bp  = CST_BP_PREFIX + 10;
        *out_right_bp = CST_BP_PREFIX + 10;
        return true;
    case TK_Plus:
    case TK_Minus:
        *out_left_bp  = CST_BP_ADDITIVE;
        *out_right_bp = CST_BP_ADDITIVE + 1;
        return true;
    case TK_ShiftLeft:
    case TK_ShiftRight:
        *out_left_bp  = CST_BP_SHIFT;
        *out_right_bp = CST_BP_SHIFT + 1;
        return true;
    case TK_Less:
    case TK_LessEqual:
    case TK_Greater:
    case TK_GreaterEqual:
    case TK_in:
        *out_left_bp  = CST_BP_COMPARISON;
        *out_right_bp = CST_BP_COMPARISON + 1;
        return true;
    case TK_EqualEqual:
    case TK_BangEqual:
        *out_left_bp  = CST_BP_EQUALITY;
        *out_right_bp = CST_BP_EQUALITY + 1;
        return true;
    case TK_Amp:
        *out_left_bp  = CST_BP_BITWISE_AND;
        *out_right_bp = CST_BP_BITWISE_AND + 1;
        return true;
    case TK_Tilde:
        *out_left_bp  = CST_BP_BITWISE_XOR;
        *out_right_bp = CST_BP_BITWISE_XOR + 1;
        return true;
    case TK_Pipe:
        *out_left_bp  = CST_BP_BITWISE_OR;
        *out_right_bp = CST_BP_BITWISE_OR + 1;
        return true;
    case TK_AmpAmp:
        *out_left_bp  = CST_BP_LOGICAL_AND;
        *out_right_bp = CST_BP_LOGICAL_AND + 1;
        return true;
    case TK_PipePipe:
        *out_left_bp  = CST_BP_LOGICAL_OR;
        *out_right_bp = CST_BP_LOGICAL_OR + 1;
        return true;
    case TK_Star:
    case TK_Slash:
    case TK_Percent:
        *out_left_bp  = CST_BP_MULTIPLICATIVE;
        *out_right_bp = CST_BP_MULTIPLICATIVE + 1;
        return true;
    case TK_Backslash:
        *out_left_bp  = CST_BP_FALLBACK;
        *out_right_bp = CST_BP_FALLBACK;
        return true;

    default:
        return false;
    }
}

internal bool cst_token_has_newline_before(const CstParseState* state,
                                           u32                  token_index)
{
    if (token_index == 0 || token_index >= array_count(state->lexer->tokens)) {
        return false;
    }
    usize previous_end = lex_token_end_offset(
        state->lexer, &state->lexer->tokens[token_index - 1]);
    usize  current_start = state->lexer->tokens[token_index].offset;
    string source        = state->lexer->source.source;
    if (previous_end > current_start) {
        return false;
    }
    for (usize i = previous_end; i < current_start && i < source.count; ++i) {
        if (source.data[i] == '\n') {
            return true;
        }
    }
    return false;
}

internal bool cst_token_is_adjacent_to_previous(const CstParseState* state,
                                                u32 token_index)
{
    if (token_index == 0 || token_index >= array_count(state->lexer->tokens)) {
        return false;
    }
    usize previous_end = lex_token_end_offset(
        state->lexer, &state->lexer->tokens[token_index - 1]);
    return previous_end == state->lexer->tokens[token_index].offset;
}

internal bool cst_postfix_token_can_cross_statement_boundary(TokenKind kind)
{
    return kind == TK_with || kind == TK_Dot;
}

//------------------------------------------------------------------------------
// Parse one expression using Pratt binding powers.

internal bool cst_parse_expr_bp(CstParseState* state, u8 min_bp, u32* out_node);
internal bool cst_parse_variable_payload(CstParseState* state,
                                         u32            token_index,
                                         u32*           out_node);
internal bool cst_parse_fn_expr(CstParseState* state, u32* out_node);
internal bool cst_parse_ffi_def(CstParseState* state,
                                u32*           out_node,
                                bool           allow_block,
                                CstNodeFlag    flags);
internal bool cst_parse_mod_ref(CstParseState* state, u32* out_node);
internal bool cst_parse_use(CstParseState* state, u32* out_node, u8 flags);
internal bool cst_parse_module_path_symbols(CstParseState* state,
                                            Array(u32) * out_symbols);
internal bool cst_emit_use_from_symbols(CstParseState* state,
                                        u32            use_token_index,
                                        u32            path_token_index,
                                        const u32*     symbols,
                                        u32            symbol_count,
                                        u8             flags,
                                        u32*           out_use_node);
internal bool cst_parse_grouped_use_entries(CstParseState* state,
                                            u32            use_token_index,
                                            u8             flags,
                                            Array(u32) * prefix_symbols,
                                            u32* out_first_use_node);
internal bool cst_parse_on_expr(CstParseState* state, u32* out_node);
internal bool cst_parse_type(CstParseState* state, u32* out_node);
internal bool cst_parse_type_primary(CstParseState* state, u32* out_node);
internal bool cst_parse_fn_signature(CstParseState* state,
                                     bool           allow_named_params,
                                     bool           require_return_type,
                                     u32*           out_signature_index);
internal bool cst_parse_callable_signature(CstParseState* state,
                                           TokenKind      introducer,
                                           bool           allow_named_params,
                                           bool           require_return_type,
                                           u32*           out_signature_index);

//------------------------------------------------------------------------------
// Parse one type annotation.

internal bool cst_parse_type_signature(CstParseState* state,
                                       u32*           out_signature_index)
{
    return cst_parse_fn_signature(state, false, false, out_signature_index);
}

internal bool cst_parse_fn_signature(CstParseState* state,
                                     bool           allow_named_params,
                                     bool           require_return_type,
                                     u32*           out_signature_index)
{
    return cst_parse_callable_signature(state,
                                        TK_fn,
                                        allow_named_params,
                                        require_return_type,
                                        out_signature_index);
}

internal bool cst_parse_optional_where_constraints(CstParseState* state,
                                                   u32* out_first_constraint,
                                                   u32* out_constraint_count)
{
    *out_first_constraint = CST_NO_VALUE;
    *out_constraint_count = 0;
    if (cst_current_token(state).kind != TK_where) {
        return true;
    }

    cst_advance(state);
    u32 first_constraint = (u32)array_count(state->cst.where_constraints);
    u32 constraint_count = 0;
    for (;;) {
        if (cst_current_token(state).kind != TK_Symbol) {
            return false;
        }
        u32 token_index  = state->token_index;
        u32 param_symbol = cst_current_symbol_handle(state);
        cst_advance(state);
        if (!cst_consume(state, TK_Colon)) {
            return false;
        }

        u32 trait_type = 0;
        if (!cst_parse_type(state, &trait_type)) {
            return false;
        }
        array_push(state->cst.where_constraints,
                   (CstWhereConstraint){
                       .token_index           = token_index,
                       .param_symbol          = param_symbol,
                       .trait_type_node_index = trait_type,
                   });
        constraint_count++;

        if (cst_current_token(state).kind != TK_Comma) {
            break;
        }
        cst_advance(state);
    }

    *out_first_constraint = first_constraint;
    *out_constraint_count = constraint_count;
    return true;
}

internal bool cst_parse_callable_signature(CstParseState* state,
                                           TokenKind      introducer,
                                           bool           allow_named_params,
                                           bool           require_return_type,
                                           u32*           out_signature_index)
{
    if (introducer != TK_EOF && !cst_consume(state, introducer)) {
        return false;
    }
    u32 generic_params_index = CST_NO_VALUE;
    if (cst_current_token(state).kind == TK_LBracket) {
        cst_advance(state);
        u32 first_symbol = (u32)array_count(state->cst.generic_param_symbols);
        u32 symbol_count = 0;
        if (cst_current_token(state).kind != TK_RBracket) {
            for (;;) {
                if (cst_current_token(state).kind != TK_Symbol) {
                    return false;
                }
                array_push(state->cst.generic_param_symbols,
                           cst_current_symbol_handle(state));
                symbol_count++;
                cst_advance(state);
                if (cst_current_token(state).kind != TK_Comma) {
                    break;
                }
                cst_advance(state);
            }
        }
        if (!cst_consume(state, TK_RBracket)) {
            return false;
        }
        generic_params_index = (u32)array_count(state->cst.generic_params);
        array_push(state->cst.generic_params,
                   (CstGenericParams){
                       .first_symbol = first_symbol,
                       .symbol_count = symbol_count,
                   });
    }
    if (!cst_consume(state, TK_LParen)) {
        return false;
    }

    Array(CstParam) params = NULL;
    u32  param_count       = 0;
    bool is_varargs        = false;
    bool named_varargs     = false;
    u32  varargs_symbol    = CST_NO_VALUE;

    if (cst_current_token(state).kind != TK_RParen) {
        for (;;) {
            if (!require_return_type &&
                cst_current_token(state).kind == TK_Ellipsis) {
                is_varargs = true;
                cst_advance(state);
                break;
            }
            if (allow_named_params) {
                u32 symbol_handle = CST_NO_VALUE;
                if (cst_current_token(state).kind == TK_Symbol &&
                    cst_peek_kind_at(state, 1) == TK_Colon) {
                    symbol_handle = cst_current_symbol_handle(state);
                    cst_advance(state);
                    if (!cst_consume(state, TK_Colon)) {
                        array_free(params);
                        return false;
                    }
                }
                if (cst_current_token(state).kind == TK_Ellipsis) {
                    is_varargs     = true;
                    named_varargs  = true;
                    varargs_symbol = symbol_handle;
                    cst_advance(state);
                    break;
                }
                bool compile_time = false;
                if (cst_current_token(state).kind == TK_Colon) {
                    compile_time = true;
                    cst_advance(state);
                }
                u32 type_node = 0;
                if (!cst_parse_type(state, &type_node)) {
                    array_free(params);
                    return false;
                }
                u32 default_node = CST_NO_VALUE;
                if (cst_current_token(state).kind == TK_Equal) {
                    cst_advance(state);
                    if (!cst_parse_expr_bp(state, 0, &default_node)) {
                        array_free(params);
                        return false;
                    }
                }
                array_push(params,
                           (CstParam){
                               .symbol_handle      = symbol_handle,
                               .type_node_index    = type_node,
                               .default_node_index = default_node,
                               .compile_time       = compile_time,
                           });
            } else {
                u32 symbol_handle = CST_NO_VALUE;
                if (cst_current_token(state).kind == TK_Symbol &&
                    cst_peek_kind_at(state, 1) == TK_Colon) {
                    symbol_handle = cst_current_symbol_handle(state);
                    cst_advance(state);
                    if (!cst_consume(state, TK_Colon)) {
                        array_free(params);
                        return false;
                    }
                }
                if (cst_current_token(state).kind == TK_Ellipsis) {
                    is_varargs     = true;
                    named_varargs  = true;
                    varargs_symbol = symbol_handle;
                    cst_advance(state);
                    break;
                }
                u32 type_node = 0;
                if (!cst_parse_type(state, &type_node)) {
                    array_free(params);
                    return false;
                }
                array_push(params,
                           (CstParam){
                               .symbol_handle      = symbol_handle,
                               .type_node_index    = type_node,
                               .default_node_index = CST_NO_VALUE,
                               .compile_time       = false,
                           });
            }
            ++param_count;
            if (cst_current_token(state).kind == TK_Comma) {
                cst_advance(state);
                if (!require_return_type &&
                    cst_current_token(state).kind == TK_Ellipsis) {
                    is_varargs = true;
                    cst_advance(state);
                    break;
                }
                continue;
            }
            break;
        }
    }

    if (!cst_consume(state, TK_RParen)) {
        array_free(params);
        return false;
    }

    u32 return_type = CST_NO_VALUE;
    if (cst_current_token(state).kind == TK_ThinArrow) {
        cst_advance(state);
        if (!cst_parse_type(state, &return_type)) {
            array_free(params);
            return false;
        }
    } else if (require_return_type) {
        array_free(params);
        return false;
    }

    u32 first_constraint = CST_NO_VALUE;
    u32 constraint_count = 0;
    if (!cst_parse_optional_where_constraints(
            state, &first_constraint, &constraint_count)) {
        array_free(params);
        return false;
    }

    // Nested callback types append their parameters first. Keep this list
    // contiguous, just as the AST signature parser does.
    u32 first_param = (u32)array_count(state->cst.params);
    for (u32 i = 0; i < array_count(params); ++i) {
        array_push(state->cst.params, params[i]);
    }
    array_free(params);
    u32 signature_index = (u32)array_count(state->cst.fn_signatures);
    array_push(state->cst.fn_signatures,
               (CstFnSignature){
                   .first_param            = first_param,
                   .param_count            = param_count,
                   .return_type_node_index = return_type,
                   .generic_params_index   = generic_params_index,
                   .first_constraint       = first_constraint,
                   .constraint_count       = constraint_count,
                   .is_varargs             = is_varargs,
                   .named_varargs          = named_varargs,
                   .varargs_symbol         = varargs_symbol,
               });
    *out_signature_index = signature_index;
    return true;
}

internal bool cst_parse_type(CstParseState* state, u32* out_node)
{
    u32 left = 0;
    if (!cst_parse_type_primary(state, &left)) {
        return false;
    }
    if (cst_current_token(state).kind != TK_Backslash) {
        *out_node = left;
        return true;
    }
    u32 token_index = state->token_index;
    if (state->result_type_tokens) {
        state->result_type_tokens[token_index] = true;
    }
    cst_advance(state);
    u32 error_type = 0;
    if (!cst_parse_type(state, &error_type)) {
        return false;
    }
    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_TypeResult,
                             .token_index = token_index,
                             .a           = left,
                             .b           = error_type,
                         },
                         out_node);
}

internal bool cst_parse_type_primary(CstParseState* state, u32* out_node)
{
    Token token = cst_current_token(state);

    if (token.kind == TK_Question) {
        u32 token_index = state->token_index;
        cst_advance(state);
        u32 payload = 0;
        if (!cst_parse_type_primary(state, &payload)) {
            return false;
        }
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_TypeOptional,
                                 .token_index = token_index,
                                 .a           = payload,
                             },
                             out_node);
    }

    if (token.kind == TK_Bang) {
        u32 token_index = state->token_index;
        cst_advance(state);
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_TypeNever,
                                 .token_index = token_index,
                             },
                             out_node);
    }

    if (token.kind == TK_Symbol) {
        u32 symbol_handle = cst_current_symbol_handle(state);
        if (symbol_handle == CST_NO_VALUE) {
            return false;
        }

        u32 target_node = 0;
        cst_advance(state);
        if (!cst_emit_node(state,
                           (CstNode){
                               .kind        = CK_SymbolRef,
                               .token_index = state->token_index - 1,
                               .a           = symbol_handle,
                           },
                           &target_node)) {
            return false;
        }

        for (;;) {
            if (cst_current_token(state).kind == TK_LBracket) {
                u32 lbracket = state->token_index;
                cst_advance(state);
                Array(u32) args = {0};
                if (cst_current_token(state).kind != TK_RBracket) {
                    for (;;) {
                        u32 arg_node = 0;
                        if (!cst_parse_type(state, &arg_node)) {
                            array_free(args);
                            return false;
                        }
                        array_push(args, arg_node);
                        if (cst_current_token(state).kind != TK_Comma) {
                            break;
                        }
                        cst_advance(state);
                    }
                }
                if (!cst_consume(state, TK_RBracket)) {
                    array_free(args);
                    return false;
                }
                // Nested applications append their own items while parsing.
                // Publish this application's arguments only after all children.
                u32 first_arg = (u32)array_count(state->cst.tuple_items);
                u32 arg_count = (u32)array_count(args);
                for (u32 i = 0; i < arg_count; ++i) {
                    array_push(state->cst.tuple_items, args[i]);
                }
                array_free(args);
                u32 apply_index =
                    (u32)array_count(state->cst.type_applications);
                array_push(state->cst.type_applications,
                           (CstTypeApplyInfo){
                               .target_node_index = target_node,
                               .first_arg         = first_arg,
                               .arg_count         = arg_count,
                           });
                if (!cst_emit_node(state,
                                   (CstNode){
                                       .kind        = CK_TypeApply,
                                       .token_index = lbracket,
                                       .a           = apply_index,
                                   },
                                   &target_node)) {
                    return false;
                }
                continue;
            }
            if (cst_current_token(state).kind == TK_Dot) {
                u32 dot_token = state->token_index;
                cst_advance(state);
                if (cst_current_token(state).kind != TK_Symbol) {
                    return false;
                }
                u32 field_symbol = cst_current_symbol_handle(state);
                if (field_symbol == CST_NO_VALUE) {
                    return false;
                }
                cst_advance(state);
                if (!cst_emit_node(state,
                                   (CstNode){
                                       .kind        = CK_Field,
                                       .token_index = dot_token + 1,
                                       .a           = target_node,
                                       .b           = field_symbol,
                                   },
                                   &target_node)) {
                    return false;
                }
                continue;
            }
            break;
        }
        *out_node = target_node;
        return true;
    }

    if (token.kind == TK_LParen) {
        u32 token_index = state->token_index;
        cst_advance(state);
        Array(u32) items = NULL;
        u32 item         = 0;
        if (!cst_parse_type(state, &item)) {
            return false;
        }
        array_push(items, item);

        bool is_tuple = false;
        while (cst_current_token(state).kind == TK_Comma) {
            is_tuple = true;
            cst_advance(state);
            if (cst_current_token(state).kind == TK_RParen) {
                break;
            }
            if (!cst_parse_type(state, &item)) {
                array_free(items);
                return false;
            }
            array_push(items, item);
        }
        if (!cst_consume(state, TK_RParen)) {
            array_free(items);
            return false;
        }
        if (!is_tuple) {
            *out_node = items[0];
            array_free(items);
            return true;
        }
        u32 first_item = (u32)array_count(state->cst.tuple_items);
        for (u32 i = 0; i < array_count(items); ++i) {
            array_push(state->cst.tuple_items, items[i]);
        }
        u32 item_count = (u32)array_count(items);
        array_free(items);
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_TypeTuple,
                                 .token_index = token_index,
                                 .a           = first_item,
                                 .b           = item_count,
                             },
                             out_node);
    }

    if (token.kind == TK_LBracket) {
        u32 token_index = state->token_index;
        cst_advance(state);
        if (cst_current_token(state).kind == TK_Range) {
            cst_advance(state);
            if (!cst_consume(state, TK_RBracket)) {
                return false;
            }
            u32 element_type = 0;
            if (!cst_parse_type_primary(state, &element_type)) {
                return false;
            }
            return cst_emit_node(state,
                                 (CstNode){
                                     .kind        = CK_TypeDynamicArray,
                                     .token_index = token_index,
                                     .a           = CST_NO_VALUE,
                                     .b           = element_type,
                                 },
                                 out_node);
        }
        if (cst_current_token(state).kind == TK_RBracket) {
            cst_advance(state);
            u32 element_type = 0;
            if (!cst_parse_type_primary(state, &element_type)) {
                return false;
            }
            return cst_emit_node(state,
                                 (CstNode){
                                     .kind        = CK_TypeSlice,
                                     .token_index = token_index,
                                     .a           = element_type,
                                 },
                                 out_node);
        }
        u32 length = 0;
        if (!cst_parse_expr_bp(state, 0, &length)) {
            return false;
        }
        if (cst_current_token(state).kind == TK_Range) {
            cst_advance(state);
            if (!cst_consume(state, TK_RBracket)) {
                return false;
            }
            u32 element_type = 0;
            if (!cst_parse_type_primary(state, &element_type)) {
                return false;
            }
            return cst_emit_node(state,
                                 (CstNode){
                                     .kind        = CK_TypeDynamicArray,
                                     .token_index = token_index,
                                     .a           = length,
                                     .b           = element_type,
                                 },
                                 out_node);
        }
        if (!cst_consume(state, TK_RBracket)) {
            return false;
        }
        u32 element_type = 0;
        if (!cst_parse_type_primary(state, &element_type)) {
            return false;
        }
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_TypeArray,
                                 .token_index = token_index,
                                 .a           = length,
                                 .b           = element_type,
                             },
                             out_node);
    }

    if (token.kind == TK_Caret) {
        u32 token_index = state->token_index;
        cst_advance(state);
        u32 pointee_type = 0;
        if (!cst_parse_type_primary(state, &pointee_type)) {
            return false;
        }
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_TypePointer,
                                 .token_index = token_index,
                                 .a           = pointee_type,
                             },
                             out_node);
    }

    if (token.kind == TK_plex || token.kind == TK_union) {
        u32  token_index = state->token_index;
        bool is_union    = token.kind == TK_union;
        cst_advance(state);
        u32 generic_params_index = CST_NO_VALUE;
        if (cst_current_token(state).kind == TK_LBracket) {
            cst_advance(state);
            u32 first_symbol =
                (u32)array_count(state->cst.generic_param_symbols);
            u32 symbol_count = 0;
            if (cst_current_token(state).kind != TK_RBracket) {
                for (;;) {
                    if (cst_current_token(state).kind != TK_Symbol) {
                        return false;
                    }
                    array_push(state->cst.generic_param_symbols,
                               cst_current_symbol_handle(state));
                    symbol_count++;
                    cst_advance(state);
                    if (cst_current_token(state).kind != TK_Comma) {
                        break;
                    }
                    cst_advance(state);
                }
            }
            if (!cst_consume(state, TK_RBracket)) {
                return false;
            }
            generic_params_index = (u32)array_count(state->cst.generic_params);
            array_push(state->cst.generic_params,
                       (CstGenericParams){
                           .first_symbol = first_symbol,
                           .symbol_count = symbol_count,
                       });
        }
        u32 flags = is_union ? CPTF_Union : CPTF_None;
        while (!is_union && cst_current_token(state).kind == TK_Hash) {
            cst_advance(state);
            if (cst_current_token(state).kind != TK_Symbol) {
                return false;
            }
            string annotation =
                lex_symbol(state->lexer, cst_current_symbol_handle(state));
            if (string_eq(annotation, s("c"))) {
                flags |= CPTF_C;
            } else if (string_eq(annotation, s("packed"))) {
                flags |= CPTF_C | CPTF_Packed;
            } else {
                return false;
            }
            cst_advance(state);
        }
        if (!cst_consume(state, TK_LBrace)) {
            return false;
        }
        u32 first_pending = (u32)array_count(state->pending_plex_fields);
        u32 field_count   = 0;
        while (cst_current_token(state).kind != TK_RBrace) {
            if (!is_union && cst_current_token(state).kind == TK_Symbol &&
                cst_peek_kind_at(state, 1) == TK_LBrace) {
                u32 storage_token = state->token_index;
                u32 storage_type  = 0;
                if (!cst_parse_type(state, &storage_type) ||
                    !cst_consume(state, TK_LBrace)) {
                    return false;
                }
                u32 first_bit_field =
                    (u32)array_count(state->cst.plex_bit_fields);
                u32 bit_field_count = 0;
                while (cst_current_token(state).kind != TK_RBrace) {
                    if (cst_current_token(state).kind != TK_Symbol) {
                        return false;
                    }
                    u32 bit_token  = state->token_index;
                    u32 bit_symbol = cst_current_symbol_handle(state);
                    cst_advance(state);
                    u32 type_node = U32_MAX;
                    if (cst_current_token(state).kind != TK_Colon &&
                        !cst_parse_type(state, &type_node)) {
                        return false;
                    }
                    if (!cst_consume(state, TK_Colon)) {
                        return false;
                    }
                    u32  width_node        = 0;
                    bool previous_boundary = state->allow_statement_boundary;
                    state->allow_statement_boundary = true;
                    bool parsed = cst_parse_expr_bp(state, 0, &width_node);
                    state->allow_statement_boundary = previous_boundary;
                    if (!parsed) {
                        return false;
                    }
                    array_push(state->cst.plex_bit_fields,
                               (CstPlexBitField){
                                   .token_index      = bit_token,
                                   .symbol_handle    = bit_symbol,
                                   .type_node_index  = type_node,
                                   .width_node_index = width_node,
                               });
                    bit_field_count++;
                    if (cst_current_token(state).kind == TK_Comma) {
                        cst_advance(state);
                    }
                }
                if (!cst_consume(state, TK_RBrace)) {
                    return false;
                }
                array_push(state->pending_plex_fields,
                           (CstPlexField){
                               .token_index     = storage_token,
                               .symbol_handle   = U32_MAX,
                               .type_node_index = storage_type,
                               .first_bit_field = first_bit_field,
                               .bit_field_count = bit_field_count,
                               .bit_field_group = true,
                               .embedded        = false,
                           });
                field_count++;
                continue;
            }
            if (cst_current_token(state).kind == TK_plex ||
                cst_current_token(state).kind == TK_union) {
                u32 member_token = state->token_index;
                u32 type_node    = 0;
                if (!cst_parse_type(state, &type_node)) {
                    return false;
                }
                array_push(state->pending_plex_fields,
                           (CstPlexField){
                               .token_index     = member_token,
                               .symbol_handle   = U32_MAX,
                               .type_node_index = type_node,
                               .first_bit_field = U32_MAX,
                               .embedded        = true,
                           });
                field_count++;
                continue;
            }
            if (!is_union && cst_current_token(state).kind == TK_use) {
                u32 use_token = state->token_index;
                cst_advance(state);
                u32 type_node = 0;
                if (!cst_parse_type(state, &type_node)) {
                    return false;
                }
                array_push(state->pending_plex_fields,
                           (CstPlexField){
                               .token_index     = use_token,
                               .symbol_handle   = U32_MAX,
                               .type_node_index = type_node,
                               .first_bit_field = U32_MAX,
                               .embedded        = true,
                           });
                field_count++;
                continue;
            }
            if (cst_current_token(state).kind != TK_Symbol) {
                return false;
            }
            u32 field_token  = state->token_index;
            u32 field_symbol = cst_current_symbol_handle(state);
            cst_advance(state);
            u32 type_node = 0;
            if (!cst_parse_type(state, &type_node)) {
                return false;
            }
            array_push(state->pending_plex_fields,
                       (CstPlexField){
                           .token_index     = field_token,
                           .symbol_handle   = field_symbol,
                           .type_node_index = type_node,
                           .first_bit_field = U32_MAX,
                           .embedded        = false,
                       });
            field_count++;
        }
        if (!cst_consume(state, TK_RBrace)) {
            return false;
        }
        u32 first_field = (u32)array_count(state->cst.plex_fields);
        for (u32 i = first_pending; i < array_count(state->pending_plex_fields);
             ++i) {
            array_push(state->cst.plex_fields, state->pending_plex_fields[i]);
        }
        if (state->pending_plex_fields) {
            __array_count(state->pending_plex_fields) = first_pending;
        }
        u32 plex_type_index = (u32)array_count(state->cst.plex_types);
        array_push(state->cst.plex_types,
                   (CstPlexTypeInfo){
                       .first_field          = first_field,
                       .field_count          = field_count,
                       .generic_params_index = generic_params_index,
                       .flags                = flags,
                   });
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_TypePlex,
                                 .token_index = token_index,
                                 .a           = plex_type_index,
                             },
                             out_node);
    }

    if (token.kind == TK_enum) {
        u32 token_index = state->token_index;
        cst_advance(state);
        u32 generic_params_index = CST_NO_VALUE;
        if (cst_current_token(state).kind == TK_LBracket) {
            cst_advance(state);
            u32 first_symbol =
                (u32)array_count(state->cst.generic_param_symbols);
            u32 symbol_count = 0;
            if (cst_current_token(state).kind != TK_RBracket) {
                for (;;) {
                    if (cst_current_token(state).kind != TK_Symbol) {
                        return false;
                    }
                    array_push(state->cst.generic_param_symbols,
                               cst_current_symbol_handle(state));
                    symbol_count++;
                    cst_advance(state);
                    if (cst_current_token(state).kind != TK_Comma) {
                        break;
                    }
                    cst_advance(state);
                }
            }
            if (!cst_consume(state, TK_RBracket)) {
                return false;
            }
            generic_params_index = (u32)array_count(state->cst.generic_params);
            array_push(state->cst.generic_params,
                       (CstGenericParams){
                           .first_symbol = first_symbol,
                           .symbol_count = symbol_count,
                       });
        }
        if (!cst_consume(state, TK_LBrace)) {
            return false;
        }
        u32 first_variant = (u32)array_count(state->cst.enum_variants);
        u32 variant_count = 0;
        while (cst_current_token(state).kind != TK_RBrace) {
            if (cst_current_token(state).kind != TK_Symbol) {
                return false;
            }
            u32  variant_token      = state->token_index;
            u32  variant_symbol     = cst_current_symbol_handle(state);
            u32  variant_type_node  = U32_MAX;
            u32  variant_value_node = U32_MAX;
            bool braced_payload     = false;
            cst_advance(state);
            if (cst_current_token(state).kind == TK_LBrace) {
                braced_payload = true;
                u32 lbrace     = state->token_index;
                cst_advance(state);
                u32 first_field = (u32)array_count(state->cst.plex_fields);
                u32 field_count = 0;
                while (cst_current_token(state).kind != TK_RBrace) {
                    if (cst_current_token(state).kind != TK_Symbol) {
                        return false;
                    }
                    u32 field_token  = state->token_index;
                    u32 field_symbol = cst_current_symbol_handle(state);
                    cst_advance(state);
                    u32 type_node = 0;
                    if (!cst_parse_type(state, &type_node)) {
                        return false;
                    }
                    array_push(state->cst.plex_fields,
                               (CstPlexField){
                                   .token_index     = field_token,
                                   .symbol_handle   = field_symbol,
                                   .type_node_index = type_node,
                               });
                    field_count++;
                }
                if (!cst_consume(state, TK_RBrace)) {
                    return false;
                }
                u32 plex_type_index = (u32)array_count(state->cst.plex_types);
                array_push(state->cst.plex_types,
                           (CstPlexTypeInfo){
                               .first_field          = first_field,
                               .field_count          = field_count,
                               .generic_params_index = U32_MAX,
                               .flags                = CPTF_None,
                           });
                if (!cst_emit_node(state,
                                   (CstNode){
                                       .kind        = CK_TypePlex,
                                       .token_index = lbrace,
                                       .a           = plex_type_index,
                                   },
                                   &variant_type_node)) {
                    return false;
                }
            }
            if (cst_current_token(state).kind == TK_LParen) {
                u32 lparen = state->token_index;
                cst_advance(state);
                Array(u32) items = NULL;
                if (cst_current_token(state).kind != TK_RParen) {
                    for (;;) {
                        u32 item = 0;
                        if (!cst_parse_type(state, &item)) {
                            array_free(items);
                            return false;
                        }
                        array_push(items, item);
                        if (cst_current_token(state).kind != TK_Comma) {
                            break;
                        }
                        cst_advance(state);
                    }
                }
                if (!cst_consume(state, TK_RParen)) {
                    array_free(items);
                    return false;
                }
                if (array_count(items) == 1) {
                    variant_type_node = items[0];
                    array_free(items);
                } else {
                    u32 first_item = (u32)array_count(state->cst.tuple_items);
                    for (u32 i = 0; i < array_count(items); ++i) {
                        array_push(state->cst.tuple_items, items[i]);
                    }
                    u32 item_count = (u32)array_count(items);
                    array_free(items);
                    if (!cst_emit_node(state,
                                       (CstNode){
                                           .kind        = CK_TypeTuple,
                                           .token_index = lparen,
                                           .a           = first_item,
                                           .b           = item_count,
                                       },
                                       &variant_type_node)) {
                        return false;
                    }
                }
            }
            if (cst_current_token(state).kind == TK_Equal) {
                cst_advance(state);
                bool previous_boundary = state->allow_statement_boundary;
                state->allow_statement_boundary = true;
                bool parsed = cst_parse_expr_bp(state, 0, &variant_value_node);
                state->allow_statement_boundary = previous_boundary;
                if (!parsed) {
                    return false;
                }
            }
            array_push(state->cst.enum_variants,
                       (CstEnumVariant){
                           .token_index      = variant_token,
                           .symbol_handle    = variant_symbol,
                           .type_node_index  = variant_type_node,
                           .value_node_index = variant_value_node,
                           .braced_payload   = braced_payload,
                       });
            variant_count++;
            if (cst_current_token(state).kind == TK_Comma) {
                cst_advance(state);
                if (cst_current_token(state).kind == TK_RBrace) {
                    break;
                }
            }
        }
        if (!cst_consume(state, TK_RBrace)) {
            return false;
        }
        u32 enum_type_index = (u32)array_count(state->cst.enum_types);
        array_push(state->cst.enum_types,
                   (CstEnumTypeInfo){
                       .first_variant        = first_variant,
                       .variant_count        = variant_count,
                       .generic_params_index = generic_params_index,
                   });
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_TypeEnum,
                                 .token_index = token_index,
                                 .a           = enum_type_index,
                             },
                             out_node);
    }

    if (token.kind != TK_fn) {
        return false;
    }

    u32 token_index     = state->token_index;
    u32 signature_index = 0;
    if (!cst_parse_type_signature(state, &signature_index)) {
        return false;
    }

    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_TypeFn,
                             .token_index = token_index,
                             .a           = signature_index,
                         },
                         out_node);
}

//------------------------------------------------------------------------------
// Return whether one CST node already represents a string-literal chain.

internal bool cst_node_is_stringish(const Cst* cst, u32 node_index)
{
    switch (cst->nodes[node_index].kind) {
    case CK_StringLiteral:
    case CK_StringConcat:
    case CK_InterpolatedString:
        return true;
    default:
        return false;
    }
}

internal bool cst_emit_interpolated_string_continuation(CstParseState* state,
                                                        u32  token_index,
                                                        u32  left_index,
                                                        u32  right_index,
                                                        u32* out_node)
{
    CstKind left_kind        = state->cst.nodes[left_index].kind;
    u32     left_token_index = state->cst.nodes[left_index].token_index;
    u32     left_a           = state->cst.nodes[left_index].a;
    u32     left_b           = state->cst.nodes[left_index].b;
    CstNode right_copy       = state->cst.nodes[right_index];
    ASSERT(left_kind == CK_InterpolatedString,
           "Expected interpolated string on lhs");
    UNUSED(left_kind);

    u32 part_start = (u32)array_count(state->cst.nodes);
    for (u32 i = left_a; i < left_b; ++i) {
        if (!cst_emit_node(state, state->cst.nodes[i], NULL)) {
            return false;
        }
    }

    if (right_copy.kind == CK_StringLiteral) {
        if (!cst_emit_node(state, right_copy, NULL)) {
            return false;
        }
    } else if (right_copy.kind == CK_InterpolatedString) {
        for (u32 i = right_copy.a; i < right_copy.b; ++i) {
            if (!cst_emit_node(state, state->cst.nodes[i], NULL)) {
                return false;
            }
        }
    } else {
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_StringConcat,
                                 .token_index = token_index,
                                 .a           = left_index,
                                 .b           = right_index,
                             },
                             out_node);
    }

    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_InterpolatedString,
                             .token_index = left_token_index,
                             .a           = part_start,
                             .b           = (u32)array_count(state->cst.nodes),
                         },
                         out_node);
}

//------------------------------------------------------------------------------
// Parse one interpolated string expression into a contiguous part range.

internal bool cst_parse_interpolated_string(CstParseState* state, u32* out_node)
{
    typedef struct {
        bool is_expr;
        u32  token_index;
        u32  payload;
        u32  format;
    } InterpPart;

    u32 token_index         = state->token_index;
    Array(InterpPart) parts = NULL;
    cst_advance(state);

    for (;;) {
        Token token = cst_current_token(state);

        if (token.kind == TK_InterpolatedStringEnd) {
            cst_advance(state);

            u32 part_start = (u32)array_count(state->cst.nodes);
            for (u32 i = 0; i < array_count(parts); ++i) {
                if (!cst_emit_node(state,
                                   (CstNode){
                                       .kind        = parts[i].is_expr
                                                          ? CK_InterpPartExpr
                                                          : CK_StringLiteral,
                                       .token_index = parts[i].token_index,
                                       .a           = parts[i].payload,
                                       .b           = parts[i].format,
                                   },
                                   NULL)) {
                    array_free(parts);
                    return false;
                }
            }

            array_free(parts);
            return cst_emit_node(state,
                                 (CstNode){
                                     .kind        = CK_InterpolatedString,
                                     .token_index = token_index,
                                     .a           = part_start,
                                     .b = (u32)array_count(state->cst.nodes),
                                 },
                                 out_node);
        }

        if (token.kind == TK_String) {
            u32 string_index = cst_current_string_index(state);
            if (string_index == CST_NO_VALUE) {
                array_free(parts);
                return false;
            }

            u32 string_token_index = state->token_index;
            cst_advance(state);
            array_push(parts,
                       ((InterpPart){
                           .is_expr     = false,
                           .token_index = string_token_index,
                           .payload     = string_index,
                       }));
            continue;
        }

        if (token.kind == TK_LBrace) {
            u32 expr = 0;
            cst_advance(state);
            if (!cst_parse_expr_bp(state, 0, &expr)) {
                array_free(parts);
                return false;
            }
            u32 format = 0;
            if (cst_current_token(state).kind == TK_InterpolationFormat) {
                Token format_token = cst_current_token(state);
                format = lex_interpolation_format(state->lexer, &format_token);
                if (!format) {
                    array_free(parts);
                    return false;
                }
                cst_advance(state);
            }
            if (!cst_consume(state, TK_RBrace)) {
                array_free(parts);
                return false;
            }

            array_push(parts,
                       ((InterpPart){
                           .is_expr     = true,
                           .token_index = token_index,
                           .payload     = expr,
                           .format      = format,
                       }));
            continue;
        }

        array_free(parts);
        return false;
    }
}

//------------------------------------------------------------------------------
// Parse one prefix expression.

internal bool cst_parse_prefix(CstParseState* state, u32* out_node)
{
    Token token = cst_current_token(state);

    switch (token.kind) {
    case TK_Integer:
        {
            u32 integer_index = cst_current_integer_index(state);
            if (integer_index == CST_NO_VALUE) {
                return false;
            }

            cst_advance(state);
            return cst_emit_node(state,
                                 (CstNode){
                                     .kind        = CK_IntegerLiteral,
                                     .token_index = state->token_index - 1,
                                     .a           = integer_index,
                                 },
                                 out_node);
        }

    case TK_Float:
        {
            u32 float_index = cst_current_float_index(state);
            if (float_index == CST_NO_VALUE) {
                return false;
            }

            cst_advance(state);
            return cst_emit_node(state,
                                 (CstNode){
                                     .kind        = CK_FloatLiteral,
                                     .token_index = state->token_index - 1,
                                     .a           = float_index,
                                 },
                                 out_node);
        }

    case TK_String:
    case TK_CString:
        {
            u32 string_index = cst_current_string_index(state);
            if (string_index == CST_NO_VALUE) {
                return false;
            }

            cst_advance(state);
            return cst_emit_node(state,
                                 (CstNode){
                                     .kind        = CK_StringLiteral,
                                     .token_index = state->token_index - 1,
                                     .a           = string_index,
                                 },
                                 out_node);
        }

    case TK_yes:
    case TK_no:
        cst_advance(state);
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_BoolLiteral,
                                 .token_index = state->token_index - 1,
                                 .a = (token.kind == TK_yes) ? 1u : 0u,
                             },
                             out_node);
    case TK_nil:
        cst_advance(state);
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_NilLiteral,
                                 .token_index = state->token_index - 1,
                             },
                             out_node);

    case TK_InterpolatedStringStart:
        return cst_parse_interpolated_string(state, out_node);

    case TK_Symbol:
        {
            u32 symbol_handle = cst_current_symbol_handle(state);
            if (symbol_handle == CST_NO_VALUE) {
                return false;
            }

            cst_advance(state);
            return cst_emit_node(state,
                                 (CstNode){
                                     .kind        = CK_SymbolRef,
                                     .token_index = state->token_index - 1,
                                     .a           = symbol_handle,
                                 },
                                 out_node);
        }

    case TK_At:
        {
            u32 token_index = state->token_index;
            cst_advance(state);
            if (cst_current_token(state).kind != TK_Symbol) {
                return false;
            }
            u32 symbol_handle = cst_current_symbol_handle(state);
            if (symbol_handle == CST_NO_VALUE) {
                return false;
            }
            cst_advance(state);
            return cst_emit_node(state,
                                 (CstNode){
                                     .kind        = CK_MacroRef,
                                     .token_index = token_index,
                                     .a           = symbol_handle,
                                 },
                                 out_node);
        }

    case TK_Minus:
    case TK_Bang:
    case TK_Tilde:
    case TK_Caret:
        {
            u32 token_index = state->token_index;
            u32 operand     = 0;
            cst_advance(state);
            if (!cst_parse_expr_bp(state, CST_BP_PREFIX, &operand)) {
                return false;
            }

            return cst_emit_node(
                state,
                (CstNode){
                    .kind        = token.kind == TK_Bang    ? CK_LogicalNot
                                   : token.kind == TK_Tilde ? CK_BitwiseNot
                                   : token.kind == TK_Caret ? CK_AddressOf
                                                            : CK_IntegerNegate,
                    .token_index = token_index,
                    .a           = operand,
                },
                out_node);
        }

    case TK_LParen:
        {
            u32 token_index = state->token_index;
            u32 inner       = 0;
            cst_advance(state);
            if (!cst_parse_expr_bp(state, 0, &inner)) {
                return false;
            }

            Array(u32) items = NULL;
            array_push(items, inner);

            bool is_tuple = false;
            while (cst_current_token(state).kind == TK_Comma) {
                is_tuple = true;
                cst_advance(state);
                if (cst_current_token(state).kind == TK_RParen) {
                    break;
                }
                if (!cst_parse_expr_bp(state, 0, &inner)) {
                    array_free(items);
                    return false;
                }
                array_push(items, inner);
            }

            if (!cst_consume(state, TK_RParen)) {
                array_free(items);
                return false;
            }
            if (is_tuple) {
                u32 first_item = (u32)array_count(state->cst.tuple_items);
                for (u32 i = 0; i < array_count(items); ++i) {
                    array_push(state->cst.tuple_items, items[i]);
                }
                u32 item_count = (u32)array_count(items);
                array_free(items);
                return cst_emit_node(state,
                                     (CstNode){
                                         .kind        = CK_Tuple,
                                         .token_index = token_index,
                                         .a           = first_item,
                                         .b           = item_count,
                                     },
                                     out_node);
            }
            array_free(items);

            return cst_emit_node(state,
                                 (CstNode){
                                     .kind        = CK_Group,
                                     .token_index = token_index,
                                     .a           = inner,
                                 },
                                 out_node);
        }

    case TK_LBracket:
        {
            u32 token_index = state->token_index;
            cst_advance(state);
            Array(u32) items = NULL;
            if (cst_current_token(state).kind != TK_RBracket) {
                for (;;) {
                    u32 item = 0;
                    if (!cst_parse_expr_bp(state, 0, &item)) {
                        array_free(items);
                        return false;
                    }
                    if (array_count(items) == 0 &&
                        (cst_current_token(state).kind == TK_Range ||
                         cst_current_token(state).kind == TK_RangeInclusive)) {
                        TokenKind range_kind  = cst_current_token(state).kind;
                        u32       range_token = state->token_index;
                        cst_advance(state);
                        u32 end = 0;
                        if (!cst_parse_expr_bp(state, 0, &end)) {
                            array_free(items);
                            return false;
                        }
                        if (!cst_emit_node(state,
                                           (CstNode){
                                               .kind = range_kind == TK_Range
                                                           ? CK_RangeExclusive
                                                           : CK_RangeInclusive,
                                               .token_index = range_token,
                                               .a           = item,
                                               .b           = end,
                                           },
                                           &item)) {
                            array_free(items);
                            return false;
                        }
                    }
                    array_push(items, item);
                    if (cst_current_token(state).kind == TK_Comma) {
                        cst_advance(state);
                        if (cst_current_token(state).kind == TK_RBracket) {
                            break;
                        }
                        continue;
                    }
                    break;
                }
            }
            if (!cst_consume(state, TK_RBracket)) {
                array_free(items);
                return false;
            }
            u32 first_item = (u32)array_count(state->cst.tuple_items);
            for (u32 i = 0; i < array_count(items); ++i) {
                array_push(state->cst.tuple_items, items[i]);
            }
            u32 item_count = (u32)array_count(items);
            array_free(items);
            return cst_emit_node(state,
                                 (CstNode){
                                     .kind        = CK_Array,
                                     .token_index = token_index,
                                     .a           = first_item,
                                     .b           = item_count,
                                 },
                                 out_node);
        }
    case TK_LBrace:
        {
            u32 token_index = state->token_index;
            cst_advance(state);
            Array(CstPlexLiteralField) fields = NULL;
            u32 flags                         = CPLF_None;
            while (cst_current_token(state).kind != TK_RBrace) {
                if (cst_current_token(state).kind == TK_Ellipsis) {
                    flags |= CPLF_DefaultMissing;
                    cst_advance(state);
                    if (cst_current_token(state).kind == TK_Comma) {
                        cst_advance(state);
                    }
                    break;
                }
                if (cst_current_token(state).kind != TK_Symbol) {
                    return false;
                }
                u32 field_token  = state->token_index;
                u32 field_symbol = cst_current_symbol_handle(state);
                u32 value        = 0;
                if (!cst_parse_plex_literal_field_value(
                        state, field_token, field_symbol, &value)) {
                    return false;
                }
                array_push(fields,
                           (CstPlexLiteralField){
                               .token_index      = field_token,
                               .symbol_handle    = field_symbol,
                               .value_node_index = value,
                           });
                if (cst_current_token(state).kind == TK_Comma) {
                    cst_advance(state);
                    if (cst_current_token(state).kind == TK_RBrace) {
                        break;
                    }
                    continue;
                }
                if (cst_current_token(state).kind == TK_Ellipsis) {
                    continue;
                }
                if (cst_current_token(state).kind == TK_Symbol) {
                    continue;
                }
                break;
            }
            if (!cst_consume(state, TK_RBrace)) {
                array_free(fields);
                return false;
            }
            u32 first_field = (u32)array_count(state->cst.plex_literal_fields);
            for (u32 i = 0; i < array_count(fields); ++i) {
                array_push(state->cst.plex_literal_fields, fields[i]);
            }
            u32 field_count = (u32)array_count(fields);
            array_free(fields);

            u32 literal_index = (u32)array_count(state->cst.plex_literals);
            array_push(state->cst.plex_literals,
                       (CstPlexLiteralInfo){
                           .target_node_index = U32_MAX,
                           .first_field       = first_field,
                           .field_count       = field_count,
                           .flags             = flags,
                       });
            return cst_emit_node(state,
                                 (CstNode){
                                     .kind        = CK_Plex,
                                     .token_index = token_index,
                                     .a           = literal_index,
                                 },
                                 out_node);
        }

    case TK_fn:
        return cst_parse_fn_expr(state, out_node);
    case TK_on:
        return cst_parse_on_expr(state, out_node);
    case TK_for:
        return cst_parse_for(state, out_node);
    case TK_Dollar:
        {
            u32 token_index = state->token_index;
            u32 block       = 0;
            u32 label       = U32_MAX;
            cst_advance(state);
            if (cst_current_token(state).kind == TK_Symbol) {
                label = cst_current_symbol_handle(state);
                cst_advance(state);
            }
            if (cst_current_token(state).kind != TK_LBrace ||
                !cst_parse_nested_block(state, &block)) {
                return false;
            }

            return cst_emit_node(state,
                                 (CstNode){
                                     .kind        = CK_ExprBlock,
                                     .token_index = token_index,
                                     .a           = block,
                                     .b           = label,
                                 },
                                 out_node);
        }

    default:
        return false;
    }
}

internal bool cst_parse_on_extract_binder(CstParseState* state,
                                          u32*           out_symbol,
                                          u32*           out_token)
{
    *out_symbol = U32_MAX;
    *out_token  = U32_MAX;
    if (cst_current_token(state).kind != TK_LBracket) {
        return true;
    }

    cst_advance(state);
    if (cst_current_token(state).kind != TK_Symbol) {
        return false;
    }
    *out_symbol = cst_current_symbol_handle(state);
    *out_token  = state->token_index;
    cst_advance(state);
    return cst_consume(state, TK_RBracket);
}

internal bool cst_parse_on_expr(CstParseState* state, u32* out_node)
{
    u32 token_index = state->token_index;
    cst_advance(state);

    if (cst_current_token(state).kind == TK_LBrace) {
        Array(CstOnBranch) branches = NULL;
        cst_advance(state);
        while (cst_current_token(state).kind != TK_RBrace) {
            if (cst_current_token(state).kind == TK_EOF) {
                array_free(branches);
                return false;
            }

            CstOnBranch branch          = {0};
            branch.pattern_index        = U32_MAX;
            branch.pattern_count        = 0;
            branch.binder_symbol_handle = U32_MAX;
            branch.binder_token_index   = U32_MAX;
            branch.guard_node_index     = U32_MAX;
            if (cst_current_token(state).kind == TK_else) {
                branch.flags = COBF_Else;
                cst_advance(state);
            } else if (!cst_parse_expr_bp(state, 0, &branch.guard_node_index)) {
                array_free(branches);
                return false;
            }

            if (!cst_consume(state, TK_FatArrow)) {
                array_free(branches);
                return false;
            }

            if (!cst_parse_on_branch_expr(state, &branch.expr_node_index)) {
                array_free(branches);
                return false;
            }
            array_push(branches, branch);

            if (branch.flags & COBF_Else) {
                break;
            }
        }

        if (!cst_consume(state, TK_RBrace)) {
            array_free(branches);
            return false;
        }

        u32 first_branch = (u32)array_count(state->cst.on_branches);
        u32 branch_count = (u32)array_count(branches);
        for (u32 i = 0; i < branch_count; ++i) {
            array_push(state->cst.on_branches, branches[i]);
        }
        array_free(branches);

        u32 on_index = (u32)array_count(state->cst.ons);
        array_push(state->cst.ons,
                   (CstOnInfo){
                       .kind         = COK_Condition,
                       .first_branch = first_branch,
                       .branch_count = branch_count,
                   });
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_On,
                                 .token_index = token_index,
                                 .a           = U32_MAX,
                                 .b           = on_index,
                             },
                             out_node);
    }

    u32  scrutinee                         = 0;
    bool previous_stop_before_block_lbrace = state->stop_before_block_lbrace;
    bool previous_stop_before_on_branch_head =
        state->stop_before_on_branch_head;
    state->stop_before_block_lbrace   = true;
    state->stop_before_on_branch_head = false;
    bool parsed_scrutinee =
        cst_parse_expr_bp(state, CST_BP_HANDLER, &scrutinee);
    state->stop_before_block_lbrace   = previous_stop_before_block_lbrace;
    state->stop_before_on_branch_head = previous_stop_before_on_branch_head;
    if (!parsed_scrutinee) {
        return false;
    }

    if (cst_current_token(state).kind == TK_LBrace) {
        Array(CstOnBranch) branches = NULL;
        cst_advance(state);
        while (cst_current_token(state).kind != TK_RBrace) {
            if (cst_current_token(state).kind == TK_EOF) {
                array_free(branches);
                return false;
            }

            CstOnBranch branch          = {0};
            branch.binder_symbol_handle = U32_MAX;
            branch.binder_token_index   = U32_MAX;
            branch.guard_node_index     = U32_MAX;
            if (cst_current_token(state).kind == TK_else) {
                branch.flags = COBF_Else;
                cst_advance(state);
                if (cst_current_token(state).kind == TK_as) {
                    cst_advance(state);
                    if (cst_current_token(state).kind != TK_Symbol) {
                        array_free(branches);
                        return false;
                    }
                    branch.binder_symbol_handle =
                        cst_current_symbol_handle(state);
                    branch.binder_token_index = state->token_index;
                    cst_advance(state);
                }
                if (!cst_consume(state, TK_FatArrow)) {
                    array_free(branches);
                    return false;
                }
            } else {
                Array(u32) branch_patterns = NULL;
                for (;;) {
                    u32 pattern_root = 0;
                    if (cst_pattern_starts_braced_enum_variant(state)) {
                        if (!cst_parse_enum_variant_pattern(state,
                                                            &pattern_root)) {
                            array_free(branch_patterns);
                            array_free(branches);
                            return false;
                        }
                    } else if (!cst_parse_pattern(state, &pattern_root)) {
                        array_free(branch_patterns);
                        array_free(branches);
                        return false;
                    }
                    // Result-error binders and braced enum payload patterns
                    // leave their postfix outside the parsed payload. Retain it
                    // here so valid branches do not fall back to token
                    // recovery.
                    if (cst_current_token(state).kind == TK_Bang) {
                        state->cst.patterns[pattern_root].error_postfix = true;
                        cst_advance(state);
                    }
                    array_push(branch_patterns, pattern_root);
                    if (cst_current_token(state).kind != TK_Comma) {
                        break;
                    }
                    while (cst_current_token(state).kind == TK_Comma) {
                        cst_advance(state);
                    }
                    if (cst_current_token(state).kind == TK_FatArrow) {
                        array_free(branch_patterns);
                        array_free(branches);
                        return false;
                    }
                }
                branch.pattern_index =
                    (u32)array_count(state->cst.pattern_items);
                branch.pattern_count = (u32)array_count(branch_patterns);
                for (u32 pattern = 0; pattern < branch.pattern_count;
                     ++pattern) {
                    array_push(state->cst.pattern_items,
                               branch_patterns[pattern]);
                }
                array_free(branch_patterns);
                if (cst_current_token(state).kind == TK_as) {
                    cst_advance(state);
                    if (cst_current_token(state).kind != TK_Symbol) {
                        array_free(branches);
                        return false;
                    }
                    branch.binder_symbol_handle =
                        cst_current_symbol_handle(state);
                    branch.binder_token_index = state->token_index;
                    cst_advance(state);
                }
                if (cst_current_token(state).kind == TK_on) {
                    cst_advance(state);
                    if (!cst_parse_expr_bp(
                            state, 0, &branch.guard_node_index)) {
                        array_free(branches);
                        return false;
                    }
                }
                if (!cst_consume(state, TK_FatArrow)) {
                    array_free(branches);
                    return false;
                }
            }

            if (!cst_parse_on_branch_expr(state, &branch.expr_node_index)) {
                array_free(branches);
                return false;
            }
            array_push(branches, branch);

            if (branch.flags & COBF_Else) {
                break;
            }
        }

        if (!cst_consume(state, TK_RBrace)) {
            array_free(branches);
            return false;
        }

        u32 first_branch = (u32)array_count(state->cst.on_branches);
        u32 branch_count = (u32)array_count(branches);
        for (u32 i = 0; i < branch_count; ++i) {
            array_push(state->cst.on_branches, branches[i]);
        }
        array_free(branches);

        u32 on_index = (u32)array_count(state->cst.ons);
        array_push(state->cst.ons,
                   (CstOnInfo){
                       .kind         = COK_Value,
                       .first_branch = first_branch,
                       .branch_count = branch_count,
                   });
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_On,
                                 .token_index = token_index,
                                 .a           = scrutinee,
                                 .b           = on_index,
                             },
                             out_node);
    }

    if (!cst_consume(state, TK_FatArrow)) {
        return false;
    }

    u32 success_binder       = U32_MAX;
    u32 success_binder_token = U32_MAX;
    if (!cst_parse_on_extract_binder(
            state, &success_binder, &success_binder_token)) {
        return false;
    }

    u32 true_expr = 0;
    if (!cst_parse_on_branch_expr(state, &true_expr)) {
        return false;
    }
    if (cst_current_token(state).kind != TK_else) {
        u32 true_node    = 0;
        u32 true_pattern = 0;
        if (!cst_emit_node(state,
                           (CstNode){
                               .kind        = CK_BoolLiteral,
                               .token_index = token_index,
                               .a           = 1,
                           },
                           &true_node)) {
            return false;
        }
        true_pattern = (u32)array_count(state->cst.patterns);
        array_push(state->cst.patterns,
                   (CstPattern){
                       .kind        = CPK_Value,
                       .token_index = token_index,
                       .a           = true_node,
                   });
        u32 first_pattern = (u32)array_count(state->cst.pattern_items);
        array_push(state->cst.pattern_items, true_pattern);
        u32 first_branch = (u32)array_count(state->cst.on_branches);
        array_push(state->cst.on_branches,
                   (CstOnBranch){
                       .pattern_index        = first_pattern,
                       .expr_node_index      = true_expr,
                       .pattern_count        = 1,
                       .guard_node_index     = U32_MAX,
                       .binder_symbol_handle = success_binder,
                       .binder_token_index   = success_binder_token,
                   });

        u32 on_index = (u32)array_count(state->cst.ons);
        array_push(state->cst.ons,
                   (CstOnInfo){
                       .kind         = COK_Bool,
                       .first_branch = first_branch,
                       .branch_count = 1,
                   });
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_On,
                                 .token_index = token_index,
                                 .a           = scrutinee,
                                 .b           = on_index,
                             },
                             out_node);
    }
    if (!cst_consume(state, TK_else)) {
        return false;
    }

    u32 error_binder       = U32_MAX;
    u32 error_binder_token = U32_MAX;
    if (!cst_parse_on_extract_binder(
            state, &error_binder, &error_binder_token)) {
        return false;
    }

    u32 false_expr = 0;
    if (!cst_parse_on_branch_expr(state, &false_expr)) {
        return false;
    }

    u32 true_node    = 0;
    u32 true_pattern = 0;
    if (!cst_emit_node(state,
                       (CstNode){
                           .kind        = CK_BoolLiteral,
                           .token_index = token_index,
                           .a           = 1,
                       },
                       &true_node)) {
        return false;
    }
    true_pattern = (u32)array_count(state->cst.patterns);
    array_push(state->cst.patterns,
               (CstPattern){
                   .kind        = CPK_Value,
                   .token_index = token_index,
                   .a           = true_node,
               });
    u32 first_pattern = (u32)array_count(state->cst.pattern_items);
    array_push(state->cst.pattern_items, true_pattern);
    u32 first_branch = (u32)array_count(state->cst.on_branches);
    array_push(state->cst.on_branches,
               (CstOnBranch){
                   .pattern_index        = first_pattern,
                   .expr_node_index      = true_expr,
                   .pattern_count        = 1,
                   .guard_node_index     = U32_MAX,
                   .binder_symbol_handle = success_binder,
                   .binder_token_index   = success_binder_token,
               });
    array_push(state->cst.on_branches,
               (CstOnBranch){
                   .expr_node_index      = false_expr,
                   .flags                = COBF_Else,
                   .guard_node_index     = U32_MAX,
                   .binder_symbol_handle = error_binder,
                   .binder_token_index   = error_binder_token,
               });

    u32 on_index = (u32)array_count(state->cst.ons);
    array_push(state->cst.ons,
               (CstOnInfo){
                   .kind         = COK_Bool,
                   .first_branch = first_branch,
                   .branch_count = 2,
               });
    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_On,
                             .token_index = token_index,
                             .a           = scrutinee,
                             .b           = on_index,
                         },
                         out_node);
}

internal bool cst_parse_break_on_expr(CstParseState* state,
                                      u32            break_token_index,
                                      u32            label,
                                      u32*           out_node)
{
    ASSERT(cst_current_token(state).kind == TK_on, "Expected on token");
    cst_advance(state);

    u32 condition = 0;
    {
        bool previous_allow_statement_boundary =
            state->allow_statement_boundary;
        bool previous_stop_before_on_branch_head =
            state->stop_before_on_branch_head;
        state->allow_statement_boundary   = true;
        state->stop_before_on_branch_head = false;
        bool parsed = cst_parse_expr_bp(state, 0, &condition);
        state->allow_statement_boundary   = previous_allow_statement_boundary;
        state->stop_before_on_branch_head = previous_stop_before_on_branch_head;
        if (!parsed) {
            return false;
        }
    }

    if (!cst_consume(state, TK_FatArrow)) {
        return false;
    }

    u32 payload = 0;
    {
        bool previous_stop_before_on_branch_head =
            state->stop_before_on_branch_head;
        bool previous_allow_statement_boundary =
            state->allow_statement_boundary;
        state->allow_statement_boundary   = true;
        state->stop_before_on_branch_head = true;
        bool parsed                     = cst_parse_expr_bp(state, 0, &payload);
        state->allow_statement_boundary = previous_allow_statement_boundary;
        state->stop_before_on_branch_head = previous_stop_before_on_branch_head;
        if (!parsed) {
            return false;
        }
    }

    if (cst_current_token(state).kind == TK_else) {
        cst_advance(state);
        u32 false_payload = 0;
        if (!cst_parse_on_branch_expr(state, &false_payload)) {
            return false;
        }

        u32 true_node = 0;
        if (!cst_emit_node(state,
                           (CstNode){
                               .kind        = CK_BoolLiteral,
                               .token_index = break_token_index,
                               .a           = 1,
                           },
                           &true_node)) {
            return false;
        }
        u32 true_pattern = (u32)array_count(state->cst.patterns);
        array_push(state->cst.patterns,
                   (CstPattern){
                       .kind        = CPK_Value,
                       .token_index = break_token_index,
                       .a           = true_node,
                   });
        u32 first_pattern = (u32)array_count(state->cst.pattern_items);
        array_push(state->cst.pattern_items, true_pattern);
        u32 first_branch = (u32)array_count(state->cst.on_branches);
        array_push(state->cst.on_branches,
                   (CstOnBranch){
                       .pattern_index        = first_pattern,
                       .pattern_count        = 1,
                       .expr_node_index      = payload,
                       .guard_node_index     = U32_MAX,
                       .binder_symbol_handle = U32_MAX,
                       .binder_token_index   = U32_MAX,
                   });
        array_push(state->cst.on_branches,
                   (CstOnBranch){
                       .pattern_index        = U32_MAX,
                       .pattern_count        = 0,
                       .expr_node_index      = false_payload,
                       .guard_node_index     = U32_MAX,
                       .flags                = COBF_Else,
                       .binder_symbol_handle = U32_MAX,
                       .binder_token_index   = U32_MAX,
                   });
        u32 on_index = (u32)array_count(state->cst.ons);
        array_push(state->cst.ons,
                   (CstOnInfo){
                       .kind         = COK_Bool,
                       .first_branch = first_branch,
                       .branch_count = 2,
                   });
        u32 on_expr = 0;
        if (!cst_emit_node(state,
                           (CstNode){
                               .kind        = CK_On,
                               .token_index = break_token_index,
                               .a           = condition,
                               .b           = on_index,
                           },
                           &on_expr)) {
            return false;
        }
        return cst_emit_node(state,
                             (CstNode){
                                 .kind = out_node ? CK_BreakExpr : CK_Break,
                                 .token_index = break_token_index,
                                 .a           = on_expr,
                                 .b           = label,
                             },
                             out_node);
    }

    u32 break_expr = 0;
    if (!cst_emit_node(state,
                       (CstNode){
                           .kind        = CK_BreakExpr,
                           .token_index = break_token_index,
                           .a           = payload,
                           .b           = label,
                       },
                       &break_expr)) {
        return false;
    }

    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_BreakOn,
                             .token_index = break_token_index,
                             .a           = condition,
                             .b           = break_expr,
                         },
                         out_node);
}

internal bool cst_parse_on_branch_expr(CstParseState* state, u32* out_node)
{
    if (cst_current_token(state).kind == TK_LBrace) {
        u32 token_index = state->token_index;
        u32 block       = 0;
        if (!cst_parse_nested_block(state, &block)) {
            return false;
        }
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_ExprBlock,
                                 .token_index = token_index,
                                 .a           = block,
                                 .b           = U32_MAX,
                             },
                             out_node);
    }

    if (cst_current_token(state).kind == TK_return) {
        u32 token_index = state->token_index;
        u32 expr        = U32_MAX;
        cst_advance(state);
        if (cst_token_starts_expression(cst_current_token(state).kind) &&
            !cst_token_has_newline_before(state, state->token_index)) {
            bool previous_stop_before_on_branch_head =
                state->stop_before_on_branch_head;
            bool previous_allow_statement_boundary =
                state->allow_statement_boundary;
            state->allow_statement_boundary   = true;
            state->stop_before_on_branch_head = true;
            bool parsed = cst_parse_expr_bp(state, 0, &expr);
            state->allow_statement_boundary = previous_allow_statement_boundary;
            state->stop_before_on_branch_head =
                previous_stop_before_on_branch_head;
            if (!parsed) {
                return false;
            }
        }
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_ReturnExpr,
                                 .token_index = token_index,
                                 .a           = expr,
                             },
                             out_node);
    }

    if (cst_current_token(state).kind == TK_break ||
        cst_current_token(state).kind == TK_again) {
        u32     token_index = state->token_index;
        CstKind kind        = cst_current_token(state).kind == TK_break
                                  ? CK_BreakExpr
                                  : CK_ContinueExpr;
        cst_advance(state);
        u32 label = U32_MAX;
        if (cst_current_token(state).kind == TK_Dollar) {
            cst_advance(state);
            if (cst_current_token(state).kind != TK_Symbol) {
                return false;
            }
            label = cst_current_symbol_handle(state);
            cst_advance(state);
        }
        if (kind == CK_BreakExpr && cst_current_token(state).kind == TK_on &&
            !cst_token_has_newline_before(state, state->token_index)) {
            return cst_parse_break_on_expr(state, token_index, label, out_node);
        }
        u32 expr = U32_MAX;
        if (kind == CK_BreakExpr &&
            cst_token_starts_expression(cst_current_token(state).kind) &&
            !cst_token_has_newline_before(state, state->token_index)) {
            bool previous_stop_before_on_branch_head =
                state->stop_before_on_branch_head;
            bool previous_allow_statement_boundary =
                state->allow_statement_boundary;
            state->allow_statement_boundary   = true;
            state->stop_before_on_branch_head = true;
            bool parsed = cst_parse_expr_bp(state, 0, &expr);
            state->allow_statement_boundary = previous_allow_statement_boundary;
            state->stop_before_on_branch_head =
                previous_stop_before_on_branch_head;
            if (!parsed) {
                return false;
            }
        }
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = kind,
                                 .token_index = token_index,
                                 .a           = expr,
                                 .b           = label,
                             },
                             out_node);
    }

    bool previous_stop_before_on_branch_head =
        state->stop_before_on_branch_head;
    bool previous_allow_statement_boundary = state->allow_statement_boundary;
    state->allow_statement_boundary        = true;
    state->stop_before_on_branch_head      = true;
    bool parsed                       = cst_parse_expr_bp(state, 0, out_node);
    state->allow_statement_boundary   = previous_allow_statement_boundary;
    state->stop_before_on_branch_head = previous_stop_before_on_branch_head;
    return parsed;
}

internal bool cst_symbol_is_underscore(const Lexer* lexer, u32 symbol_handle)
{
    return string_eq_cstr(lex_symbol(lexer, symbol_handle), "_");
}

internal bool cst_symbol_starts_with_uppercase(const Lexer* lexer,
                                               u32          symbol_handle)
{
    string name = lex_symbol(lexer, symbol_handle);
    return name.count > 0 && name.data[0] >= 'A' && name.data[0] <= 'Z';
}

internal bool
cst_symbol_starts_bare_enum_variant_pattern(const CstParseState* state)
{
    if (cst_current_token(state).kind != TK_Symbol ||
        !cst_symbol_starts_with_uppercase(state->lexer,
                                          cst_current_symbol_handle(state))) {
        return false;
    }

    return cst_peek_kind_at(state, 1) == TK_Comma;
}

internal bool
cst_emit_pattern(CstParseState* state, CstPattern pattern, u32* out_pattern)
{
    *out_pattern = (u32)array_count(state->cst.patterns);
    array_push(state->cst.patterns, pattern);
    return true;
}

internal bool cst_parse_pattern(CstParseState* state, u32* out_pattern);
internal bool cst_parse_destructure_pattern(CstParseState* state,
                                            u32*           out_pattern);

internal bool cst_parse_destructure_tuple_pattern(CstParseState* state,
                                                  u32*           out_pattern)
{
    u32 token_index = state->token_index;
    cst_advance(state);
    Array(u32) items = NULL;
    u32 item_count   = 0;
    if (cst_current_token(state).kind != TK_RParen) {
        for (;;) {
            u32 item = U32_MAX;
            if (!cst_parse_destructure_pattern(state, &item)) {
                array_free(items);
                return false;
            }
            array_push(items, item);
            ++item_count;
            if (cst_current_token(state).kind != TK_Comma) {
                break;
            }
            cst_advance(state);
            if (cst_current_token(state).kind == TK_RParen) {
                break;
            }
        }
    }
    if (!cst_consume(state, TK_RParen)) {
        array_free(items);
        return false;
    }
    u32 first_item = (u32)array_count(state->cst.pattern_items);
    for (u32 i = 0; i < array_count(items); ++i) {
        array_push(state->cst.pattern_items, items[i]);
    }
    array_free(items);
    return cst_emit_pattern(state,
                            (CstPattern){
                                .kind        = CPK_Tuple,
                                .token_index = token_index,
                                .a           = first_item,
                                .b           = item_count,
                            },
                            out_pattern);
}

internal bool cst_parse_destructure_plex_pattern(CstParseState* state,
                                                 u32*           out_pattern)
{
    u32 token_index = state->token_index;
    cst_advance(state);
    Array(CstPlexPatternField) fields = NULL;
    u32 field_count                   = 0;
    while (cst_current_token(state).kind != TK_RBrace) {
        if (cst_current_token(state).kind != TK_Symbol) {
            array_free(fields);
            return false;
        }
        u32 field_token   = state->token_index;
        u32 field_symbol  = cst_current_symbol_handle(state);
        u32 field_pattern = U32_MAX;
        if (cst_symbol_is_underscore(state->lexer, field_symbol)) {
            if (!cst_emit_pattern(state,
                                  (CstPattern){
                                      .kind        = CPK_Ignore,
                                      .token_index = field_token,
                                  },
                                  &field_pattern)) {
                array_free(fields);
                return false;
            }
            cst_advance(state);
        } else if (cst_peek_kind_at(state, 1) == TK_Colon) {
            cst_advance(state);
            if (!cst_consume(state, TK_Colon) ||
                !cst_parse_destructure_pattern(state, &field_pattern)) {
                array_free(fields);
                return false;
            }
        } else {
            if (!cst_emit_pattern(state,
                                  (CstPattern){
                                      .kind        = CPK_Bind,
                                      .token_index = field_token,
                                      .a           = field_symbol,
                                      .b           = U32_MAX,
                                  },
                                  &field_pattern)) {
                array_free(fields);
                return false;
            }
            cst_advance(state);
        }
        array_push(fields,
                   (CstPlexPatternField){
                       .token_index   = field_token,
                       .symbol_handle = field_symbol,
                       .pattern_index = field_pattern,
                   });
        ++field_count;
        if (cst_current_token(state).kind != TK_Comma) {
            break;
        }
        cst_advance(state);
        if (cst_current_token(state).kind == TK_RBrace) {
            break;
        }
    }
    if (!cst_consume(state, TK_RBrace)) {
        array_free(fields);
        return false;
    }
    u32 first_field = (u32)array_count(state->cst.pattern_fields);
    for (u32 i = 0; i < array_count(fields); ++i) {
        array_push(state->cst.pattern_fields, fields[i]);
    }
    array_free(fields);
    return cst_emit_pattern(state,
                            (CstPattern){
                                .kind        = CPK_Plex,
                                .token_index = token_index,
                                .a           = first_field,
                                .b           = field_count,
                            },
                            out_pattern);
}

internal bool cst_parse_destructure_pattern(CstParseState* state,
                                            u32*           out_pattern)
{
    if (cst_current_token(state).kind == TK_Symbol) {
        u32 token_index = state->token_index;
        u32 symbol      = cst_current_symbol_handle(state);
        cst_advance(state);
        return cst_emit_pattern(
            state,
            (CstPattern){
                .kind        = cst_symbol_is_underscore(state->lexer, symbol)
                                   ? CPK_Ignore
                                   : CPK_Bind,
                .token_index = token_index,
                .a           = symbol,
                .b           = U32_MAX,
            },
            out_pattern);
    }
    if (cst_current_token(state).kind == TK_LParen) {
        return cst_parse_destructure_tuple_pattern(state, out_pattern);
    }
    if (cst_current_token(state).kind == TK_LBrace) {
        return cst_parse_destructure_plex_pattern(state, out_pattern);
    }
    return cst_parse_pattern(state, out_pattern);
}

internal bool cst_parse_tuple_pattern(CstParseState* state, u32* out_pattern)
{
    u32 token_index = state->token_index;
    cst_advance(state);
    u32 first_item = (u32)array_count(state->cst.pattern_items);
    u32 item_count = 0;
    if (cst_current_token(state).kind != TK_RParen) {
        for (;;) {
            u32 item = U32_MAX;
            if (!cst_parse_pattern(state, &item)) {
                return false;
            }
            array_push(state->cst.pattern_items, item);
            ++item_count;
            if (cst_current_token(state).kind != TK_Comma) {
                break;
            }
            cst_advance(state);
            if (cst_current_token(state).kind == TK_RParen) {
                break;
            }
        }
    }
    if (!cst_consume(state, TK_RParen)) {
        return false;
    }
    return cst_emit_pattern(state,
                            (CstPattern){
                                .kind        = CPK_Tuple,
                                .token_index = token_index,
                                .a           = first_item,
                                .b           = item_count,
                            },
                            out_pattern);
}

internal bool cst_pattern_starts_enum_variant(const CstParseState* state)
{
    if (cst_current_token(state).kind != TK_Symbol) {
        return false;
    }

    u32 index = state->token_index + 1;
    if (index >= array_count(state->lexer->tokens)) {
        return false;
    }

    if (state->lexer->tokens[index].kind == TK_LParen) {
        return true;
    }

    bool saw_dot = false;
    while (index < array_count(state->lexer->tokens) &&
           state->lexer->tokens[index].kind == TK_Dot) {
        saw_dot = true;
        index++;
        if (index >= array_count(state->lexer->tokens) ||
            state->lexer->tokens[index].kind != TK_Symbol) {
            return false;
        }
        index++;
    }

    return saw_dot && index < array_count(state->lexer->tokens) &&
           state->lexer->tokens[index].kind == TK_LParen;
}

internal bool cst_pattern_starts_braced_enum_variant(const CstParseState* state)
{
    if (cst_current_token(state).kind != TK_Symbol) {
        return false;
    }

    u32 index = state->token_index + 1;
    while (index < array_count(state->lexer->tokens) &&
           state->lexer->tokens[index].kind == TK_Dot) {
        index++;
        if (index >= array_count(state->lexer->tokens) ||
            state->lexer->tokens[index].kind != TK_Symbol) {
            return false;
        }
        index++;
    }

    return index < array_count(state->lexer->tokens) &&
           state->lexer->tokens[index].kind == TK_LBrace;
}

internal bool cst_parse_plex_pattern_fields(CstParseState* state,
                                            u32            type_node,
                                            u32*           out_pattern,
                                            Array(CstPlexPatternField) * fields)
{
    u32 token_index = state->token_index;
    cst_advance(state);
    u32  field_count = 0;
    bool has_rest    = false;
    while (cst_current_token(state).kind != TK_RBrace) {
        if (cst_current_token(state).kind == TK_Ellipsis) {
            has_rest = true;
            cst_advance(state);
            if (cst_current_token(state).kind == TK_Comma) {
                cst_advance(state);
            }
            if (cst_current_token(state).kind != TK_RBrace) {
                return false;
            }
            break;
        }
        if (cst_current_token(state).kind != TK_Symbol) {
            return false;
        }
        u32 field_token   = state->token_index;
        u32 field_symbol  = cst_current_symbol_handle(state);
        u32 field_pattern = U32_MAX;
        if (cst_symbol_is_underscore(state->lexer, field_symbol)) {
            if (!cst_emit_pattern(state,
                                  (CstPattern){
                                      .kind        = CPK_Ignore,
                                      .token_index = field_token,
                                  },
                                  &field_pattern)) {
                return false;
            }
            cst_advance(state);
        } else if (cst_peek_kind_at(state, 1) == TK_Colon) {
            cst_advance(state);
            if (!cst_consume(state, TK_Colon) ||
                !cst_parse_pattern(state, &field_pattern)) {
                return false;
            }
        } else {
            if (!cst_parse_pattern(state, &field_pattern)) {
                return false;
            }
        }
        array_push(*fields,
                   (CstPlexPatternField){
                       .token_index   = field_token,
                       .symbol_handle = field_symbol,
                       .pattern_index = field_pattern,
                   });
        ++field_count;
        if (cst_current_token(state).kind == TK_Comma) {
            cst_advance(state);
        }
    }
    if (!cst_consume(state, TK_RBrace)) {
        return false;
    }
    // Nested patterns append their own fields first. Publish this pattern's
    // fields together so its range remains contiguous.
    u32 first_field = (u32)array_count(state->cst.pattern_fields);
    for (u32 i = 0; i < field_count; ++i) {
        array_push(state->cst.pattern_fields, (*fields)[i]);
    }
    return cst_emit_pattern(state,
                            (CstPattern){
                                .kind        = CPK_Plex,
                                .token_index = token_index,
                                .a           = first_field,
                                .b           = field_count,
                                .has_rest    = has_rest,
                                .c = type_node == U32_MAX ? 0 : type_node + 1,
                            },
                            out_pattern);
}

internal bool
cst_parse_plex_pattern(CstParseState* state, u32 type_node, u32* out_pattern)
{
    Array(CstPlexPatternField) fields = {0};
    bool ok =
        cst_parse_plex_pattern_fields(state, type_node, out_pattern, &fields);
    array_free(fields);
    return ok;
}

internal bool cst_pattern_starts_typed_plex(const CstParseState* state)
{
    if (cst_current_token(state).kind != TK_Symbol) {
        return false;
    }

    u32 index = state->token_index + 1;
    while (index < array_count(state->lexer->tokens) &&
           state->lexer->tokens[index].kind == TK_Dot) {
        index++;
        if (index >= array_count(state->lexer->tokens) ||
            state->lexer->tokens[index].kind != TK_Symbol) {
            return false;
        }
        index++;
    }

    return index < array_count(state->lexer->tokens) &&
           state->lexer->tokens[index].kind == TK_LBrace;
}

internal bool cst_parse_enum_payload_pattern(CstParseState* state,
                                             u32*           out_pattern);

internal bool cst_parse_enum_variant_pattern(CstParseState* state,
                                             u32*           out_pattern)
{
    u32 token_index = state->token_index;
    u32 symbol      = cst_current_symbol_handle(state);
    u32 qualifier   = U32_MAX;
    cst_advance(state);

    if (cst_current_token(state).kind == TK_Dot) {
        u32 left = U32_MAX;
        if (!cst_emit_node(state,
                           (CstNode){
                               .kind        = CK_SymbolRef,
                               .token_index = token_index,
                               .a           = symbol,
                           },
                           &left)) {
            return false;
        }

        while (cst_current_token(state).kind == TK_Dot) {
            u32 dot_token = state->token_index;
            cst_advance(state);
            if (cst_current_token(state).kind != TK_Symbol) {
                return false;
            }
            symbol = cst_current_symbol_handle(state);
            if (cst_peek_kind_at(state, 1) == TK_Dot) {
                u32 field = U32_MAX;
                if (!cst_emit_node(state,
                                   (CstNode){
                                       .kind        = CK_Field,
                                       .token_index = dot_token + 1,
                                       .a           = left,
                                       .b           = symbol,
                                   },
                                   &field)) {
                    return false;
                }
                left = field;
                cst_advance(state);
                continue;
            }
            qualifier = left;
            cst_advance(state);
            break;
        }
    }

    bool braced_payload = cst_current_token(state).kind == TK_LBrace;
    u32  first_pattern  = (u32)array_count(state->cst.pattern_items);
    u32  pattern_count  = 0;
    if (braced_payload) {
        u32 payload_pattern = U32_MAX;
        if (!cst_parse_plex_pattern(state, U32_MAX, &payload_pattern)) {
            return false;
        }
        array_push(state->cst.pattern_items, payload_pattern);
        pattern_count = 1;
    } else {
        if (!cst_consume(state, TK_LParen)) {
            return false;
        }

        if (cst_current_token(state).kind != TK_RParen) {
            for (;;) {
                u32 item = U32_MAX;
                if (!cst_parse_enum_payload_pattern(state, &item)) {
                    return false;
                }
                array_push(state->cst.pattern_items, item);
                pattern_count++;
                if (cst_current_token(state).kind == TK_RParen) {
                    break;
                }
                if (cst_current_token(state).kind != TK_Comma) {
                    break;
                }
                cst_advance(state);
                if (cst_current_token(state).kind == TK_RParen) {
                    break;
                }
            }
        }
        if (!cst_consume(state, TK_RParen)) {
            return false;
        }
    }

    u32 enum_pattern_index = (u32)array_count(state->cst.enum_patterns);
    array_push(state->cst.enum_patterns,
               (CstEnumPattern){
                   .token_index          = token_index,
                   .qualifier_node_index = qualifier,
                   .symbol_handle        = symbol,
                   .first_pattern        = first_pattern,
                   .pattern_count        = pattern_count,
                   .braced_payload       = braced_payload,
               });
    return cst_emit_pattern(state,
                            (CstPattern){
                                .kind        = CPK_EnumVariant,
                                .token_index = token_index,
                                .a           = enum_pattern_index,
                            },
                            out_pattern);
}

internal bool cst_parse_enum_payload_pattern(CstParseState* state,
                                             u32*           out_pattern)
{
    if (cst_current_token(state).kind == TK_as) {
        return false;
    }
    return cst_parse_pattern(state, out_pattern);
}

internal CstPatternKind cst_comparison_pattern_kind(TokenKind kind)
{
    switch (kind) {
    case TK_EqualEqual:
        return CPK_Equal;
    case TK_BangEqual:
        return CPK_NotEqual;
    case TK_Less:
        return CPK_Less;
    case TK_LessEqual:
        return CPK_LessEqual;
    case TK_Greater:
        return CPK_Greater;
    case TK_GreaterEqual:
        return CPK_GreaterEqual;
    default:
        return CPK_Value;
    }
}

internal bool cst_parse_pattern(CstParseState* state, u32* out_pattern)
{
    if (cst_current_token(state).kind == TK_in) {
        u32 token_index = state->token_index;
        cst_advance(state);
        if (cst_current_token(state).kind != TK_LBracket) {
            return false;
        }
        u32 range_node = 0;
        if (!cst_parse_expr_bp(state, 0, &range_node)) {
            return false;
        }
        const CstNode* range = &state->cst.nodes[range_node];
        if (range->kind != CK_RangeExclusive &&
            range->kind != CK_RangeInclusive) {
            return false;
        }
        return cst_emit_pattern(state,
                                (CstPattern){
                                    .kind = range->kind == CK_RangeExclusive
                                                ? CPK_InRangeExclusive
                                                : CPK_InRangeInclusive,
                                    .token_index = token_index,
                                    .a           = range->a,
                                    .b           = range->b,
                                },
                                out_pattern);
    }

    if (cst_current_token(state).kind == TK_for) {
        u32 token_index = state->token_index;
        cst_advance(state);
        u32 value_node = 0;
        if (!cst_parse_expr_bp(state, 0, &value_node)) {
            return false;
        }
        return cst_emit_pattern(state,
                                (CstPattern){
                                    .kind        = CPK_ForValue,
                                    .token_index = token_index,
                                    .a           = value_node,
                                },
                                out_pattern);
    }

    if (cst_current_token(state).kind == TK_as) {
        cst_advance(state);
        if (cst_current_token(state).kind != TK_Symbol ||
            cst_symbol_is_underscore(state->lexer,
                                     cst_current_symbol_handle(state))) {
            return false;
        }
        u32 token_index = state->token_index;
        u32 symbol      = cst_current_symbol_handle(state);
        cst_advance(state);
        return cst_emit_pattern(state,
                                (CstPattern){
                                    .kind        = CPK_Bind,
                                    .token_index = token_index,
                                    .a           = symbol,
                                    .b           = U32_MAX,
                                },
                                out_pattern);
    }

    CstPatternKind comparison_kind =
        cst_comparison_pattern_kind(cst_current_token(state).kind);
    if (comparison_kind != CPK_Value) {
        u32 token_index = state->token_index;
        cst_advance(state);
        u32 value_node = 0;
        if (!cst_parse_expr_bp(state, 0, &value_node)) {
            return false;
        }
        return cst_emit_pattern(state,
                                (CstPattern){
                                    .kind        = comparison_kind,
                                    .token_index = token_index,
                                    .a           = value_node,
                                },
                                out_pattern);
    }

    if (cst_current_token(state).kind == TK_Symbol &&
        cst_symbol_is_underscore(state->lexer,
                                 cst_current_symbol_handle(state))) {
        u32 token_index = state->token_index;
        cst_advance(state);
        return cst_emit_pattern(state,
                                (CstPattern){
                                    .kind        = CPK_Ignore,
                                    .token_index = token_index,
                                },
                                out_pattern);
    }

    if (cst_current_token(state).kind == TK_LParen) {
        return cst_parse_tuple_pattern(state, out_pattern);
    }
    if (cst_current_token(state).kind == TK_LBrace) {
        return cst_parse_plex_pattern(state, U32_MAX, out_pattern);
    }
    if (cst_pattern_starts_typed_plex(state)) {
        u32 type_node = U32_MAX;
        if (!cst_parse_type(state, &type_node)) {
            return false;
        }
        if (cst_current_token(state).kind != TK_LBrace) {
            return false;
        }
        return cst_parse_plex_pattern(state, type_node, out_pattern);
    }
    if (cst_pattern_starts_enum_variant(state)) {
        return cst_parse_enum_variant_pattern(state, out_pattern);
    }

    if (cst_symbol_starts_bare_enum_variant_pattern(state)) {
        u32 token_index = state->token_index;
        u32 symbol      = cst_current_symbol_handle(state);
        cst_advance(state);

        u32 enum_pattern_index = (u32)array_count(state->cst.enum_patterns);
        array_push(
            state->cst.enum_patterns,
            (CstEnumPattern){
                .token_index          = token_index,
                .qualifier_node_index = U32_MAX,
                .symbol_handle        = symbol,
                .first_pattern  = (u32)array_count(state->cst.pattern_items),
                .pattern_count  = 0,
                .braced_payload = false,
            });
        return cst_emit_pattern(state,
                                (CstPattern){
                                    .kind        = CPK_EnumVariant,
                                    .token_index = token_index,
                                    .a           = enum_pattern_index,
                                },
                                out_pattern);
    }

    if (cst_current_token(state).kind == TK_Symbol &&
        !cst_symbol_starts_with_uppercase(state->lexer,
                                          cst_current_symbol_handle(state))) {
        u32 token_index = state->token_index;
        u32 symbol      = cst_current_symbol_handle(state);
        cst_advance(state);
        return cst_emit_pattern(state,
                                (CstPattern){
                                    .kind        = CPK_Bind,
                                    .token_index = token_index,
                                    .a           = symbol,
                                    .b           = U32_MAX,
                                },
                                out_pattern);
    }

    bool previous_stop_before_on_branch_head =
        state->stop_before_on_branch_head;
    state->stop_before_on_branch_head = true;
    u32 start_node                    = 0;
    if (!cst_parse_expr_bp(state, 0, &start_node)) {
        state->stop_before_on_branch_head = previous_stop_before_on_branch_head;
        return false;
    }
    state->stop_before_on_branch_head = previous_stop_before_on_branch_head;

    CstPatternKind range_kind         = CPK_Value;
    if (cst_current_token(state).kind == TK_Range) {
        range_kind = CPK_RangeExclusive;
    } else if (cst_current_token(state).kind == TK_RangeInclusive) {
        range_kind = CPK_RangeInclusive;
    } else {
        return cst_emit_pattern(
            state,
            (CstPattern){
                .kind        = CPK_Value,
                .token_index = state->cst.nodes[start_node].token_index,
                .a           = start_node,
            },
            out_pattern);
    }

    u32 token_index = state->token_index;
    cst_advance(state);
    u32 end_node = 0;
    if (!cst_parse_expr_bp(state, 0, &end_node)) {
        return false;
    }

    return cst_emit_pattern(state,
                            (CstPattern){
                                .kind        = range_kind,
                                .token_index = token_index,
                                .a           = start_node,
                                .b           = end_node,
                            },
                            out_pattern);
}

//------------------------------------------------------------------------------
// Parse one expression using Pratt binding powers.

internal bool cst_parse_failure_handler(CstParseState* state,
                                        u32            token_index,
                                        u32            scrutinee,
                                        u32*           out_node)
{
    u32 binder = U32_MAX, binder_token = U32_MAX;
    if (!cst_parse_on_extract_binder(state, &binder, &binder_token)) {
        return false;
    }
    if (cst_current_token(state).kind != TK_LBrace) {
        return false;
    }
    u32 handler;
    if (!cst_parse_on_branch_expr(state, &handler)) {
        return false;
    }
    u32 first = (u32)array_count(state->cst.on_branches);
    array_push(state->cst.on_branches,
               ((CstOnBranch){.expr_node_index      = handler,
                              .guard_node_index     = U32_MAX,
                              .binder_symbol_handle = U32_MAX,
                              .binder_token_index   = U32_MAX}));
    array_push(state->cst.on_branches,
               ((CstOnBranch){.expr_node_index      = handler,
                              .flags                = COBF_Else,
                              .guard_node_index     = U32_MAX,
                              .binder_symbol_handle = binder,
                              .binder_token_index   = binder_token}));
    u32 index = (u32)array_count(state->cst.ons);
    array_push(state->cst.ons,
               ((CstOnInfo){.kind         = COK_Bool,
                            .shorthand    = true,
                            .first_branch = first,
                            .branch_count = 2}));
    return cst_emit_node(state,
                         ((CstNode){.kind        = CK_On,
                                    .token_index = token_index,
                                    .a           = scrutinee,
                                    .b           = index}),
                         out_node);
}

internal bool cst_parse_nested_expr(CstParseState* state, u32* out_node)
{
    bool boundary                     = state->stop_before_on_branch_head;
    bool for_boundary                 = state->stop_before_for_body;
    state->stop_before_for_body       = false;
    state->stop_before_on_branch_head = false;
    bool parsed                       = cst_parse_expr_bp(state, 0, out_node);
    state->stop_before_on_branch_head = boundary;
    state->stop_before_for_body       = for_boundary;
    return parsed;
}

internal bool cst_parse_expr_bp(CstParseState* state, u8 min_bp, u32* out_node)
{
    u32       left         = 0;
    bool      boundary     = state->stop_before_on_branch_head;
    bool      for_boundary = state->stop_before_for_body;
    TokenKind prefix       = cst_current_token(state).kind;
    if (prefix == TK_LParen || prefix == TK_LBracket || prefix == TK_LBrace ||
        prefix == TK_Dollar) {
        state->stop_before_on_branch_head = false;
        state->stop_before_for_body       = false;
    }
    bool parsed                       = cst_parse_prefix(state, &left);
    state->stop_before_on_branch_head = boundary;
    state->stop_before_for_body       = for_boundary;
    if (!parsed) {
        return false;
    }

    while (true) {
        Token token    = cst_current_token(state);
        u8    left_bp  = 0;
        u8    right_bp = 0;

        if (state->stop_before_on_branch_head &&
            cst_current_token_starts_on_branch_head(state)) {
            break;
        }

        if (state->stop_before_call && token.kind == TK_LParen) {
            break;
        }

        if (state->stop_before_ffi_name && token.kind == TK_Symbol &&
            cst_peek_kind_at(state, 1) == TK_LParen) {
            break;
        }
        if (state->stop_before_ffi_name && token.kind == TK_LBrace) {
            break;
        }

        if (state->stop_before_for_body &&
            (token.kind == TK_LBrace || token.kind == TK_Dollar)) {
            break;
        }

        if (state->stop_before_block_lbrace && token.kind == TK_LBrace &&
            cst_lbrace_starts_on_value_branch_block(state)) {
            break;
        }

        bool starts_plex = false;
        if (token.kind == TK_LBrace) {
            starts_plex = (state->cst.nodes[left].kind == CK_SymbolRef ||
                           state->cst.nodes[left].kind == CK_Field ||
                           (state->cst.nodes[left].kind == CK_Index &&
                            (state->cst.nodes[state->cst.nodes[left].a].kind ==
                                 CK_SymbolRef ||
                             state->cst.nodes[state->cst.nodes[left].a].kind ==
                                 CK_Field))) &&
                          (cst_peek_kind_at(state, 1) == TK_RBrace ||
                           cst_peek_kind_at(state, 1) == TK_Ellipsis ||
                           (cst_peek_kind_at(state, 1) == TK_Symbol &&
                            ((cst_peek_kind_at(state, 2) == TK_Colon &&
                              cst_peek_kind_at(state, 3) != TK_Equal) ||
                             cst_peek_kind_at(state, 2) == TK_Comma ||
                             cst_peek_kind_at(state, 2) == TK_RBrace ||
                             cst_peek_kind_at(state, 2) == TK_Ellipsis ||
                             cst_peek_kind_at(state, 2) == TK_Symbol)));
            if (!starts_plex) {
                break;
            }
        }
        if (state->stop_before_block_lbrace && token.kind == TK_LBrace &&
            !starts_plex) {
            break;
        }

        bool caret_is_postfix = token.kind == TK_Caret;
        bool detached_postfix =
            token.kind == TK_Bang &&
            !cst_token_is_adjacent_to_previous(state, state->token_index);
        if (detached_postfix) {
            break;
        }
        if (!caret_is_postfix &&
            !cst_infix_binding_power(token.kind, &left_bp, &right_bp)) {
            if (token.kind == TK_StringContinuationStart &&
                cst_node_is_stringish(&state->cst, left)) {
                u32 right                    = 0;
                u32 continuation_token_index = state->token_index;
                if (!cst_parse_interpolated_string(state, &right)) {
                    return false;
                }
                if (state->cst.nodes[left].kind == CK_InterpolatedString) {
                    if (!cst_emit_interpolated_string_continuation(
                            state,
                            continuation_token_index,
                            left,
                            right,
                            &left)) {
                        return false;
                    }
                    continue;
                }
                if (!cst_emit_node(
                        state,
                        (CstNode){
                            .kind        = CK_StringConcat,
                            .token_index = state->cst.nodes[right].token_index,
                            .a           = left,
                            .b           = right,
                        },
                        &left)) {
                    return false;
                }
                continue;
            }
            if (cst_starts_binding(state)) {
                break;
            }
            if (state->allow_statement_boundary && !starts_plex &&
                cst_token_starts_expression(token.kind)) {
                break;
            }
            break;
        }

        if (caret_is_postfix) {
            left_bp  = CST_BP_PREFIX + 10;
            right_bp = CST_BP_PREFIX + 10;
        }

        if (left_bp < min_bp ||
            (!cst_postfix_token_can_cross_statement_boundary(token.kind) &&
             left_bp >= CST_BP_PREFIX + 10 &&
             cst_token_has_newline_before(state, state->token_index))) {
            break;
        }

        u32 token_index = state->token_index;
        u32 right       = 0;
        cst_advance(state);
        if (token.kind == TK_else) {
            if (!cst_parse_failure_handler(state, token_index, left, &left)) {
                return false;
            }
            continue;
        }
        if (token.kind == TK_LParen) {
            Array(u32) args = NULL;
            if (cst_current_token(state).kind != TK_RParen) {
                for (;;) {
                    if (!cst_parse_nested_expr(state, &right)) {
                        array_free(args);
                        return false;
                    }
                    array_push(args, right);
                    if (cst_current_token(state).kind == TK_Comma) {
                        cst_advance(state);
                        continue;
                    }
                    break;
                }
            }
            if (!cst_consume(state, TK_RParen)) {
                array_free(args);
                return false;
            }

            u32 first_arg = (u32)array_count(state->cst.call_args);
            for (u32 i = 0; i < array_count(args); ++i) {
                array_push(state->cst.call_args, args[i]);
            }
            u32 arg_count = (u32)array_count(args);
            array_free(args);
            u32 call_index = (u32)array_count(state->cst.calls);
            array_push(state->cst.calls,
                       (CstCallInfo){
                           .first_arg = first_arg,
                           .arg_count = arg_count,
                       });

            if (!cst_emit_node(state,
                               (CstNode){
                                   .kind        = CK_Call,
                                   .token_index = token_index,
                                   .a           = left,
                                   .b           = call_index,
                               },
                               &left)) {
                return false;
            }
            continue;
        }
        if (cst_token_is_assignment_operator(token.kind)) {
            if (!cst_node_can_be_assignment_target(&state->cst, left)) {
                return false;
            }
            if (!cst_parse_expr_bp(state, right_bp, &right)) {
                return false;
            }
            if (!cst_emit_node(state,
                               (CstNode){
                                   .kind        = CK_Assign,
                                   .token_index = token_index,
                                   .a           = left,
                                   .b           = right,
                               },
                               &left)) {
                return false;
            }
            continue;
        }
        if (token.kind == TK_LBracket) {
            u32  start    = U32_MAX;
            u32  end      = U32_MAX;
            bool is_slice = false;
            if (cst_current_token(state).kind == TK_Range) {
                is_slice = true;
            } else {
                if (!cst_parse_nested_expr(state, &start)) {
                    return false;
                }
                if (cst_current_token(state).kind == TK_Range) {
                    is_slice = true;
                }
            }
            if (is_slice) {
                if (!cst_consume(state, TK_Range)) {
                    return false;
                }
                if (cst_token_starts_expression(
                        cst_current_token(state).kind)) {
                    if (!cst_parse_nested_expr(state, &end)) {
                        return false;
                    }
                }
                if (!cst_consume(state, TK_RBracket)) {
                    return false;
                }
                u32 slice_index = (u32)array_count(state->cst.slices);
                array_push(state->cst.slices,
                           (CstSliceInfo){
                               .target_node_index = left,
                               .start_node_index  = start,
                               .end_node_index    = end,
                           });
                if (!cst_emit_node(state,
                                   (CstNode){
                                       .kind        = CK_Slice,
                                       .token_index = token_index,
                                       .a           = slice_index,
                                   },
                                   &left)) {
                    return false;
                }
                continue;
            }
            if (cst_current_token(state).kind == TK_Comma) {
                Array(u32) args = NULL;
                array_push(args, start);
                while (cst_current_token(state).kind == TK_Comma) {
                    cst_advance(state);
                    u32 argument;
                    if (!cst_parse_nested_expr(state, &argument)) {
                        array_free(args);
                        return false;
                    }
                    array_push(args, argument);
                }
                u32 first = (u32)array_count(state->cst.tuple_items);
                for (u32 i = 0; i < array_count(args); ++i) {
                    array_push(state->cst.tuple_items, args[i]);
                }
                u32 count = (u32)array_count(args);
                array_free(args);
                if (!cst_emit_node(state,
                                   (CstNode){.kind        = CK_Tuple,
                                             .token_index = token_index,
                                             .a           = first,
                                             .b           = count,
                                             .flags       = CNF_TypeArguments},
                                   &start)) {
                    return false;
                }
            }
            if (!cst_consume(state, TK_RBracket)) {
                return false;
            }
            if (!cst_emit_node(state,
                               (CstNode){
                                   .kind        = CK_Index,
                                   .token_index = token_index,
                                   .a           = left,
                                   .b           = start,
                               },
                               &left)) {
                return false;
            }
            continue;
        }
        if (token.kind == TK_LBrace) {
            Array(CstPlexLiteralField) fields = NULL;
            u32 flags                         = CPLF_None;
            while (cst_current_token(state).kind != TK_RBrace) {
                if (cst_current_token(state).kind == TK_Ellipsis) {
                    flags |= CPLF_DefaultMissing;
                    cst_advance(state);
                    if (cst_current_token(state).kind == TK_Comma) {
                        cst_advance(state);
                    }
                    break;
                }
                if (cst_current_token(state).kind != TK_Symbol) {
                    array_free(fields);
                    return false;
                }
                u32 field_token  = state->token_index;
                u32 field_symbol = cst_current_symbol_handle(state);
                if (!cst_parse_plex_literal_field_value(
                        state, field_token, field_symbol, &right)) {
                    array_free(fields);
                    return false;
                }
                array_push(fields,
                           (CstPlexLiteralField){
                               .token_index      = field_token,
                               .symbol_handle    = field_symbol,
                               .value_node_index = right,
                           });
                if (cst_current_token(state).kind == TK_Comma) {
                    cst_advance(state);
                    continue;
                }
                if (cst_current_token(state).kind == TK_Ellipsis) {
                    continue;
                }
                if (cst_current_token(state).kind == TK_Symbol) {
                    continue;
                }
                break;
            }
            if (!cst_consume(state, TK_RBrace)) {
                array_free(fields);
                return false;
            }
            u32 first_field = (u32)array_count(state->cst.plex_literal_fields);
            for (u32 i = 0; i < array_count(fields); ++i) {
                array_push(state->cst.plex_literal_fields, fields[i]);
            }
            u32 field_count = (u32)array_count(fields);
            array_free(fields);

            u32 literal_index = (u32)array_count(state->cst.plex_literals);
            array_push(state->cst.plex_literals,
                       (CstPlexLiteralInfo){
                           .target_node_index = left,
                           .first_field       = first_field,
                           .field_count       = field_count,
                           .flags             = flags,
                       });
            if (!cst_emit_node(state,
                               (CstNode){
                                   .kind        = CK_Plex,
                                   .token_index = token_index,
                                   .a           = literal_index,
                               },
                               &left)) {
                return false;
            }
            continue;
        }
        if (token.kind == TK_with) {
            if (!cst_consume(state, TK_LBrace)) {
                return false;
            }
            Array(CstPlexLiteralField) fields = NULL;
            u32 flags                         = CPLF_None;
            while (cst_current_token(state).kind != TK_RBrace) {
                if (cst_current_token(state).kind == TK_Ellipsis) {
                    flags |= CPLF_DefaultMissing;
                    cst_advance(state);
                    if (cst_current_token(state).kind == TK_Comma) {
                        cst_advance(state);
                    }
                    break;
                }
                if (cst_current_token(state).kind != TK_Symbol) {
                    return false;
                }
                u32 field_token  = state->token_index;
                u32 field_symbol = cst_current_symbol_handle(state);
                if (!cst_parse_plex_literal_field_value(
                        state, field_token, field_symbol, &right)) {
                    return false;
                }
                array_push(fields,
                           (CstPlexLiteralField){
                               .token_index      = field_token,
                               .symbol_handle    = field_symbol,
                               .value_node_index = right,
                           });
                if (cst_current_token(state).kind == TK_Comma) {
                    cst_advance(state);
                    continue;
                }
                if (cst_current_token(state).kind == TK_Ellipsis) {
                    continue;
                }
                if (cst_current_token(state).kind == TK_Symbol) {
                    continue;
                }
                break;
            }
            if (!cst_consume(state, TK_RBrace)) {
                array_free(fields);
                return false;
            }
            u32 first_field = (u32)array_count(state->cst.plex_literal_fields);
            for (u32 i = 0; i < array_count(fields); ++i) {
                array_push(state->cst.plex_literal_fields, fields[i]);
            }
            u32 field_count = (u32)array_count(fields);
            array_free(fields);

            u32 literal_index = (u32)array_count(state->cst.plex_literals);
            array_push(state->cst.plex_literals,
                       (CstPlexLiteralInfo){
                           .target_node_index = left,
                           .first_field       = first_field,
                           .field_count       = field_count,
                           .flags             = flags,
                       });
            if (!cst_emit_node(state,
                               (CstNode){
                                   .kind        = CK_PlexUpdate,
                                   .token_index = token_index,
                                   .a           = literal_index,
                               },
                               &left)) {
                return false;
            }
            continue;
        }
        if (token.kind == TK_Dot) {
            if (cst_current_token(state).kind == TK_Integer) {
                u32 integer_index = cst_current_integer_index(state);
                if (integer_index == CST_NO_VALUE) {
                    return false;
                }
                u64 field_index = state->lexer->integers[integer_index];
                if (field_index > UINT32_MAX) {
                    return false;
                }
                cst_advance(state);
                if (!cst_emit_node(state,
                                   (CstNode){
                                       .kind        = CK_TupleField,
                                       .token_index = token_index + 1,
                                       .a           = left,
                                       .b           = (u32)field_index,
                                   },
                                   &left)) {
                    return false;
                }
                continue;
            }
            if (cst_current_token(state).kind == TK_as) {
                cst_advance(state);
                if (!cst_consume(state, TK_LParen)) {
                    return false;
                }
                right     = CST_NO_VALUE;
                u32 extra = CST_NO_VALUE;
                if (cst_current_token(state).kind != TK_RParen) {
                    TokenKind first = cst_current_token(state).kind;
                    // Named types and count expressions share expression
                    // syntax; the semantic pass distinguishes them.
                    if (first == TK_Caret || first == TK_LBracket ||
                        first == TK_Question || first == TK_fn ||
                        first == TK_plex || first == TK_union) {
                        if (!cst_parse_type(state, &right)) {
                            return false;
                        }
                    } else if (!cst_parse_expr_bp(state, 0, &extra)) {
                        return false;
                    }
                    if (cst_current_token(state).kind == TK_Comma) {
                        if (right == CST_NO_VALUE) {
                            right = extra;
                        }
                        cst_advance(state);
                        if (!cst_parse_expr_bp(state, 0, &extra)) {
                            return false;
                        }
                    }
                }
                if (!cst_consume(state, TK_RParen)) {
                    return false;
                }

                u32 cast_index = (u32)array_count(state->cst.casts);
                array_push(state->cst.casts,
                           (CstCastInfo){
                               .type_node_index  = right,
                               .extra_node_index = extra,
                           });
                if (!cst_emit_node(state,
                                   (CstNode){
                                       .kind        = CK_Cast,
                                       .token_index = token_index,
                                       .a           = left,
                                       .b           = cast_index,
                                   },
                                   &left)) {
                    return false;
                }
                continue;
            }
            if (cst_current_token(state).kind != TK_Symbol) {
                return false;
            }
            u32 symbol_handle = cst_current_symbol_handle(state);
            cst_advance(state);
            if (!cst_emit_node(state,
                               (CstNode){
                                   .kind        = CK_Field,
                                   .token_index = token_index + 1,
                                   .a           = left,
                                   .b           = symbol_handle,
                               },
                               &left)) {
                return false;
            }
            continue;
        }

        if (token.kind == TK_Caret) {
            if (!cst_emit_node(state,
                               (CstNode){
                                   .kind        = CK_Deref,
                                   .token_index = token_index,
                                   .a           = left,
                               },
                               &left)) {
                return false;
            }
            continue;
        }

        if (token.kind == TK_Bang || token.kind == TK_Question) {
            if (!cst_emit_node(state,
                               (CstNode){
                                   .kind        = token.kind == TK_Bang
                                                      ? CK_ErrorInject
                                                      : CK_Propagate,
                                   .token_index = token_index,
                                   .a           = left,
                               },
                               &left)) {
                return false;
            }
            continue;
        }

        if (!cst_parse_expr_bp(state, right_bp, &right)) {
            return false;
        }

        CstKind kind = CK_IntegerPlus;
        switch (token.kind) {
        case TK_Plus:
            kind = CK_IntegerPlus;
            break;
        case TK_Minus:
            kind = CK_IntegerMinus;
            break;
        case TK_Star:
            kind = CK_IntegerMultiply;
            break;
        case TK_Slash:
            kind = CK_IntegerDivide;
            break;
        case TK_Percent:
            kind = CK_IntegerModulo;
            break;
        case TK_Amp:
            kind = CK_BitwiseAnd;
            break;
        case TK_Tilde:
            kind = CK_BitwiseXor;
            break;
        case TK_Pipe:
            kind = CK_BitwiseOr;
            break;
        case TK_ShiftLeft:
            kind = CK_ShiftLeft;
            break;
        case TK_ShiftRight:
            kind = CK_ShiftRight;
            break;
        case TK_EqualEqual:
            kind = CK_Equal;
            break;
        case TK_BangEqual:
            kind = CK_NotEqual;
            break;
        case TK_Less:
            kind = CK_Less;
            break;
        case TK_LessEqual:
            kind = CK_LessEqual;
            break;
        case TK_Greater:
            kind = CK_Greater;
            break;
        case TK_GreaterEqual:
            kind = CK_GreaterEqual;
            break;
        case TK_in:
            kind = CK_InRange;
            break;
        case TK_AmpAmp:
            kind = CK_LogicalAnd;
            break;
        case TK_PipePipe:
            kind = CK_LogicalOr;
            break;
        case TK_Backslash:
            kind = CK_Fallback;
            break;
        default:
            return false;
        }

        if (!cst_emit_node(state,
                           (CstNode){
                               .kind        = kind,
                               .token_index = token_index,
                               .a           = left,
                               .b           = right,
                           },
                           &left)) {
            return false;
        }
    }

    *out_node = left;
    return true;
}

internal bool cst_parse_block_statement(CstParseState* state);
internal bool cst_parse_block_on(CstParseState* state, u32* out_node);

internal bool cst_parse_nested_block(CstParseState* state, u32* out_node)
{
    u32 block_token_index = state->token_index;
    if (!cst_consume(state, TK_LBrace)) {
        return false;
    }

    u32 block_index = 0;
    if (!cst_emit_node(state,
                       (CstNode){
                           .kind        = CK_Block,
                           .token_index = block_token_index,
                       },
                       &block_index)) {
        return false;
    }
    u32 first_statement = (u32)array_count(state->cst.nodes);

    while (cst_current_token(state).kind != TK_RBrace) {
        if (!cst_parse_block_statement(state)) {
            return false;
        }

        // Keep tooling on the structured CST path when a statement has an
        // accidental C-style terminator. The compiler parser still diagnoses
        // the semicolon; the formatter drops it while formatting the rest of
        // the block normally.
        if (cst_current_token(state).kind == TK_Semicolon) {
            cst_advance(state);
        }

        if (cst_current_token(state).kind == TK_EOF) {
            return false;
        }
        if (cst_current_token(state).kind == TK_RBrace) {
            break;
        }
    }

    if (!cst_consume(state, TK_RBrace)) {
        return false;
    }

    state->cst.nodes[block_index].a = first_statement;
    state->cst.nodes[block_index].b = (u32)array_count(state->cst.nodes);
    if (out_node) {
        *out_node = block_index;
    }
    return true;
}

internal bool cst_parse_for_clause_item(CstParseState* state,
                                        bool           allow_declaration,
                                        u32*           out_node,
                                        bool*          out_raw_expr)
{
    u32 token_index = state->token_index;

    if (allow_declaration && cst_starts_binding(state)) {
        *out_raw_expr = false;
        if (cst_starts_variable(state) && !cst_starts_annotated_bind(state)) {
            return cst_parse_variable(state, out_node);
        }
        return cst_parse_bind(state, out_node);
    }

    if (allow_declaration && cst_starts_variable(state)) {
        *out_raw_expr = false;
        return cst_parse_variable(state, out_node);
    }

    if (cst_starts_assignment(state)) {
        u32 symbol_handle = cst_current_symbol_handle(state);
        u32 target        = 0;
        u32 value         = 0;
        if (symbol_handle == CST_NO_VALUE) {
            return false;
        }
        if (!cst_emit_node(state,
                           (CstNode){
                               .kind        = CK_SymbolRef,
                               .token_index = token_index,
                               .a           = symbol_handle,
                           },
                           &target)) {
            return false;
        }
        cst_advance(state);
        cst_advance(state);
        if (!cst_parse_expr_bp(state, 0, &value)) {
            return false;
        }
        *out_raw_expr = false;
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_Assign,
                                 .token_index = token_index + 1,
                                 .a           = target,
                                 .b           = value,
                             },
                             out_node);
    }

    *out_raw_expr               = true;
    bool previous_for_body      = state->stop_before_for_body;
    state->stop_before_for_body = true;
    bool ok                     = cst_parse_expr_bp(state, 0, out_node);
    state->stop_before_for_body = previous_for_body;
    return ok;
}

internal bool
cst_wrap_for_expr_item(CstParseState* state, u32 token_index, u32* in_out_node)
{
    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_Statement,
                             .token_index = token_index,
                             .a           = *in_out_node,
                         },
                         in_out_node);
}

internal bool cst_parse_for_item_list(CstParseState* state,
                                      bool           allow_declaration,
                                      TokenKind      terminator,
                                      u32            first_node,
                                      bool           first_raw_expr,
                                      u32            first_token_index,
                                      u32*           out_first_item,
                                      u32*           out_item_count)
{
    u32 first_item = (u32)array_count(state->cst.for_items);
    u32 item_count = 0;
    u32 item       = first_node;
    if (first_raw_expr &&
        !cst_wrap_for_expr_item(state, first_token_index, &item)) {
        return false;
    }
    array_push(state->cst.for_items, item);
    item_count++;

    while (cst_current_token(state).kind == TK_Comma) {
        cst_advance(state);
        u32  next_item        = 0;
        bool next_is_raw_expr = false;
        u32  next_token_index = state->token_index;
        if (!cst_parse_for_clause_item(
                state, allow_declaration, &next_item, &next_is_raw_expr)) {
            return false;
        }
        if (next_is_raw_expr &&
            !cst_wrap_for_expr_item(state, next_token_index, &next_item)) {
            return false;
        }
        array_push(state->cst.for_items, next_item);
        item_count++;
    }

    if (cst_current_token(state).kind != terminator &&
        !(terminator == TK_LBrace &&
          cst_current_token(state).kind == TK_Dollar)) {
        return false;
    }

    *out_first_item = first_item;
    *out_item_count = item_count;
    return true;
}

internal bool cst_token_is_for_body_start(TokenKind kind)
{
    return kind == TK_LBrace || kind == TK_Dollar;
}

internal bool
cst_parse_for_body(CstParseState* state, CstForInfo* for_info, u32* out_body)
{
    if (cst_current_token(state).kind == TK_Dollar) {
        cst_advance(state);
        if (cst_current_token(state).kind != TK_Symbol) {
            return false;
        }
        for_info->label_symbol = cst_current_symbol_handle(state);
        cst_advance(state);
    }

    return cst_current_token(state).kind == TK_LBrace &&
           cst_parse_nested_block(state, out_body);
}

internal bool cst_parse_for(CstParseState* state, u32* out_node)
{
    u32        token_index = state->token_index;
    u32        for_node    = 0;
    u32        body        = 0;
    CstForInfo for_info    = {
        .mode                 = CFM_Condition,
        .first_init           = U32_MAX,
        .init_count           = 0,
        .condition_node_index = U32_MAX,
        .first_update         = U32_MAX,
        .update_count         = 0,
        .iterable_node_index  = U32_MAX,
        .index_symbol         = U32_MAX,
        .index_token_index    = U32_MAX,
        .item_symbol          = U32_MAX,
        .item_token_index     = U32_MAX,
        .label_symbol         = U32_MAX,
        .else_block_index     = U32_MAX,
    };
    if (!cst_emit_node(state,
                       (CstNode){
                           .kind        = CK_For,
                           .token_index = token_index,
                       },
                       &for_node)) {
        return false;
    }
    cst_advance(state);
    bool starts_for_in = (cst_current_token(state).kind == TK_Symbol &&
                          (cst_peek_kind_at(state, 1) == TK_in ||
                           (cst_peek_kind_at(state, 1) == TK_Comma &&
                            cst_peek_kind_at(state, 2) == TK_Symbol)));
    if (!cst_token_is_for_body_start(cst_current_token(state).kind) &&
        starts_for_in) {
        for_info.mode = CFM_In;
        if (cst_current_token(state).kind == TK_Symbol &&
            cst_peek_kind_at(state, 1) == TK_Comma) {
            for_info.index_symbol      = cst_current_symbol_handle(state);
            for_info.index_token_index = state->token_index;
            cst_advance(state);
            if (!cst_consume(state, TK_Comma)) {
                return false;
            }
            if (cst_current_token(state).kind != TK_Symbol) {
                return false;
            }
        }
        for_info.item_symbol      = cst_current_symbol_handle(state);
        for_info.item_token_index = state->token_index;
        cst_advance(state);
        if (!cst_consume(state, TK_in)) {
            return false;
        }
        bool previous_stop_before_for_body = state->stop_before_for_body;
        state->stop_before_for_body        = true;
        bool parsed_iterable =
            cst_parse_expr_bp(state, 0, &for_info.iterable_node_index);
        state->stop_before_for_body = previous_stop_before_for_body;
        if (!parsed_iterable) {
            return false;
        }
    } else if (!cst_token_is_for_body_start(cst_current_token(state).kind)) {
        if (cst_current_token(state).kind == TK_Semicolon) {
            for_info.mode = CFM_CStyle;
            if (!cst_consume(state, TK_Semicolon)) {
                return false;
            }
            if (cst_current_token(state).kind != TK_Semicolon) {
                if (!cst_parse_expr_bp(
                        state, 0, &for_info.condition_node_index)) {
                    return false;
                }
            }
            if (!cst_consume(state, TK_Semicolon)) {
                return false;
            }
            if (!cst_token_is_for_body_start(cst_current_token(state).kind)) {
                u32  update_node        = 0;
                bool update_raw_expr    = false;
                u32  update_token_index = state->token_index;
                if (!cst_parse_for_clause_item(
                        state, false, &update_node, &update_raw_expr) ||
                    !cst_parse_for_item_list(state,
                                             false,
                                             TK_LBrace,
                                             update_node,
                                             update_raw_expr,
                                             update_token_index,
                                             &for_info.first_update,
                                             &for_info.update_count)) {
                    return false;
                }
            }
        } else {
            u32  first_node        = 0;
            bool first_raw_expr    = false;
            u32  first_token_index = state->token_index;
            if (!cst_parse_for_clause_item(
                    state, true, &first_node, &first_raw_expr)) {
                return false;
            }

            if (cst_token_is_for_body_start(cst_current_token(state).kind)) {
                if (!first_raw_expr) {
                    return false;
                }
                for_info.condition_node_index = first_node;
            } else if (cst_current_token(state).kind == TK_Comma ||
                       cst_current_token(state).kind == TK_Semicolon) {
                for_info.mode = CFM_CStyle;
                if (cst_current_token(state).kind == TK_Comma) {
                    if (!cst_parse_for_item_list(state,
                                                 true,
                                                 TK_Semicolon,
                                                 first_node,
                                                 first_raw_expr,
                                                 first_token_index,
                                                 &for_info.first_init,
                                                 &for_info.init_count)) {
                        return false;
                    }
                } else {
                    u32 init_item = first_node;
                    if (first_raw_expr &&
                        !cst_wrap_for_expr_item(
                            state, first_token_index, &init_item)) {
                        return false;
                    }
                    for_info.first_init =
                        (u32)array_count(state->cst.for_items);
                    for_info.init_count = 1;
                    array_push(state->cst.for_items, init_item);
                }

                if (!cst_consume(state, TK_Semicolon)) {
                    return false;
                }

                if (cst_current_token(state).kind != TK_Semicolon) {
                    if (!cst_parse_expr_bp(
                            state, 0, &for_info.condition_node_index)) {
                        return false;
                    }
                }
                if (!cst_consume(state, TK_Semicolon)) {
                    return false;
                }

                if (!cst_token_is_for_body_start(
                        cst_current_token(state).kind)) {
                    u32  update_node        = 0;
                    bool update_raw_expr    = false;
                    u32  update_token_index = state->token_index;
                    if (!cst_parse_for_clause_item(
                            state, false, &update_node, &update_raw_expr) ||
                        !cst_parse_for_item_list(state,
                                                 false,
                                                 TK_LBrace,
                                                 update_node,
                                                 update_raw_expr,
                                                 update_token_index,
                                                 &for_info.first_update,
                                                 &for_info.update_count)) {
                        return false;
                    }
                }
            } else {
                return false;
            }
        }
    }
    if (!cst_parse_for_body(state, &for_info, &body)) {
        return false;
    }
    if (cst_current_token(state).kind == TK_else) {
        cst_advance(state);
        if (!cst_parse_nested_block(state, &for_info.else_block_index)) {
            return false;
        }
    }
    u32 for_info_index = (u32)array_count(state->cst.fors);
    array_push(state->cst.fors, for_info);
    state->cst.nodes[for_node].a = for_info_index;
    state->cst.nodes[for_node].b = body;
    if (out_node) {
        *out_node = for_node;
    }
    return true;
}

internal bool cst_parse_block_statement(CstParseState* state)
{
    u32 token_index = state->token_index;

    if (cst_current_token(state).kind == TK_pragma) {
        return cst_parse_pragma(state, NULL);
    }

    if (cst_current_token(state).kind == TK_ffi ||
        cst_current_token(state).kind == TK_intrinsic) {
        return cst_parse_ffi_def(state, NULL, true, CNF_None);
    }

    if (cst_current_token(state).kind == TK_use) {
        return cst_parse_use(state, NULL, 0);
    }

    if (cst_current_token(state).kind == TK_on &&
        ((cst_peek_kind_at(state, 1) == TK_String &&
          cst_peek_kind_at(state, 2) == TK_LBrace) ||
         (cst_peek_kind_at(state, 1) == TK_Bang &&
          cst_peek_kind_at(state, 2) == TK_String &&
          cst_peek_kind_at(state, 3) == TK_LBrace))) {
        return cst_parse_block_on(state, NULL);
    }

    if (cst_current_token(state).kind == TK_defer ||
        cst_current_token(state).kind == TK_undo) {
        u32 defer_node = 0;
        if (!cst_emit_node(state,
                           (CstNode){
                               .kind = CK_Defer,
                               .b    = cst_current_token(state).kind == TK_undo,
                               .token_index = token_index,
                               .a           = U32_MAX,
                           },
                           &defer_node)) {
            return false;
        }
        cst_advance(state);
        u32 first_deferred_node = (u32)array_count(state->cst.nodes);
        if (!cst_parse_block_statement(state)) {
            return false;
        }
        u32 deferred_statement = first_deferred_node;
        if (state->cst.nodes[first_deferred_node].kind != CK_Block &&
            state->cst.nodes[first_deferred_node].kind != CK_For &&
            state->cst.nodes[first_deferred_node].kind != CK_Return &&
            state->cst.nodes[first_deferred_node].kind != CK_Break &&
            state->cst.nodes[first_deferred_node].kind != CK_Continue &&
            state->cst.nodes[first_deferred_node].kind != CK_Defer) {
            for (u32 i = first_deferred_node + 1;
                 i < array_count(state->cst.nodes);
                 ++i) {
                if (cst_node_is_block_statement(&state->cst.nodes[i])) {
                    deferred_statement = i;
                }
            }
        }
        state->cst.nodes[defer_node].a = deferred_statement;
        return true;
    }

    if (cst_current_token(state).kind == TK_assert) {
        cst_advance(state);
        u32 condition = 0;
        u32 message   = U32_MAX;
        if (!cst_parse_expr_bp(state, 0, &condition)) {
            return false;
        }
        if (cst_current_token(state).kind == TK_Comma) {
            cst_advance(state);
            if (!cst_parse_expr_bp(state, 0, &message)) {
                return false;
            }
        }
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_Assert,
                                 .token_index = token_index,
                                 .a           = condition,
                                 .b           = message,
                             },
                             NULL);
    }

    if (cst_current_token(state).kind == TK_break ||
        cst_current_token(state).kind == TK_again) {
        CstKind kind =
            cst_current_token(state).kind == TK_break ? CK_Break : CK_Continue;
        cst_advance(state);
        u32 payload = U32_MAX;
        u32 label   = U32_MAX;
        if (cst_current_token(state).kind == TK_Dollar) {
            cst_advance(state);
            if (cst_current_token(state).kind != TK_Symbol) {
                return false;
            }
            label = cst_current_symbol_handle(state);
            cst_advance(state);
        }
        if (kind == CK_Break && cst_current_token(state).kind == TK_on) {
            return cst_parse_break_on_expr(state, token_index, label, NULL);
        }
        if (kind == CK_Break &&
            cst_token_starts_expression(cst_current_token(state).kind)) {
            if (!cst_parse_expr_bp(state, 0, &payload)) {
                return false;
            }
        }
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = kind,
                                 .token_index = token_index,
                                 .a           = payload,
                                 .b           = label,
                             },
                             NULL);
    }

    if (cst_current_token(state).kind == TK_return) {
        u32 expr = U32_MAX;
        cst_advance(state);
        if (cst_token_starts_expression(cst_current_token(state).kind) &&
            !cst_token_has_newline_before(state, state->token_index) &&
            !cst_parse_expr_bp(state, 0, &expr)) {
            return false;
        }
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_Return,
                                 .token_index = token_index,
                                 .a           = expr,
                             },
                             NULL);
    }

    if (cst_current_token(state).kind == TK_LParen ||
        cst_current_token(state).kind == TK_LBrace) {
        u32 cursor = state->token_index;
        if (cst_skip_balanced_tokens(state,
                                     &cursor,
                                     cst_current_token(state).kind,
                                     cst_current_token(state).kind == TK_LParen
                                         ? TK_RParen
                                         : TK_RBrace) &&
            (cst_kind_at_stream_index(state, cursor) == TK_Colon ||
             cst_kind_at_stream_index(state, cursor) == TK_Equal)) {
            return cst_parse_destructure(state, NULL);
        }
    }

    if (cst_current_token(state).kind == TK_LBrace) {
        return cst_parse_nested_block(state, NULL);
    }

    if (cst_current_token(state).kind == TK_for) {
        return cst_parse_for(state, NULL);
    }

    if (cst_starts_binding(state)) {
        if (cst_starts_variable(state) && !cst_starts_annotated_bind(state)) {
            u32 symbol_handle = cst_current_symbol_handle(state);
            u32 payload       = 0;
            if (symbol_handle == CST_NO_VALUE) {
                return false;
            }
            cst_advance(state);
            if (!cst_parse_variable_payload(state, token_index, &payload)) {
                return false;
            }
            return cst_emit_node(state,
                                 (CstNode){
                                     .kind        = CK_Variable,
                                     .token_index = token_index,
                                     .a           = symbol_handle,
                                     .b           = payload,
                                 },
                                 NULL);
        }

        return cst_parse_bind(state, NULL);
    }

    if (cst_starts_variable(state)) {
        u32 symbol_handle = cst_current_symbol_handle(state);
        u32 payload       = 0;
        if (symbol_handle == CST_NO_VALUE) {
            return false;
        }
        cst_advance(state);
        if (!cst_parse_variable_payload(state, token_index, &payload)) {
            return false;
        }
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_Variable,
                                 .token_index = token_index,
                                 .a           = symbol_handle,
                                 .b           = payload,
                             },
                             NULL);
    }

    if (cst_starts_assignment(state)) {
        u32 symbol_handle = cst_current_symbol_handle(state);
        u32 target        = 0;
        u32 value         = 0;
        if (symbol_handle == CST_NO_VALUE) {
            return false;
        }
        if (!cst_emit_node(state,
                           (CstNode){
                               .kind        = CK_SymbolRef,
                               .token_index = token_index,
                               .a           = symbol_handle,
                           },
                           &target)) {
            return false;
        }
        cst_advance(state);
        cst_advance(state);
        if (!cst_parse_expr_bp(state, 0, &value)) {
            return false;
        }
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_Assign,
                                 .token_index = token_index + 1,
                                 .a           = target,
                                 .b           = value,
                             },
                             NULL);
    }

    u32 expr = 0;
    if (!cst_parse_expr_bp(state, 0, &expr)) {
        return false;
    }
    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_Statement,
                             .token_index = token_index,
                             .a           = expr,
                         },
                         NULL);
}

//------------------------------------------------------------------------------
// Parse one function block body as a sequence of statements.

internal bool cst_parse_fn_block(CstParseState* state,
                                 u32            fn_token_index,
                                 u32            signature_index,
                                 u32*           out_node)
{
    u32 block_node = 0;
    if (!cst_parse_nested_block(state, &block_node)) {
        return false;
    }

    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_FnBlock,
                             .token_index = fn_token_index,
                             .a           = signature_index,
                             .b           = block_node,
                         },
                         out_node);
}

//------------------------------------------------------------------------------
// Parse one function expression.

internal bool cst_parse_fn_expr(CstParseState* state, u32* out_node)
{
    u32 token_index     = state->token_index;
    u32 body            = 0;
    u32 signature_index = 0;

    if (cst_peek_kind_at(state, 1) == TK_LBrace) {
        cst_advance(state);
        if (!cst_parse_nested_block(state, &body)) {
            return false;
        }
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_CompoundFn,
                                 .token_index = token_index,
                                 .a           = body,
                             },
                             out_node);
    }

    if (!cst_parse_fn_signature(state, true, false, &signature_index)) {
        return false;
    }

    if (cst_current_token(state).kind == TK_FatArrow) {
        cst_advance(state);
        if (!cst_parse_expr_bp(state, 0, &body)) {
            return false;
        }

        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_FnExpr,
                                 .token_index = token_index,
                                 .a           = signature_index,
                                 .b           = body,
                             },
                             out_node);
    }

    if (cst_current_token(state).kind == TK_LBrace) {
        return cst_parse_fn_block(
            state, token_index, signature_index, out_node);
    }

    return false;
}

//------------------------------------------------------------------------------
// Parse one binding value, which may currently be either a function expression
// or a plain expression.

internal bool cst_parse_value(CstParseState* state, u32* out_node)
{
    if (cst_current_token(state).kind == TK_trait) {
        return cst_parse_trait(state, out_node);
    }

    if (cst_remaining_bind_value_is_type_syntax(state)) {
        return cst_parse_type(state, out_node);
    }

    if (cst_current_token(state).kind == TK_fn) {
        return cst_parse_fn_expr(state, out_node);
    }

    if (cst_current_token(state).kind == TK_ffi) {
        return cst_parse_ffi_def(state, out_node, false, CNF_None);
    }

    if (cst_current_token(state).kind == TK_intrinsic) {
        return cst_parse_ffi_def(state, out_node, false, CNF_None);
    }

    if (cst_current_token(state).kind == TK_use) {
        return cst_parse_mod_ref(state, out_node);
    }

    return cst_parse_expr_bp(state, 0, out_node);
}

internal bool cst_parse_mod_ref(CstParseState* state, u32* out_node)
{
    u32 token_index  = state->token_index;
    u32 first_symbol = (u32)array_count(state->cst.module_path_symbols);
    u32 symbol_count = 0;
    cst_advance(state);

    if (cst_current_token(state).kind != TK_Symbol) {
        return false;
    }

    for (;;) {
        u32 symbol_handle = cst_current_symbol_handle(state);
        if (symbol_handle == CST_NO_VALUE) {
            return false;
        }
        array_push(state->cst.module_path_symbols, symbol_handle);
        ++symbol_count;
        cst_advance(state);
        if (cst_current_token(state).kind != TK_Dot) {
            break;
        }
        cst_advance(state);
        if (cst_current_token(state).kind != TK_Symbol) {
            return false;
        }
    }

    u32 module_path_index = (u32)array_count(state->cst.module_paths);
    array_push(state->cst.module_paths,
               (CstModulePath){
                   .first_symbol = first_symbol,
                   .symbol_count = symbol_count,
               });
    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_ModRef,
                             .token_index = token_index,
                             .a           = module_path_index,
                         },
                         out_node);
}

internal bool cst_parse_ffi_def(CstParseState* state,
                                u32*           out_node,
                                bool           allow_block,
                                CstNodeFlag    flags)
{
    u32  token_index  = state->token_index;
    bool is_intrinsic = cst_current_token(state).kind == TK_intrinsic;
    cst_advance(state);

    u32 library_node_index = CST_NO_VALUE;
    if (is_intrinsic) {
        if (cst_current_token(state).kind != TK_String) {
            return false;
        }
    } else {
        bool old_stop_before_ffi_name = state->stop_before_ffi_name;
        state->stop_before_ffi_name   = true;
        bool parsed_library = cst_parse_expr_bp(state, 0, &library_node_index);
        state->stop_before_ffi_name = old_stop_before_ffi_name;
        if (!parsed_library) {
            return false;
        }
    }

    if (cst_current_token(state).kind == TK_LBrace) {
        if (!allow_block) {
            return false;
        }

        u32 first_ffi_info = (u32)array_count(state->cst.ffi_infos);
        u32 ffi_info_count = 0;
        cst_advance(state);

        while (cst_current_token(state).kind != TK_RBrace) {
            CstNodeFlag entry_flags = CNF_None;
            if (cst_current_token(state).kind == TK_pub) {
                entry_flags = CNF_Public;
                cst_advance(state);
            }
            if (cst_current_token(state).kind != TK_Symbol) {
                return false;
            }
            u32 symbol_token  = state->token_index;
            u32 symbol_handle = cst_current_symbol_handle(state);
            if (symbol_handle == CST_NO_VALUE) {
                return false;
            }
            cst_advance(state);

            u32 foreign_symbol_handle = symbol_handle;
            if (cst_current_token(state).kind == TK_Colon &&
                cst_peek_kind_at(state, 1) == TK_Colon) {
                cst_advance(state);
                cst_advance(state);
                if (cst_current_token(state).kind != TK_Symbol) {
                    return false;
                }
                foreign_symbol_handle = cst_current_symbol_handle(state);
                if (foreign_symbol_handle == CST_NO_VALUE) {
                    return false;
                }
                cst_advance(state);
            }

            u32 signature_index = 0;
            if (!cst_parse_callable_signature(
                    state, TK_EOF, true, false, &signature_index)) {
                return false;
            }

            array_push(state->cst.ffi_infos,
                       (CstFfiInfo){
                           .token_index           = symbol_token,
                           .library_node_index    = library_node_index,
                           .symbol_handle         = symbol_handle,
                           .foreign_symbol_handle = foreign_symbol_handle,
                           .signature_index       = signature_index,
                           .flags                 = entry_flags,
                       });
            ffi_info_count++;
        }

        cst_advance(state);

        u32 ffi_block_info_index = (u32)array_count(state->cst.ffi_block_infos);
        array_push(state->cst.ffi_block_infos,
                   (CstFfiBlockInfo){
                       .library_node_index = library_node_index,
                       .first_ffi_info     = first_ffi_info,
                       .ffi_info_count     = ffi_info_count,
                       .flags              = flags,
                   });

        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_FfiBlock,
                                 .flags       = flags,
                                 .token_index = token_index,
                                 .a           = ffi_block_info_index,
                             },
                             out_node);
    }

    if (!is_intrinsic && cst_current_token(state).kind != TK_Symbol) {
        return false;
    }
    u32 symbol_token  = state->token_index;
    u32 symbol_handle = CST_NO_VALUE;
    if (is_intrinsic) {
        const Token* token = &state->lexer->tokens[state->token_index];
        usize        start = token->offset + 1;
        usize        end   = lex_token_end_offset(state->lexer, token);
        if (end <= start) {
            return false;
        }
        string intrinsic_name = string_from(
            state->lexer->source.source.data + start, end - start - 1);
        InternAddResult ignored = {0};
        symbol_handle =
            lex_add_symbol((Lexer*)state->lexer, intrinsic_name, &ignored);
    } else {
        symbol_handle = cst_current_symbol_handle(state);
        if (symbol_handle == CST_NO_VALUE) {
            return false;
        }
    }
    cst_advance(state);

    u32 signature_index = 0;
    if (!cst_parse_callable_signature(
            state, TK_EOF, true, false, &signature_index)) {
        return false;
    }

    u32 ffi_info_index = (u32)array_count(state->cst.ffi_infos);
    array_push(state->cst.ffi_infos,
               (CstFfiInfo){
                   .token_index           = symbol_token,
                   .library_node_index    = library_node_index,
                   .symbol_handle         = symbol_handle,
                   .foreign_symbol_handle = symbol_handle,
                   .signature_index       = signature_index,
                   .flags                 = CNF_None,
               });

    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_FfiDef,
                             .flags       = flags,
                             .token_index = token_index,
                             .a           = ffi_info_index,
                         },
                         out_node);
}

// Preserve a type mistakenly used after ':=' as one syntax unit. Splitting
// '[20]u8' into an array literal and a statement changes the parser diagnostic.
// Keep genuine array literals followed by a new statement on the next line.
internal bool
cst_variable_initializer_is_array_type_syntax(const CstParseState* state)
{
    if (cst_current_token(state).kind != TK_LBracket) {
        return false;
    }
    u32 close_bracket = state->token_index + 1;
    if (!cst_skip_until_matching_rbracket(state, &close_bracket) ||
        cst_kind_at_stream_index(state, close_bracket) != TK_RBracket ||
        cst_token_has_newline_before(state, close_bracket + 1)) {
        return false;
    }
    u32 cursor = state->token_index;
    return cst_skip_type_tokens(state, &cursor);
}

internal bool
cst_parse_variable_payload(CstParseState* state, u32 token_index, u32* out_node)
{
    u32 type_node = CST_NO_VALUE;
    u32 value     = 0;

    if (!cst_consume(state, TK_Colon)) {
        return false;
    }

    if (cst_current_token(state).kind == TK_Equal) {
        cst_advance(state);
        if (cst_variable_initializer_is_array_type_syntax(state)) {
            return cst_parse_type(state, out_node);
        }
        return cst_parse_expr_bp(state, 0, out_node);
    }

    if (!cst_parse_type(state, &type_node)) {
        return false;
    }

    if (cst_current_token(state).kind == TK_Equal) {
        cst_advance(state);
        if (cst_current_token(state).kind == TK_undefined) {
            u32 undefined_token = state->token_index;
            cst_advance(state);
            return cst_emit_node(state,
                                 (CstNode){
                                     .kind        = CK_Undefined,
                                     .token_index = undefined_token,
                                     .a           = type_node,
                                 },
                                 out_node);
        }
        if (!cst_parse_expr_bp(state, 0, &value)) {
            return false;
        }
        return cst_emit_node(state,
                             (CstNode){
                                 .kind        = CK_AnnotatedValue,
                                 .token_index = token_index,
                                 .a           = type_node,
                                 .b           = value,
                             },
                             out_node);
    }

    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_ZeroInit,
                             .token_index = token_index,
                             .a           = type_node,
                         },
                         out_node);
}

//------------------------------------------------------------------------------
// Parse one top-level binding.

internal bool cst_parse_bind(CstParseState* state, u32* out_node)
{
    Token token = cst_current_token(state);
    if (token.kind != TK_Symbol) {
        return false;
    }

    u32 token_index   = state->token_index;
    u32 symbol_handle = cst_current_symbol_handle(state);
    u32 type_node     = CST_NO_VALUE;
    u32 value         = 0;
    if (symbol_handle == CST_NO_VALUE) {
        return false;
    }

    cst_advance(state);
    if (!cst_consume(state, TK_Colon)) {
        return false;
    }

    if (cst_current_token(state).kind == TK_Colon) {
        cst_advance(state);
    } else {
        if (!cst_parse_type(state, &type_node) ||
            !cst_consume(state, TK_Colon)) {
            return false;
        }
    }

    if (!cst_parse_value(state, &value)) {
        return false;
    }

    if (type_node != CST_NO_VALUE) {
        if (!cst_emit_node(state,
                           (CstNode){
                               .kind        = CK_AnnotatedValue,
                               .token_index = token_index,
                               .a           = type_node,
                               .b           = value,
                           },
                           &value)) {
            return false;
        }
    }

    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_Bind,
                             .token_index = token_index,
                             .a           = symbol_handle,
                             .b           = value,
                         },
                         out_node);
}

internal bool cst_parse_variable(CstParseState* state, u32* out_node)
{
    Token token = cst_current_token(state);
    if (token.kind != TK_Symbol) {
        return false;
    }

    u32 token_index   = state->token_index;
    u32 symbol_handle = cst_current_symbol_handle(state);
    u32 value         = 0;
    if (symbol_handle == CST_NO_VALUE) {
        return false;
    }

    cst_advance(state);
    if (!cst_parse_variable_payload(state, token_index, &value)) {
        return false;
    }

    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_Variable,
                             .token_index = token_index,
                             .a           = symbol_handle,
                             .b           = value,
                         },
                         out_node);
}

internal bool cst_parse_destructure(CstParseState* state, u32* out_node)
{
    u32     token_index = state->token_index;
    u32     pattern     = U32_MAX;
    u32     type_node   = CST_NO_VALUE;
    u32     value       = 0;
    CstKind kind        = CK_DestructureBind;

    if (!cst_parse_destructure_pattern(state, &pattern)) {
        return false;
    }

    if (cst_current_token(state).kind == TK_Equal) {
        kind = CK_DestructureAssign;
        cst_advance(state);
    } else if (!cst_consume(state, TK_Colon)) {
        return false;
    } else if (cst_current_token(state).kind == TK_Colon) {
        cst_advance(state);
    } else if (cst_current_token(state).kind == TK_Equal) {
        kind = CK_DestructureVariable;
        cst_advance(state);
    } else {
        kind = CK_DestructureVariable;
        if (!cst_parse_type(state, &type_node)) {
            return false;
        }
        if (cst_current_token(state).kind == TK_Colon) {
            kind = CK_DestructureBind;
            cst_advance(state);
        } else if (cst_current_token(state).kind == TK_Equal) {
            cst_advance(state);
        } else {
            return false;
        }
    }

    if (!cst_parse_expr_bp(state, 0, &value)) {
        return false;
    }

    if (type_node != CST_NO_VALUE) {
        if (!cst_emit_node(state,
                           (CstNode){
                               .kind        = CK_AnnotatedValue,
                               .token_index = token_index,
                               .a           = type_node,
                               .b           = value,
                           },
                           &value)) {
            return false;
        }
    }

    return cst_emit_node(state,
                         (CstNode){
                             .kind        = kind,
                             .token_index = token_index,
                             .a           = pattern,
                             .b           = value,
                         },
                         out_node);
}

internal bool cst_parse_use(CstParseState* state, u32* out_node, u8 flags)
{
    u32 token_index = state->token_index;
    cst_advance(state);

    if (cst_current_token(state).kind == TK_Symbol &&
        ((flags & CNF_Public) || cst_peek_kind_at(state, 1) == TK_Dot ||
         cst_peek_kind_at(state, 1) == TK_LBrace)) {
        u32 path_token_index = state->token_index;
        Array(u32) symbols   = NULL;
        if (!cst_parse_module_path_symbols(state, &symbols)) {
            array_free(symbols);
            return false;
        }

        if (cst_current_token(state).kind == TK_LBrace) {
            cst_advance(state);
            if (cst_current_token(state).kind == TK_RBrace) {
                array_free(symbols);
                return false;
            }
            bool ok = cst_parse_grouped_use_entries(
                state, token_index, flags, &symbols, out_node);
            array_free(symbols);
            if (ok && out_node != NULL) {
                *out_node = U32_MAX;
            }
            return ok;
        }

        bool ok = cst_emit_use_from_symbols(state,
                                            token_index,
                                            path_token_index,
                                            symbols,
                                            (u32)array_count(symbols),
                                            flags,
                                            out_node);
        array_free(symbols);
        return ok;
    }

    u32 module_node = 0;
    if (!cst_parse_expr_bp(state, 0, &module_node)) {
        return false;
    }

    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_Use,
                             .flags       = flags,
                             .token_index = token_index,
                             .a           = module_node,
                         },
                         out_node);
}

internal bool cst_parse_module_path_symbols(CstParseState* state,
                                            Array(u32) * out_symbols)
{
    if (cst_current_token(state).kind != TK_Symbol) {
        return false;
    }

    for (;;) {
        u32 symbol_handle = cst_current_symbol_handle(state);
        if (symbol_handle == CST_NO_VALUE) {
            return false;
        }
        array_push(*out_symbols, symbol_handle);
        cst_advance(state);
        if (cst_current_token(state).kind != TK_Dot) {
            break;
        }
        cst_advance(state);
        if (cst_current_token(state).kind != TK_Symbol) {
            return false;
        }
    }

    return true;
}

internal bool cst_emit_use_from_symbols(CstParseState* state,
                                        u32            use_token_index,
                                        u32            path_token_index,
                                        const u32*     symbols,
                                        u32            symbol_count,
                                        u8             flags,
                                        u32*           out_use_node)
{
    u32 first_symbol = (u32)array_count(state->cst.module_path_symbols);
    for (u32 i = 0; i < symbol_count; ++i) {
        array_push(state->cst.module_path_symbols, symbols[i]);
    }

    u32 module_path_index = (u32)array_count(state->cst.module_paths);
    array_push(state->cst.module_paths,
               (CstModulePath){
                   .first_symbol = first_symbol,
                   .symbol_count = symbol_count,
               });

    u32 module_node = 0;
    if (!cst_emit_node(state,
                       (CstNode){
                           .kind        = CK_ModRef,
                           .token_index = path_token_index,
                           .a           = module_path_index,
                       },
                       &module_node)) {
        return false;
    }

    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_Use,
                             .flags       = flags,
                             .token_index = use_token_index,
                             .a           = module_node,
                         },
                         out_use_node);
}

internal bool cst_parse_grouped_use_entries(CstParseState* state,
                                            u32            use_token_index,
                                            u8             flags,
                                            Array(u32) * prefix_symbols,
                                            u32* out_first_use_node)
{
    for (;;) {
        if (cst_current_token(state).kind != TK_Symbol) {
            return false;
        }

        u32   path_token_index = state->token_index;
        usize prefix_count     = array_count(*prefix_symbols);
        if (!cst_parse_module_path_symbols(state, prefix_symbols)) {
            return false;
        }

        if (cst_current_token(state).kind == TK_LBrace) {
            cst_advance(state);
            if (cst_current_token(state).kind == TK_RBrace) {
                return false;
            }
            if (!cst_parse_grouped_use_entries(state,
                                               use_token_index,
                                               flags,
                                               prefix_symbols,
                                               out_first_use_node)) {
                return false;
            }
        } else {
            u32 use_node = 0;
            if (!cst_emit_use_from_symbols(state,
                                           use_token_index,
                                           path_token_index,
                                           *prefix_symbols,
                                           (u32)array_count(*prefix_symbols),
                                           flags,
                                           &use_node)) {
                return false;
            }
            if (out_first_use_node != NULL) {
                array_push(state->cst.bindings, use_node);
            }
        }

        __array_count(*prefix_symbols) = prefix_count;

        if (cst_current_token(state).kind == TK_EOF) {
            return false;
        }
        if (cst_current_token(state).kind == TK_RBrace) {
            cst_advance(state);
            return true;
        }
    }
}

internal bool cst_parse_top_level_on(CstParseState* state, u32* out_node)
{
    u32 token_index = state->token_index;
    cst_advance(state);

    bool is_negated = false;
    if (cst_current_token(state).kind == TK_Bang) {
        is_negated = true;
        cst_advance(state);
    }

    if (cst_current_token(state).kind != TK_String) {
        return false;
    }
    u32 string_index = cst_current_string_index(state);
    if (string_index == CST_NO_VALUE) {
        return false;
    }
    cst_advance(state);

    if (cst_current_token(state).kind != TK_LBrace) {
        return false;
    }

    u32 top_on_node = 0;
    if (!cst_emit_node(state,
                       (CstNode){
                           .kind        = CK_TopOn,
                           .token_index = token_index,
                       },
                       &top_on_node)) {
        return false;
    }

    u32 block_node = 0;
    if (!cst_emit_node(state,
                       (CstNode){
                           .kind        = CK_Block,
                           .token_index = state->token_index,
                       },
                       &block_node)) {
        return false;
    }
    u32 first_item = (u32)array_count(state->cst.nodes);

    cst_advance(state);
    while (cst_current_token(state).kind != TK_RBrace) {
        bool previous_boundary          = state->allow_statement_boundary;
        state->allow_statement_boundary = true;
        bool ok                         = cst_parse_top_level_item(state, NULL);
        state->allow_statement_boundary = previous_boundary;
        if (!ok) {
            return false;
        }
    }
    cst_advance(state);

    u32 top_on_info_index = (u32)array_count(state->cst.top_ons);
    array_push(state->cst.top_ons,
               (CstTopOnInfo){
                   .string_index    = string_index,
                   .body_node_index = block_node,
                   .is_negated      = is_negated,
                   .is_assert       = false,
               });
    state->cst.nodes[top_on_node].a = top_on_info_index;
    state->cst.nodes[block_node].a  = first_item;
    state->cst.nodes[block_node].b  = (u32)array_count(state->cst.nodes);
    if (out_node) {
        *out_node = top_on_node;
    }
    return true;
}

internal bool cst_parse_block_on(CstParseState* state, u32* out_node)
{
    u32 token_index = state->token_index;
    cst_advance(state);

    bool is_negated = false;
    if (cst_current_token(state).kind == TK_Bang) {
        is_negated = true;
        cst_advance(state);
    }

    if (cst_current_token(state).kind != TK_String) {
        return false;
    }
    u32 string_index = cst_current_string_index(state);
    if (string_index == CST_NO_VALUE) {
        return false;
    }
    cst_advance(state);

    u32 on_node = 0;
    if (!cst_emit_node(state,
                       (CstNode){
                           .kind        = CK_TopOn,
                           .token_index = token_index,
                       },
                       &on_node)) {
        return false;
    }

    u32 body_node = 0;
    if (!cst_parse_nested_block(state, &body_node)) {
        return false;
    }

    u32 info_index = (u32)array_count(state->cst.top_ons);
    array_push(state->cst.top_ons,
               (CstTopOnInfo){
                   .string_index    = string_index,
                   .body_node_index = body_node,
                   .is_negated      = is_negated,
                   .is_assert       = false,
                   .is_statement    = true,
               });
    state->cst.nodes[on_node].a = info_index;
    if (out_node) {
        *out_node = on_node;
    }
    return true;
}

internal bool cst_parse_top_level_assert_on(CstParseState* state, u32* out_node)
{
    u32 token_index = state->token_index;
    cst_advance(state);

    if (cst_current_token(state).kind != TK_on) {
        return false;
    }
    cst_advance(state);

    bool is_negated = false;
    if (cst_current_token(state).kind == TK_Bang) {
        is_negated = true;
        cst_advance(state);
    }

    if (cst_current_token(state).kind != TK_String) {
        return false;
    }
    u32 string_index = cst_current_string_index(state);
    if (string_index == CST_NO_VALUE) {
        return false;
    }
    cst_advance(state);

    u32 top_on_node = 0;
    if (!cst_emit_node(state,
                       (CstNode){
                           .kind        = CK_TopOn,
                           .token_index = token_index,
                       },
                       &top_on_node)) {
        return false;
    }

    u32 block_node = 0;
    if (!cst_emit_node(state,
                       (CstNode){
                           .kind        = CK_Block,
                           .token_index = token_index,
                       },
                       &block_node)) {
        return false;
    }

    u32 top_on_info_index = (u32)array_count(state->cst.top_ons);
    array_push(state->cst.top_ons,
               (CstTopOnInfo){
                   .string_index    = string_index,
                   .body_node_index = block_node,
                   .is_negated      = is_negated,
                   .is_assert       = true,
               });

    state->cst.nodes[top_on_node].a = top_on_info_index;
    state->cst.nodes[block_node].a  = (u32)array_count(state->cst.nodes);
    state->cst.nodes[block_node].b  = (u32)array_count(state->cst.nodes);
    if (out_node) {
        *out_node = top_on_node;
    }
    return true;
}

internal bool cst_parse_impl(CstParseState* state, u32* out_node, u32 flags)
{
    u32 token_index = state->token_index;
    cst_advance(state);

    u32 generic_params_index = CST_NO_VALUE;
    if (cst_current_token(state).kind == TK_LBracket &&
        cst_peek_kind_at(state, 1) != TK_RBracket) {
        cst_advance(state);
        u32 first_symbol = (u32)array_count(state->cst.generic_param_symbols);
        u32 symbol_count = 0;
        if (cst_current_token(state).kind != TK_RBracket) {
            for (;;) {
                if (cst_current_token(state).kind != TK_Symbol) {
                    return false;
                }
                array_push(state->cst.generic_param_symbols,
                           cst_current_symbol_handle(state));
                symbol_count++;
                cst_advance(state);
                if (cst_current_token(state).kind != TK_Comma) {
                    break;
                }
                cst_advance(state);
            }
        }
        if (!cst_consume(state, TK_RBracket)) {
            return false;
        }
        generic_params_index = (u32)array_count(state->cst.generic_params);
        array_push(state->cst.generic_params,
                   (CstGenericParams){
                       .first_symbol = first_symbol,
                       .symbol_count = symbol_count,
                   });
    }

    u32 trait_type  = U32_MAX;
    u32 target_type = 0;
    if (!cst_parse_type(state, &target_type)) {
        return false;
    }
    if (cst_current_token(state).kind == TK_for) {
        trait_type = target_type;
        cst_advance(state);
        if (!cst_parse_type(state, &target_type)) {
            return false;
        }
    }
    u32 first_constraint = CST_NO_VALUE;
    u32 constraint_count = 0;
    if (!cst_parse_optional_where_constraints(
            state, &first_constraint, &constraint_count)) {
        return false;
    }
    if (!cst_consume(state, TK_LBrace)) {
        return false;
    }

    u32 impl_node = 0;
    if (!cst_emit_node(state,
                       (CstNode){
                           .kind        = CK_Impl,
                           .token_index = token_index,
                       },
                       &impl_node)) {
        return false;
    }

    u32 block_node = 0;
    if (!cst_emit_node(state,
                       (CstNode){
                           .kind        = CK_Block,
                           .token_index = state->token_index - 1,
                       },
                       &block_node)) {
        return false;
    }
    u32 first_item = (u32)array_count(state->cst.nodes);

    while (cst_current_token(state).kind != TK_RBrace) {
        bool previous_boundary          = state->allow_statement_boundary;
        state->allow_statement_boundary = true;
        bool ok                         = cst_parse_top_level_item(state, NULL);
        state->allow_statement_boundary = previous_boundary;
        if (!ok) {
            return false;
        }
    }
    cst_advance(state);

    u32 impl_index = (u32)array_count(state->cst.impls);
    array_push(state->cst.impls,
               (CstImplInfo){
                   .trait_type_node_index  = trait_type,
                   .target_type_node_index = target_type,
                   .body_node_index        = block_node,
                   .generic_params_index   = generic_params_index,
                   .first_constraint       = first_constraint,
                   .constraint_count       = constraint_count,
                   .flags                  = flags,
               });
    state->cst.nodes[impl_node].a  = impl_index;
    state->cst.nodes[block_node].a = first_item;
    state->cst.nodes[block_node].b = (u32)array_count(state->cst.nodes);
    if (out_node != NULL) {
        *out_node = impl_node;
    }
    return true;
}

internal bool cst_parse_trait(CstParseState* state, u32* out_node)
{
    u32 token_index       = state->token_index;
    u32 self_alias_symbol = U32_MAX;
    cst_advance(state);

    u32 generic_params_index = CST_NO_VALUE;
    if (cst_current_token(state).kind == TK_LBracket) {
        cst_advance(state);
        u32 first_symbol = (u32)array_count(state->cst.generic_param_symbols);
        u32 symbol_count = 0;
        if (cst_current_token(state).kind != TK_RBracket) {
            for (;;) {
                if (cst_current_token(state).kind != TK_Symbol) {
                    return false;
                }
                array_push(state->cst.generic_param_symbols,
                           cst_current_symbol_handle(state));
                symbol_count++;
                cst_advance(state);
                if (cst_current_token(state).kind != TK_Comma) {
                    break;
                }
                cst_advance(state);
            }
        }
        if (!cst_consume(state, TK_RBracket)) {
            return false;
        }
        generic_params_index = (u32)array_count(state->cst.generic_params);
        array_push(state->cst.generic_params,
                   (CstGenericParams){
                       .first_symbol = first_symbol,
                       .symbol_count = symbol_count,
                   });
    }

    if (cst_current_token(state).kind == TK_for) {
        cst_advance(state);
        if (cst_current_token(state).kind != TK_Symbol) {
            return false;
        }
        self_alias_symbol = cst_current_symbol_handle(state);
        if (self_alias_symbol == CST_NO_VALUE) {
            return false;
        }
        cst_advance(state);
    }

    if (!cst_consume(state, TK_LBrace)) {
        return false;
    }

    u32 trait_info_index = (u32)array_count(state->cst.trait_infos);
    array_push(state->cst.trait_infos,
               (CstTraitInfo){
                   .body_node_index      = U32_MAX,
                   .self_alias_symbol    = self_alias_symbol,
                   .generic_params_index = generic_params_index,
               });

    u32 trait_node = 0;
    if (!cst_emit_node(state,
                       (CstNode){
                           .kind        = CK_Trait,
                           .token_index = token_index,
                           .a           = trait_info_index,
                       },
                       &trait_node)) {
        return false;
    }

    u32 block_node = 0;
    if (!cst_emit_node(state,
                       (CstNode){
                           .kind        = CK_Block,
                           .token_index = state->token_index - 1,
                       },
                       &block_node)) {
        return false;
    }
    u32 first_item = (u32)array_count(state->cst.nodes);

    while (cst_current_token(state).kind != TK_RBrace) {
        if (cst_current_token(state).kind != TK_Symbol) {
            return false;
        }

        u32 member_token  = state->token_index;
        u32 member_symbol = cst_current_symbol_handle(state);
        if (member_symbol == CST_NO_VALUE) {
            return false;
        }
        cst_advance(state);
        if (!cst_consume(state, TK_Colon) || !cst_consume(state, TK_Colon)) {
            return false;
        }
        u32 value_node = 0;
        if (!cst_parse_type(state, &value_node)) {
            return false;
        }
        if (value_node >= array_count(state->cst.nodes) ||
            state->cst.nodes[value_node].kind != CK_TypeFn) {
            return false;
        }
        if (!cst_emit_node(state,
                           (CstNode){
                               .kind        = CK_Bind,
                               .token_index = member_token,
                               .a           = member_symbol,
                               .b           = value_node,
                           },
                           NULL)) {
            return false;
        }
    }
    cst_advance(state);

    state->cst.trait_infos[trait_info_index].body_node_index = block_node;
    state->cst.nodes[block_node].a                           = first_item;
    state->cst.nodes[block_node].b = (u32)array_count(state->cst.nodes);
    if (out_node != NULL) {
        *out_node = trait_node;
    }
    return true;
}

internal bool cst_parse_test_decl(CstParseState* state, u32* out_node)
{
    u32 token_index = state->token_index;
    cst_advance(state);

    u32 name_node = U32_MAX;
    if (cst_current_token(state).kind == TK_String) {
        if (!cst_parse_expr_bp(state, 0, &name_node)) {
            return false;
        }
    } else if (cst_current_token(state).kind != TK_LBrace) {
        return false;
    }

    u32 body_node = 0;
    if (!cst_parse_nested_block(state, &body_node)) {
        return false;
    }

    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_Test,
                             .token_index = token_index,
                             .a           = name_node,
                             .b           = body_node,
                         },
                         out_node);
}

internal bool cst_parse_pragma(CstParseState* state, u32* out_node)
{
    u32 token_index = state->token_index;
    cst_advance(state);

    if (cst_current_token(state).kind != TK_Symbol) {
        return false;
    }
    u32 symbol_handle = cst_current_symbol_handle(state);
    if (symbol_handle == CST_NO_VALUE) {
        return false;
    }
    cst_advance(state);

    u32 first_param = (u32)array_count(state->cst.pragma_params);
    u32 param_count = 0;
    if (cst_current_token(state).kind == TK_LParen) {
        cst_advance(state);
        if (cst_current_token(state).kind != TK_RParen) {
            for (;;) {
                CstPragmaParam param = {.token_index = state->token_index};
                switch (cst_current_token(state).kind) {
                case TK_Integer:
                    param.kind        = CPPK_Integer;
                    param.value_index = cst_current_integer_index(state);
                    break;
                case TK_Float:
                    param.kind        = CPPK_Float;
                    param.value_index = cst_current_float_index(state);
                    break;
                case TK_String:
                    param.kind        = CPPK_String;
                    param.value_index = cst_current_string_index(state);
                    break;
                case TK_yes:
                case TK_no:
                    param.kind       = CPPK_Bool;
                    param.bool_value = cst_current_token(state).kind == TK_yes;
                    break;
                default:
                    return false;
                }
                array_push(state->cst.pragma_params, param);
                ++param_count;
                cst_advance(state);

                if (cst_current_token(state).kind == TK_Comma) {
                    cst_advance(state);
                    continue;
                }
                break;
            }
        }
        if (!cst_consume(state, TK_RParen)) {
            return false;
        }
    }

    u32 pragma_index = (u32)array_count(state->cst.pragmas);
    array_push(state->cst.pragmas,
               (CstPragmaInfo){
                   .symbol_handle = symbol_handle,
                   .first_param   = first_param,
                   .param_count   = param_count,
               });
    return cst_emit_node(state,
                         (CstNode){
                             .kind        = CK_Pragma,
                             .token_index = token_index,
                             .a           = pragma_index,
                         },
                         out_node);
}

internal bool cst_parse_top_level_item(CstParseState* state, u32* out_node)
{
    if (cst_current_symbol_is_cstr(state, "build") &&
        cst_peek_kind_at(state, 1) == TK_LBrace) {
        u32 first = state->token_index;
        cst_advance(state);
        cst_advance(state);
        u32 depth = 1;
        while (depth) {
            TokenKind kind = cst_current_token(state).kind;
            if (kind == TK_RBrace) {
                --depth;
                cst_advance(state);
            } else if (kind == TK_on) {
                cst_advance(state);
                if (cst_current_token(state).kind == TK_Bang) {
                    cst_advance(state);
                }
                if (!cst_consume(state, TK_String) ||
                    !cst_consume(state, TK_LBrace)) {
                    return false;
                }
                ++depth;
            } else {
                if (!cst_consume(state, TK_Symbol) ||
                    !cst_consume(state, TK_Colon)) {
                    return false;
                }
                Token value       = cst_current_token(state);
                bool  environment = value.kind == TK_Dollar;
                if (!environment && value.kind != TK_String &&
                    value.kind != TK_Symbol && value.kind != TK_yes &&
                    value.kind != TK_no) {
                    return false;
                }
                usize end = lex_token_end_offset(state->lexer, &value);
                cst_advance(state);
                if (environment) {
                    if (cst_current_token(state).kind != TK_Symbol ||
                        cst_current_token(state).offset != end) {
                        return false;
                    }
                    while (cst_current_token(state).offset == end &&
                           cst_current_token(state).kind != TK_RBrace &&
                           cst_current_token(state).kind != TK_EOF) {
                        Token part = cst_current_token(state);
                        end        = lex_token_end_offset(state->lexer, &part);
                        cst_advance(state);
                    }
                }
            }
        }
        return cst_emit_node(state,
                             (CstNode){.kind        = CK_Build,
                                       .token_index = first,
                                       .a           = first,
                                       .b           = state->token_index},
                             out_node);
    }

    bool is_public = false;
    if (cst_current_token(state).kind == TK_pub) {
        is_public = true;
        cst_advance(state);
    }

    if (cst_current_token(state).kind == TK_ffi ||
        cst_current_token(state).kind == TK_intrinsic) {
        return cst_parse_ffi_def(
            state, out_node, true, is_public ? CNF_Public : CNF_None);
    }

    if (cst_current_token(state).kind == TK_use) {
        return cst_parse_use(state, out_node, is_public ? CNF_Public : 0);
    }

    if (cst_current_token(state).kind == TK_on) {
        if (is_public) {
            return false;
        }
        return cst_parse_top_level_on(state, out_node);
    }

    if (cst_current_token(state).kind == TK_assert) {
        if (is_public) {
            return false;
        }
        return cst_parse_top_level_assert_on(state, out_node);
    }

    if (cst_current_token(state).kind == TK_pragma) {
        return !is_public && cst_parse_pragma(state, out_node);
    }

    if (cst_current_token(state).kind == TK_impl) {
        return cst_parse_impl(state, out_node, is_public ? CNF_Public : 0);
    }

    if (cst_current_symbol_is_cstr(state, "test") &&
        cst_peek_kind_at(state, 1) != TK_Colon) {
        if (is_public) {
            return false;
        }
        return cst_parse_test_decl(state, out_node);
    }

    if (!cst_starts_binding(state)) {
        return false;
    }

    if (cst_starts_variable(state) && !cst_starts_annotated_bind(state)) {
        u32 variable_node = 0;
        if (!cst_parse_variable(state, &variable_node)) {
            return false;
        }
        if (is_public) {
            state->cst.nodes[variable_node].flags |= CNF_Public;
        }
        if (out_node != NULL) {
            *out_node = variable_node;
        }
        return true;
    }

    u32 bind_node = 0;
    if (!cst_parse_bind(state, &bind_node)) {
        return false;
    }
    if (is_public) {
        state->cst.nodes[bind_node].flags |= CNF_Public;
    }
    if (out_node != NULL) {
        *out_node = bind_node;
    }
    return true;
}

//------------------------------------------------------------------------------
// Build parallel token-value tables so the parser can use direct token-index
// access without re-running lexer-side counters during recursive parsing.

internal void cst_build_token_value_tables(CstParseState* state)
{
    u32 integer_index = 0;
    u32 float_index   = 0;
    u32 string_index  = 0;
    u32 symbol_index  = 0;

    for (u32 i = 0; i < array_count(state->lexer->tokens); ++i) {
        Token token = state->lexer->tokens[i];

        switch (token.kind) {
        case TK_Integer:
            array_push(state->token_integer_indices, integer_index++);
            array_push(state->token_float_indices, CST_NO_VALUE);
            array_push(state->token_string_indices, CST_NO_VALUE);
            array_push(state->token_symbol_handles, CST_NO_VALUE);
            break;
        case TK_Float:
            array_push(state->token_integer_indices, CST_NO_VALUE);
            array_push(state->token_float_indices, float_index++);
            array_push(state->token_string_indices, CST_NO_VALUE);
            array_push(state->token_symbol_handles, CST_NO_VALUE);
            break;

        case TK_String:
        case TK_CString:
            array_push(state->token_integer_indices, CST_NO_VALUE);
            array_push(state->token_float_indices, CST_NO_VALUE);
            array_push(state->token_string_indices, string_index++);
            array_push(state->token_symbol_handles, CST_NO_VALUE);
            break;

        case TK_StringContinuationStart:
            array_push(state->token_integer_indices, CST_NO_VALUE);
            array_push(state->token_float_indices, CST_NO_VALUE);
            array_push(state->token_string_indices, CST_NO_VALUE);
            array_push(state->token_symbol_handles, CST_NO_VALUE);
            break;

        case TK_Symbol:
            array_push(state->token_integer_indices, CST_NO_VALUE);
            array_push(state->token_float_indices, CST_NO_VALUE);
            array_push(state->token_string_indices, CST_NO_VALUE);
            array_push(state->token_symbol_handles,
                       state->lexer->symbol_handles[symbol_index++]);
            break;

        default:
            array_push(state->token_integer_indices, CST_NO_VALUE);
            array_push(state->token_float_indices, CST_NO_VALUE);
            array_push(state->token_string_indices, CST_NO_VALUE);
            array_push(state->token_symbol_handles, CST_NO_VALUE);
            break;
        }
    }
}

//------------------------------------------------------------------------------
// Parse a compact CST for the current Nerd surface grammar.

// Reuse type parsing for token formatting of malformed source. A failed
// declaration can still have a valid signature or annotation; resume after
// failures so later type contexts are recorded too.
void cst_mark_result_type_tokens(const Lexer* lexer, bool* out_tokens)
{
    CstParseState state = {.lexer = lexer, .result_type_tokens = out_tokens};
    cst_build_token_value_tables(&state);
    while (state.token_index < array_count(lexer->tokens)) {
        u32 before  = state.token_index;
        u32 ignored = U32_MAX;
        cst_parse_top_level_item(&state, &ignored);
        if (state.token_index == before) {
            cst_advance(&state);
        }
    }
    cst_done(&state.cst);
    array_free(state.pending_plex_fields);
    array_free(state.token_integer_indices);
    array_free(state.token_float_indices);
    array_free(state.token_string_indices);
    array_free(state.token_symbol_handles);
}

bool cst_parse(const Lexer* lexer, Cst* out_cst)
{
    CstParseState state = {.lexer = lexer};
    cst_build_token_value_tables(&state);

    while (state.token_index < array_count(lexer->tokens)) {
        u32 item_index = U32_MAX;
        if (!cst_parse_top_level_item(&state, &item_index)) {
            cst_done(&state.cst);
            array_free(state.pending_plex_fields);
            array_free(state.token_integer_indices);
            array_free(state.token_float_indices);
            array_free(state.token_string_indices);
            array_free(state.token_symbol_handles);
            return false;
        }
        if (item_index != U32_MAX) {
            array_push(state.cst.bindings, item_index);
        }
    }

    for (u32 i = 0; i < array_count(lexer->integers); ++i) {
        array_push(state.cst.integers, lexer->integers[i]);
    }
    for (u32 i = 0; i < array_count(lexer->floats); ++i) {
        array_push(state.cst.floats, lexer->floats[i]);
    }

    array_free(state.pending_plex_fields);
    array_free(state.token_integer_indices);
    array_free(state.token_float_indices);
    array_free(state.token_string_indices);
    array_free(state.token_symbol_handles);
    *out_cst = state.cst;
    return true;
}

//------------------------------------------------------------------------------
// Release CST storage.

void cst_done(Cst* cst)
{
    array_free(cst->nodes);
    array_free(cst->generic_params);
    array_free(cst->generic_param_symbols);
    array_free(cst->where_constraints);
    array_free(cst->integers);
    array_free(cst->floats);
    array_free(cst->bindings);
    array_free(cst->params);
    array_free(cst->fn_signatures);
    array_free(cst->ffi_infos);
    array_free(cst->ffi_block_infos);
    array_free(cst->module_paths);
    array_free(cst->module_path_symbols);
    array_free(cst->call_args);
    array_free(cst->tuple_items);
    array_free(cst->calls);
    array_free(cst->casts);
    array_free(cst->type_applications);
    array_free(cst->slices);
    array_free(cst->plex_fields);
    array_free(cst->plex_bit_fields);
    array_free(cst->plex_types);
    array_free(cst->enum_variants);
    array_free(cst->enum_types);
    array_free(cst->trait_infos);
    array_free(cst->plex_literal_fields);
    array_free(cst->plex_literals);
    array_free(cst->patterns);
    array_free(cst->pattern_items);
    array_free(cst->pattern_fields);
    array_free(cst->enum_patterns);
    array_free(cst->on_branches);
    array_free(cst->ons);
    array_free(cst->top_ons);
    array_free(cst->pragma_params);
    array_free(cst->pragmas);
    array_free(cst->impls);
    array_free(cst->for_items);
    array_free(cst->fors);
    *cst = (Cst){0};
}

//------------------------------------------------------------------------------
// Return the literal integer payload for one CST node.

u64 cst_get_integer(const Cst* cst, const CstNode* node)
{
    ASSERT(node->kind == CK_IntegerLiteral,
           "Expected integer literal CST node");
    ASSERT(node->a < array_count(cst->integers), "Integer index out of bounds");
    return cst->integers[node->a];
}

f64 cst_get_float(const Cst* cst, const CstNode* node)
{
    ASSERT(node->kind == CK_FloatLiteral, "Expected float literal CST node");
    ASSERT(node->a < array_count(cst->floats), "Float index out of bounds");
    return cst->floats[node->a];
}

//------------------------------------------------------------------------------
// Return the symbol handle payload for one CST node.

u32 cst_get_symbol(const CstNode* node)
{
    ASSERT(node->kind == CK_SymbolRef || node->kind == CK_MacroRef ||
               node->kind == CK_Bind || node->kind == CK_Variable,
           "Expected symbol-bearing CST node");
    return node->a;
}

bool cst_node_is_binding_like(const CstNode* node)
{
    return node->kind == CK_Bind || node->kind == CK_Variable;
}

bool cst_node_is_block_statement(const CstNode* node)
{
    return node->kind == CK_Block || node->kind == CK_Statement ||
           node->kind == CK_Return || cst_node_is_binding_like(node) ||
           node->kind == CK_For || node->kind == CK_Defer ||
           node->kind == CK_Assert || node->kind == CK_Break ||
           node->kind == CK_BreakOn || node->kind == CK_Continue ||
           node->kind == CK_DestructureBind ||
           node->kind == CK_DestructureVariable ||
           node->kind == CK_DestructureAssign || node->kind == CK_Assign ||
           node->kind == CK_Use || node->kind == CK_FfiDef ||
           node->kind == CK_FfiBlock || node->kind == CK_TopOn ||
           node->kind == CK_Pragma || node->kind == CK_Build ||
           node->kind == CK_Test || node->kind == CK_Impl;
}

u32 cst_block_statement_end_exclusive(const Cst* cst, u32 node_index)
{
    const CstNode* node = &cst->nodes[node_index];
    if (node->kind == CK_Block) {
        return node->b;
    }
    if (node->kind == CK_For) {
        const CstForInfo* for_info = &cst->fors[node->a];
        return for_info->else_block_index == U32_MAX
                   ? cst->nodes[node->b].b
                   : cst->nodes[for_info->else_block_index].b;
    }
    if (node->kind == CK_TopOn) {
        return cst->nodes[cst->top_ons[node->a].body_node_index].b;
    }
    if (node->kind == CK_Impl) {
        u32 end = cst->nodes[cst->impls[node->a].body_node_index].b;
        return end > node_index + 1 ? end : node_index + 1;
    }
    if (node->kind == CK_Test) {
        u32 end = cst->nodes[node->b].b;
        return end > node_index + 1 ? end : node_index + 1;
    }
    if (node->kind == CK_Defer) {
        u32 end = cst_block_statement_end_exclusive(cst, node->a);
        return end > node_index + 1 ? end : node_index + 1;
    }
    if (cst_node_is_binding_like(node) || node->kind == CK_DestructureBind ||
        node->kind == CK_DestructureVariable ||
        node->kind == CK_DestructureAssign || node->kind == CK_Statement ||
        node->kind == CK_Use || node->kind == CK_Pragma) {
        if (node->kind == CK_Pragma) {
            return node_index + 1;
        }
        u32 child_index = node->kind == CK_Statement ? node->a : node->b;
        if (node->kind == CK_Use) {
            child_index = node->a;
        }
        if (child_index >= array_count(cst->nodes)) {
            return node_index + 1;
        }
        const CstNode* child = &cst->nodes[child_index];
        if (child->kind == CK_For || child->kind == CK_Block) {
            u32 end = cst_block_statement_end_exclusive(cst, child_index);
            return end > node_index + 1 ? end : node_index + 1;
        }
    }
    return node_index + 1;
}

//------------------------------------------------------------------------------
