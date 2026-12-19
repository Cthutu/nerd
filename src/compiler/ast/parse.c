//------------------------------------------------------------------------------
// Parsing implementation
//
// Copyright (C)2026 Matt Davies, all rights reserved
//------------------------------------------------------------------------------

#include <compiler/ast/parse_internal.h>

TokenKind ast_peek_kind_at(const AstParseState* state, u32 lookahead)
{
    u32 index = state->token.token_index + 1 + lookahead;
    if (index >= array_count(state->lexer->tokens)) {
        return TK_EOF;
    }
    return state->lexer->tokens[index].kind;
}

internal TokenKind ast_cursor_kind(const AstParseState* state)
{
    if (state->token_index >= array_count(state->lexer->tokens)) {
        return TK_EOF;
    }
    return state->lexer->tokens[state->token_index].kind;
}

internal bool ast_cursor_starts_binding_operator(const AstParseState* state)
{
    return ast_cursor_kind(state) == TK_Colon &&
           ast_peek_kind_at(state, 0) == TK_Equal;
}

internal bool ast_compound_assignment_binary_kind(TokenKind op, AstKind* out)
{
    switch (op) {
    case TK_PlusEqual:
        *out = AK_IntegerPlus;
        return true;
    case TK_MinusEqual:
        *out = AK_IntegerMinus;
        return true;
    case TK_StarEqual:
        *out = AK_IntegerMultiply;
        return true;
    case TK_SlashEqual:
        *out = AK_IntegerDivide;
        return true;
    case TK_PercentEqual:
        *out = AK_IntegerModulo;
        return true;
    case TK_AmpEqual:
        *out = AK_BitwiseAnd;
        return true;
    case TK_TildeEqual:
        *out = AK_BitwiseXor;
        return true;
    case TK_PipeEqual:
        *out = AK_BitwiseOr;
        return true;
    case TK_ShiftLeftEqual:
        *out = AK_ShiftLeft;
        return true;
    case TK_ShiftRightEqual:
        *out = AK_ShiftRight;
        return true;
    case TK_AmpAmpEqual:
        *out = AK_LogicalAnd;
        return true;
    case TK_PipePipeEqual:
        *out = AK_LogicalOr;
        return true;
    default:
        return false;
    }
}

internal bool ast_node_can_be_assignment_target(const AstParseState* state,
                                                u32                  node_index)
{
    const AstNode* node = &state->nodes[node_index];
    switch (node->kind) {
    case AK_SymbolRef:
    case AK_TupleField:
    case AK_Field:
    case AK_Deref:
    case AK_Index:
        return true;
    case AK_Expression:
        return ast_node_can_be_assignment_target(state, node->a);
    default:
        return false;
    }
}

internal bool ast_symbol_starts_variable(const AstParseState* state)
{
    return state->token.kind == TK_Symbol &&
           ast_peek_kind_at(state, 0) == TK_Colon &&
           ast_peek_kind_at(state, 1) != TK_Colon;
}

internal TokenKind ast_kind_at_stream_index(const AstParseState* state,
                                            u32                  index)
{
    if (index >= array_count(state->lexer->tokens)) {
        return TK_EOF;
    }
    return state->lexer->tokens[index].kind;
}

internal bool ast_tokens_cross_line_break(const AstParseState* state,
                                          u32                  previous_token,
                                          u32                  current_token);

internal bool ast_skip_balanced_tokens(const AstParseState* state,
                                       u32*                 io_index,
                                       TokenKind            open_kind,
                                       TokenKind            close_kind)
{
    if (ast_kind_at_stream_index(state, *io_index) != open_kind) {
        return false;
    }
    u32 depth = 0;
    while (*io_index < array_count(state->lexer->tokens)) {
        TokenKind kind = ast_kind_at_stream_index(state, *io_index);
        if (kind == open_kind) {
            depth++;
        } else if (kind == close_kind) {
            depth--;
            if (depth == 0) {
                (*io_index)++;
                return true;
            }
        } else if (kind == TK_EOF) {
            return false;
        }
        (*io_index)++;
    }
    return false;
}

internal bool ast_skip_until_matching_rbracket(const AstParseState* state,
                                               u32*                 io_index)
{
    u32 paren_depth   = 0;
    u32 bracket_depth = 0;
    u32 brace_depth   = 0;

    while (*io_index < array_count(state->lexer->tokens)) {
        TokenKind kind = ast_kind_at_stream_index(state, *io_index);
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

internal bool ast_skip_enum_value_tokens(const AstParseState* state,
                                         u32*                 io_index)
{
    u32 start_index   = *io_index;
    u32 paren_depth   = 0;
    u32 bracket_depth = 0;
    u32 brace_depth   = 0;

    while (*io_index < array_count(state->lexer->tokens)) {
        TokenKind kind = ast_kind_at_stream_index(state, *io_index);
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
            ast_tokens_cross_line_break(state, *io_index - 1, *io_index)) {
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

internal u32 ast_symbol_handle_at(const AstParseState* state, u32 token_index)
{
    u32 symbol_index = 0;
    for (u32 i = 0; i < token_index; ++i) {
        if (state->lexer->tokens[i].kind == TK_Symbol) {
            symbol_index++;
        }
    }
    ASSERT(symbol_index < array_count(state->lexer->symbol_handles),
           "Symbol token missing symbol handle");
    return state->lexer->symbol_handles[symbol_index];
}

internal ErrorSpan ast_span_for_token_index(const AstParseState* state,
                                            u32                  token_index)
{
    Token token = state->lexer->tokens[token_index];
    return (ErrorSpan){
        .start = token.offset,
        .end   = lex_token_end_offset(state->lexer, &token),
    };
}

internal bool
ast_symbol_starts_bare_tuple_destructure(const AstParseState* state,
                                         ErrorSpan*           out_span)
{
    if (state->token.kind != TK_Symbol ||
        ast_peek_kind_at(state, 0) != TK_Comma) {
        return false;
    }

    u32 cursor     = state->token.token_index;
    u32 last_value = cursor;
    for (;;) {
        if (ast_kind_at_stream_index(state, cursor) != TK_Symbol) {
            return false;
        }

        last_value = cursor;
        cursor++;

        TokenKind kind = ast_kind_at_stream_index(state, cursor);
        if (kind == TK_Comma) {
            cursor++;
            continue;
        }

        if (kind == TK_Colon || kind == TK_Equal) {
            ErrorSpan start =
                ast_span_for_token_index(state, state->token.token_index);
            ErrorSpan end = ast_span_for_token_index(state, last_value);
            *out_span     = (ErrorSpan){.start = start.start, .end = end.end};
            return true;
        }

        return false;
    }
}

internal void ast_sync_value_indices(AstParseState* state, u32 token_index)
{
    state->integer_index = 0;
    state->float_index   = 0;
    state->string_index  = 0;
    state->symbol_index  = 0;
    for (u32 i = 0; i < token_index; ++i) {
        switch (state->lexer->tokens[i].kind) {
        case TK_Integer:
            state->integer_index++;
            break;
        case TK_Float:
            state->float_index++;
            break;
        case TK_String:
        case TK_CString:
            state->string_index++;
            break;
        case TK_Symbol:
            state->symbol_index++;
            break;
        default:
            break;
        }
    }
}

internal bool ast_skip_type_tokens(const AstParseState* state, u32* io_index)
{
    TokenKind kind = ast_kind_at_stream_index(state, *io_index);
    if (kind == TK_Symbol) {
        (*io_index)++;
        while (ast_kind_at_stream_index(state, *io_index) == TK_Dot) {
            (*io_index)++;
            if (ast_kind_at_stream_index(state, *io_index) != TK_Symbol) {
                return false;
            }
            (*io_index)++;
        }
        while (ast_kind_at_stream_index(state, *io_index) == TK_LBracket) {
            (*io_index)++;
            if (ast_kind_at_stream_index(state, *io_index) == TK_RBracket) {
                return false;
            }
            for (;;) {
                if (!ast_skip_type_tokens(state, io_index)) {
                    return false;
                }
                if (ast_kind_at_stream_index(state, *io_index) != TK_Comma) {
                    break;
                }
                (*io_index)++;
                if (ast_kind_at_stream_index(state, *io_index) == TK_RBracket) {
                    return false;
                }
            }
            if (ast_kind_at_stream_index(state, *io_index) != TK_RBracket) {
                return false;
            }
            (*io_index)++;
        }
        return true;
    }
    if (kind == TK_Caret) {
        (*io_index)++;
        return ast_skip_type_tokens(state, io_index);
    }
    if (kind == TK_plex || kind == TK_union) {
        (*io_index)++;
        if (ast_kind_at_stream_index(state, *io_index) == TK_LBracket) {
            (*io_index)++;
            if (ast_kind_at_stream_index(state, *io_index) != TK_RBracket &&
                !ast_skip_until_matching_rbracket(state, io_index)) {
                return false;
            }
            if (ast_kind_at_stream_index(state, *io_index) != TK_RBracket) {
                return false;
            }
            (*io_index)++;
        }
        while (kind == TK_plex &&
               ast_kind_at_stream_index(state, *io_index) == TK_Hash) {
            (*io_index)++;
            if (ast_kind_at_stream_index(state, *io_index) != TK_Symbol) {
                return false;
            }
            (*io_index)++;
        }
        if (ast_kind_at_stream_index(state, *io_index) != TK_LBrace) {
            return false;
        }
        (*io_index)++;
        while (ast_kind_at_stream_index(state, *io_index) != TK_RBrace) {
            if (ast_kind_at_stream_index(state, *io_index) == TK_plex ||
                ast_kind_at_stream_index(state, *io_index) == TK_union) {
                if (!ast_skip_type_tokens(state, io_index)) {
                    return false;
                }
                continue;
            }
            if (kind == TK_plex &&
                ast_kind_at_stream_index(state, *io_index) == TK_use) {
                (*io_index)++;
                if (!ast_skip_type_tokens(state, io_index)) {
                    return false;
                }
                continue;
            }
            if (ast_kind_at_stream_index(state, *io_index) == TK_EOF ||
                ast_kind_at_stream_index(state, *io_index) != TK_Symbol) {
                return false;
            }
            (*io_index)++;
            if (!ast_skip_type_tokens(state, io_index)) {
                return false;
            }
        }
        (*io_index)++;
        return true;
    }
    if (kind == TK_enum) {
        (*io_index)++;
        if (ast_kind_at_stream_index(state, *io_index) == TK_LBracket) {
            (*io_index)++;
            if (ast_kind_at_stream_index(state, *io_index) != TK_RBracket &&
                !ast_skip_until_matching_rbracket(state, io_index)) {
                return false;
            }
            if (ast_kind_at_stream_index(state, *io_index) != TK_RBracket) {
                return false;
            }
            (*io_index)++;
        }
        if (ast_kind_at_stream_index(state, *io_index) != TK_LBrace) {
            return false;
        }
        (*io_index)++;
        while (ast_kind_at_stream_index(state, *io_index) != TK_RBrace) {
            if (ast_kind_at_stream_index(state, *io_index) != TK_Symbol) {
                return false;
            }
            (*io_index)++;
            if (ast_kind_at_stream_index(state, *io_index) == TK_LParen) {
                (*io_index)++;
                if (ast_kind_at_stream_index(state, *io_index) != TK_RParen) {
                    for (;;) {
                        if (!ast_skip_type_tokens(state, io_index)) {
                            return false;
                        }
                        if (ast_kind_at_stream_index(state, *io_index) !=
                            TK_Comma) {
                            break;
                        }
                        (*io_index)++;
                    }
                }
                if (ast_kind_at_stream_index(state, *io_index) != TK_RParen) {
                    return false;
                }
                (*io_index)++;
            }
            if (ast_kind_at_stream_index(state, *io_index) == TK_Equal) {
                (*io_index)++;
                if (!ast_skip_enum_value_tokens(state, io_index)) {
                    return false;
                }
            }
            if (ast_kind_at_stream_index(state, *io_index) == TK_Comma) {
                (*io_index)++;
                if (ast_kind_at_stream_index(state, *io_index) == TK_RBrace) {
                    break;
                }
            }
        }
        (*io_index)++;
        return true;
    }
    if (kind == TK_LBracket) {
        (*io_index)++;
        if (ast_kind_at_stream_index(state, *io_index) != TK_RBracket &&
            !ast_skip_until_matching_rbracket(state, io_index)) {
            return false;
        }
        if (ast_kind_at_stream_index(state, *io_index) != TK_RBracket) {
            return false;
        }
        (*io_index)++;
        return ast_skip_type_tokens(state, io_index);
    }
    if (kind == TK_LParen) {
        (*io_index)++;
        if (!ast_skip_type_tokens(state, io_index)) {
            return false;
        }
        if (ast_kind_at_stream_index(state, *io_index) == TK_Comma) {
            while (ast_kind_at_stream_index(state, *io_index) == TK_Comma) {
                (*io_index)++;
                if (ast_kind_at_stream_index(state, *io_index) == TK_RParen) {
                    break;
                }
                if (!ast_skip_type_tokens(state, io_index)) {
                    return false;
                }
            }
        }
        if (ast_kind_at_stream_index(state, *io_index) != TK_RParen) {
            return false;
        }
        (*io_index)++;
        return true;
    }
    if (kind != TK_fn) {
        return false;
    }

    (*io_index)++;
    if (ast_kind_at_stream_index(state, *io_index) == TK_LBracket) {
        (*io_index)++;
        if (ast_kind_at_stream_index(state, *io_index) != TK_RBracket &&
            !ast_skip_until_matching_rbracket(state, io_index)) {
            return false;
        }
        if (ast_kind_at_stream_index(state, *io_index) != TK_RBracket) {
            return false;
        }
        (*io_index)++;
    }
    if (ast_kind_at_stream_index(state, *io_index) != TK_LParen) {
        return false;
    }
    (*io_index)++;
    if (ast_kind_at_stream_index(state, *io_index) != TK_RParen) {
        for (;;) {
            if (ast_kind_at_stream_index(state, *io_index) == TK_Symbol &&
                ast_kind_at_stream_index(state, *io_index + 1) == TK_Colon) {
                (*io_index) += 2;
            }
            if (!ast_skip_type_tokens(state, io_index)) {
                return false;
            }
            if (ast_kind_at_stream_index(state, *io_index) == TK_Comma) {
                (*io_index)++;
                continue;
            }
            break;
        }
        if (ast_kind_at_stream_index(state, *io_index) != TK_RParen) {
            return false;
        }
    }
    (*io_index)++;
    if (ast_kind_at_stream_index(state, *io_index) == TK_ThinArrow) {
        (*io_index)++;
        if (!ast_skip_type_tokens(state, io_index)) {
            return false;
        }
    }

    if (ast_kind_at_stream_index(state, *io_index) == TK_where) {
        (*io_index)++;
        for (;;) {
            if (ast_kind_at_stream_index(state, *io_index) != TK_Symbol) {
                return false;
            }
            (*io_index)++;
            if (ast_kind_at_stream_index(state, *io_index) != TK_Colon) {
                return false;
            }
            (*io_index)++;
            if (!ast_skip_type_tokens(state, io_index)) {
                return false;
            }
            if (ast_kind_at_stream_index(state, *io_index) != TK_Comma) {
                break;
            }
            (*io_index)++;
        }
    }
    return true;
}

bool ast_token_starts_type_syntax(const AstParseState* state, u32 token_index)
{
    return ast_skip_type_tokens(state, &token_index);
}

internal bool ast_tokens_cross_line_break(const AstParseState* state,
                                          u32                  previous_token,
                                          u32                  next_token)
{
    if (previous_token >= array_count(state->lexer->tokens) ||
        next_token >= array_count(state->lexer->tokens)) {
        return false;
    }

    const Token* previous = &state->lexer->tokens[previous_token];
    const Token* next     = &state->lexer->tokens[next_token];
    usize        start    = lex_token_end_offset(state->lexer, previous);
    usize        end      = next->offset;
    if (start > end || end > state->lexer->source.source.count) {
        return false;
    }

    const u8* source = state->lexer->source.source.data;
    for (usize i = start; i < end; ++i) {
        if (source[i] == '\n' || source[i] == '\r') {
            return true;
        }
    }
    return false;
}

internal bool
ast_remaining_bind_value_is_type_syntax(const AstParseState* state)
{
    if (state->token.kind == TK_Symbol) {
        u32 cursor = state->token.token_index + 1;
        if (ast_kind_at_stream_index(state, cursor) == TK_LBracket) {
            cursor++;
            if (ast_kind_at_stream_index(state, cursor) != TK_RBracket &&
                !ast_skip_until_matching_rbracket(state, &cursor)) {
                return true;
            }
            if (ast_kind_at_stream_index(state, cursor) == TK_RBracket) {
                cursor++;
            }
        }
        if (ast_kind_at_stream_index(state, cursor) == TK_LBrace) {
            return false;
        }
    }

    u32 token_index = state->token.token_index;
    if (!ast_skip_type_tokens(state, &token_index)) {
        return false;
    }

    TokenKind next_kind = ast_kind_at_stream_index(state, token_index);
    if (next_kind == TK_LBrace) {
        return false;
    }
    if (next_kind == TK_RBrace) {
        for (u32 i = state->token.token_index; i < token_index; ++i) {
            if (ast_kind_at_stream_index(state, i) == TK_LBrace) {
                return true;
            }
        }
        return false;
    }

    if (next_kind == TK_EOF ||
        (next_kind == TK_Symbol &&
         ast_kind_at_stream_index(state, token_index + 1) == TK_Colon)) {
        return true;
    }

    if (token_index == 0) {
        return false;
    }

    return ast_tokens_cross_line_break(state, token_index - 1, token_index);
}

internal bool
ast_variable_initializer_is_array_type_syntax(const AstParseState* state)
{
    if (state->token.kind != TK_LBracket) {
        return false;
    }

    u32 close_bracket = state->token.token_index + 1;
    if (!ast_skip_until_matching_rbracket(state, &close_bracket) ||
        ast_kind_at_stream_index(state, close_bracket) != TK_RBracket) {
        return false;
    }

    u32 element_type = close_bracket + 1;
    if (ast_tokens_cross_line_break(state, close_bracket, element_type)) {
        return false;
    }

    u32 token_index = state->token.token_index;
    return ast_skip_type_tokens(state, &token_index);
}

internal bool ast_symbol_starts_bind(const AstParseState* state)
{
    if (state->token.kind != TK_Symbol ||
        ast_peek_kind_at(state, 0) != TK_Colon) {
        return false;
    }
    if (ast_peek_kind_at(state, 1) == TK_Colon) {
        return true;
    }

    u32 type_index = state->token.token_index + 2;
    if (!ast_skip_type_tokens(state, &type_index)) {
        return false;
    }
    return ast_kind_at_stream_index(state, type_index) == TK_Colon;
}

//------------------------------------------------------------------------------
// Parse one function signature, either in a type position or a function value.

internal bool ast_parse_optional_generic_params(AstParseState* state,
                                                u32* out_generic_params_index)
{
    *out_generic_params_index = U32_MAX;
    if (state->token.kind != TK_LBracket &&
        ast_peek_kind_at(state, 0) != TK_LBracket) {
        return true;
    }

    if (state->token.kind != TK_LBracket &&
        !ast_expect_token(state, TK_LBracket)) {
        return false;
    }
    if (!ast_next_token(state)) {
        return false;
    }

    u32 first_symbol = (u32)array_count(state->generic_param_symbols);
    u32 symbol_count = 0;
    if (state->token.kind != TK_RBracket) {
        for (;;) {
            if (state->token.kind != TK_Symbol) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_Symbol,
                    state->token.kind);
            }
            array_push(state->generic_param_symbols,
                       state->token.value.symbol_handle);
            symbol_count++;

            if (ast_peek_kind_at(state, 0) != TK_Comma) {
                break;
            }
            if (!ast_expect_token(state, TK_Comma) || !ast_next_token(state)) {
                return false;
            }
        }
        if (!ast_expect_token(state, TK_RBracket)) {
            return false;
        }
    }

    u32 index = (u32)array_count(state->generic_params);
    array_push(state->generic_params,
               (AstGenericParams){
                   .first_symbol = first_symbol,
                   .symbol_count = symbol_count,
               });
    *out_generic_params_index = index;
    return true;
}

internal bool ast_parse_optional_where_constraints(AstParseState* state,
                                                   u32* out_first_constraint,
                                                   u32* out_constraint_count)
{
    *out_first_constraint = U32_MAX;
    *out_constraint_count = 0;
    if (state->token.kind != TK_where &&
        ast_peek_kind_at(state, 0) != TK_where) {
        return true;
    }

    if (state->token.kind != TK_where && !ast_expect_token(state, TK_where)) {
        return false;
    }
    if (!ast_next_token(state)) {
        return error_0201_missing_value(state->lexer->source,
                                        ast_token_span(state, &state->token),
                                        TK_Symbol);
    }

    u32 first_constraint = (u32)array_count(state->where_constraints);
    u32 constraint_count = 0;
    for (;;) {
        if (state->token.kind != TK_Symbol) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_Symbol,
                state->token.kind);
        }

        AstToken param_token = state->token;
        if (!ast_expect_token(state, TK_Colon) || !ast_next_token(state)) {
            return false;
        }

        u32 trait_type_node = U32_MAX;
        if (!ast_parse_type(state, &trait_type_node)) {
            return false;
        }

        array_push(state->where_constraints,
                   (AstWhereConstraint){
                       .token_index           = param_token.token_index,
                       .param_symbol          = param_token.value.symbol_handle,
                       .trait_type_node_index = trait_type_node,
                   });
        constraint_count++;

        if (state->token.kind == TK_Comma) {
            if (!ast_next_token(state)) {
                return error_0201_missing_value(
                    state->token.source,
                    ast_token_span(state, &state->token),
                    TK_Symbol);
            }
            continue;
        }
        if (ast_peek_kind_at(state, 0) == TK_Comma) {
            if (!ast_expect_token(state, TK_Comma) || !ast_next_token(state)) {
                return error_0201_missing_value(
                    state->token.source,
                    ast_token_span(state, &state->token),
                    TK_Symbol);
            }
            continue;
        }
        break;
    }

    *out_first_constraint = first_constraint;
    *out_constraint_count = constraint_count;
    return true;
}

bool ast_parse_fn_signature(AstParseState* state,
                            bool           allow_named_params,
                            bool           require_return_type,
                            u32*           out_signature_index)
{
    Array(AstParam) params = NULL;
    ASSERT(state->token.kind == TK_fn, "Expected `fn` token for signature");

    u32 generic_params_index = U32_MAX;
    if (!ast_parse_optional_generic_params(state, &generic_params_index)) {
        array_free(params);
        return false;
    }

    u32  param_count    = 0;
    bool is_varargs     = false;
    bool named_varargs  = false;
    u32  varargs_symbol = U32_MAX;
    u32  varargs_token  = U32_MAX;

    if (!ast_expect_token(state, TK_LParen)) {
        array_free(params);
        return false;
    }
    if (!ast_next_token(state)) {
        array_free(params);
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_RParen,
                                         TK_EOF);
    }

    if (state->token.kind != TK_RParen) {
        for (;;) {
            if (!allow_named_params && state->token.kind == TK_Ellipsis) {
                is_varargs = true;
                break;
            }
            // Every fixed parameter, including callback types, has a name.
            if (state->token.kind != TK_Symbol ||
                ast_peek_kind_at(state, 0) != TK_Colon) {
                array_free(params);
                return error_0205_expected_declaration_or_expression(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    state->token.kind,
                    "Function parameters require names; write `name: Type`.");
            }
            if (allow_named_params) {
                AstToken param_token = state->token;
                if (!ast_expect_token(state, TK_Colon) ||
                    !ast_next_token(state)) {
                    array_free(params);
                    return false;
                }
                if (state->token.kind == TK_Ellipsis) {
                    is_varargs     = true;
                    named_varargs  = true;
                    varargs_symbol = param_token.value.symbol_handle;
                    varargs_token  = param_token.token_index;
                    break;
                }
                bool compile_time = false;
                if (state->token.kind == TK_Colon) {
                    compile_time = true;
                    if (!ast_next_token(state)) {
                        array_free(params);
                        return false;
                    }
                }

                u32 type_node = 0;
                if (!ast_parse_type(state, &type_node)) {
                    array_free(params);
                    return false;
                }

                u32 default_node = U32_MAX;
                if (state->token.kind == TK_Equal ||
                    ast_peek_kind_at(state, 0) == TK_Equal) {
                    if (state->token.kind != TK_Equal &&
                        !ast_expect_token(state, TK_Equal)) {
                        array_free(params);
                        return false;
                    }
                    if (!ast_next_token(state)) {
                        array_free(params);
                        return false;
                    }
                    bool previous_boundary = state->allow_statement_boundary;
                    bool previous_param_separator =
                        state->stop_before_param_separator;
                    state->allow_statement_boundary    = true;
                    state->stop_before_param_separator = true;
                    bool parsed = ast_parse_expr(state, &default_node);
                    state->stop_before_param_separator =
                        previous_param_separator;
                    state->allow_statement_boundary = previous_boundary;
                    if (!parsed) {
                        array_free(params);
                        return false;
                    }
                }

                array_push(params,
                           (AstParam){
                               .token_index   = param_token.token_index,
                               .symbol_handle = param_token.value.symbol_handle,
                               .type_node_index    = type_node,
                               .default_node_index = default_node,
                               .compile_time       = compile_time,
                           });
            } else {
                AstToken type_token    = state->token;
                u32      symbol_handle = U32_MAX;
                if (state->token.kind == TK_Symbol &&
                    ast_peek_kind_at(state, 0) == TK_Colon) {
                    symbol_handle = state->token.value.symbol_handle;
                    if (!ast_expect_token(state, TK_Colon) ||
                        !ast_next_token(state)) {
                        array_free(params);
                        return false;
                    }
                    type_token = state->token;
                }
                if (state->token.kind == TK_Ellipsis) {
                    is_varargs     = true;
                    named_varargs  = true;
                    varargs_symbol = symbol_handle;
                    varargs_token  = type_token.token_index;
                    break;
                }
                u32 type_node = 0;
                if (!ast_parse_type(state, &type_node)) {
                    array_free(params);
                    return false;
                }

                array_push(params,
                           (AstParam){
                               .token_index        = type_token.token_index,
                               .symbol_handle      = symbol_handle,
                               .type_node_index    = type_node,
                               .default_node_index = U32_MAX,
                               .compile_time       = false,
                           });
            }

            ++param_count;
            if (state->token.kind == TK_Comma) {
                if (!ast_next_token(state)) {
                    array_free(params);
                    return error_0201_missing_value(
                        state->token.source,
                        ast_token_span(state, &state->token),
                        TK_RParen);
                }
                if (state->token.kind == TK_RParen) {
                    break;
                }
                if (!ast_next_token(state)) {
                    array_free(params);
                    return error_0201_missing_value(
                        state->token.source,
                        ast_token_span(state, &state->token),
                        TK_RParen);
                }
                continue;
            }
            if (ast_peek_kind_at(state, 0) == TK_Comma) {
                if (!ast_expect_token(state, TK_Comma)) {
                    array_free(params);
                    return error_0201_missing_value(
                        state->token.source,
                        ast_token_span(state, &state->token),
                        TK_RParen);
                }
                if (ast_peek_kind_at(state, 0) == TK_RParen) {
                    if (!ast_next_token(state)) {
                        array_free(params);
                        return false;
                    }
                    break;
                }
                if (!ast_next_token(state)) {
                    array_free(params);
                    return error_0201_missing_value(
                        state->token.source,
                        ast_token_span(state, &state->token),
                        TK_RParen);
                }
                continue;
            }
            break;
        }
        if (!ast_expect_token(state, TK_RParen)) {
            array_free(params);
            return false;
        }
    }

    u32 return_type = U32_MAX;
    if (ast_peek_kind_at(state, 0) == TK_ThinArrow) {
        if (!ast_expect_token(state, TK_ThinArrow) || !ast_next_token(state)) {
            array_free(params);
            return false;
        }
        if (!ast_parse_type(state, &return_type)) {
            array_free(params);
            return false;
        }
    } else if (require_return_type) {
        array_free(params);
        return error_0203_expected_token(state->token.source,
                                         ast_token_span(state, &state->token),
                                         TK_ThinArrow,
                                         ast_peek_kind_at(state, 0));
    }

    u32 first_constraint = U32_MAX;
    u32 constraint_count = 0;
    if (!ast_parse_optional_where_constraints(
            state, &first_constraint, &constraint_count)) {
        array_free(params);
        return false;
    }

    // Nested parameter and return types append their own signatures first.
    u32 first_param = (u32)array_count(state->params);
    for (u32 i = 0; i < array_count(params); ++i) {
        array_push(state->params, params[i]);
    }

    u32 signature_index = (u32)array_count(state->fn_signatures);
    array_push(state->fn_signatures,
               (AstFnSignature){
                   .first_param            = first_param,
                   .param_count            = param_count,
                   .return_type_node_index = return_type,
                   .generic_params_index   = generic_params_index,
                   .first_constraint       = first_constraint,
                   .constraint_count       = constraint_count,
                   .is_varargs             = is_varargs,
                   .named_varargs          = named_varargs,
                   .varargs_symbol         = varargs_symbol,
                   .varargs_token          = varargs_token,
               });
    *out_signature_index = signature_index;
    array_free(params);
    return true;
}

bool ast_parse_type_signature(AstParseState* state, u32* out_signature_index)
{
    return ast_parse_fn_signature(state, false, false, out_signature_index);
}

internal bool ast_reject_fn_definition_after_type_annotation(
    AstParseState* state, u32 type_node_index, TokenKind expected_kind)
{
    if (type_node_index >= array_count(state->nodes) ||
        state->nodes[type_node_index].kind != AK_TypeFn) {
        return true;
    }

    if (!ast_peek_token(state)) {
        return true;
    }

    if (state->token.kind != TK_LBrace && state->token.kind != TK_FatArrow) {
        return true;
    }

    return error_0203_expected_token_ex(
        state->lexer->source,
        ast_token_span(state, &state->token),
        expected_kind,
        state->token.kind,
        "A function type annotation cannot include a function body.",
        "Function definitions use `::`; did you mean to write `::` instead of "
        "`:`?");
}

//------------------------------------------------------------------------------
// Parse an FFI function signature after `ffi "<library>"`.

internal bool ast_parse_ffi_signature(AstParseState* state,
                                      u32*           out_signature_index)
{
    Array(AstParam) params = NULL;
    ASSERT(state->token.kind == TK_LParen, "Expected FFI parameter list");

    u32  param_count = 0;
    bool is_varargs  = false;

    if (!ast_next_token(state)) {
        array_free(params);
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_RParen,
                                         TK_EOF);
    }

    if (state->token.kind != TK_RParen) {
        for (;;) {
            if (state->token.kind == TK_Ellipsis) {
                is_varargs = true;
                break;
            }

            if (state->token.kind != TK_Symbol ||
                ast_peek_kind_at(state, 0) != TK_Colon) {
                array_free(params);
                return error_0205_expected_declaration_or_expression(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    state->token.kind,
                    "Function parameters require names; write `name: Type`.");
            }

            AstToken param_token = state->token;
            u32      symbol      = state->token.value.symbol_handle;
            if (!ast_expect_token(state, TK_Colon)) {
                array_free(params);
                return false;
            }
            if (!ast_next_token(state)) {
                array_free(params);
                return false;
            }

            u32 type_node = 0;
            if (!ast_parse_type(state, &type_node)) {
                array_free(params);
                return false;
            }

            u32 default_node = U32_MAX;
            if (state->token.kind == TK_Equal ||
                ast_peek_kind_at(state, 0) == TK_Equal) {
                if (state->token.kind != TK_Equal &&
                    !ast_expect_token(state, TK_Equal)) {
                    array_free(params);
                    return false;
                }
                if (!ast_next_token(state)) {
                    array_free(params);
                    return false;
                }
                bool previous_boundary = state->allow_statement_boundary;
                bool previous_param_separator =
                    state->stop_before_param_separator;
                state->allow_statement_boundary    = true;
                state->stop_before_param_separator = true;
                bool parsed = ast_parse_expr(state, &default_node);
                state->stop_before_param_separator = previous_param_separator;
                state->allow_statement_boundary    = previous_boundary;
                if (!parsed) {
                    array_free(params);
                    return false;
                }
            }

            array_push(params,
                       (AstParam){
                           .token_index        = param_token.token_index,
                           .symbol_handle      = symbol,
                           .type_node_index    = type_node,
                           .default_node_index = default_node,
                       });
            ++param_count;

            if (state->token.kind == TK_Comma) {
                if (!ast_next_token(state) || !ast_next_token(state)) {
                    array_free(params);
                    return error_0201_missing_value(
                        state->token.source,
                        ast_token_span(state, &state->token),
                        TK_RParen);
                }
                if (state->token.kind == TK_Ellipsis) {
                    is_varargs = true;
                    break;
                }
                continue;
            }
            if (ast_peek_kind_at(state, 0) == TK_Comma) {
                if (!ast_expect_token(state, TK_Comma) ||
                    !ast_next_token(state)) {
                    array_free(params);
                    return error_0201_missing_value(
                        state->token.source,
                        ast_token_span(state, &state->token),
                        TK_RParen);
                }
                if (state->token.kind == TK_Ellipsis) {
                    is_varargs = true;
                    break;
                }
                continue;
            }
            break;
        }

        if (!ast_expect_token(state, TK_RParen)) {
            array_free(params);
            return false;
        }
    }

    u32 return_type = U32_MAX;
    if (ast_peek_kind_at(state, 0) == TK_ThinArrow) {
        if (!ast_expect_token(state, TK_ThinArrow) || !ast_next_token(state)) {
            array_free(params);
            return false;
        }
        if (!ast_parse_type(state, &return_type)) {
            array_free(params);
            return false;
        }
    }

    // Nested parameter and return types append their own signatures first.
    u32 first_param = (u32)array_count(state->params);
    for (u32 i = 0; i < array_count(params); ++i) {
        array_push(state->params, params[i]);
    }

    u32 signature_index = (u32)array_count(state->fn_signatures);
    array_push(state->fn_signatures,
               (AstFnSignature){
                   .first_param            = first_param,
                   .param_count            = param_count,
                   .return_type_node_index = return_type,
                   .generic_params_index   = U32_MAX,
                   .is_varargs             = is_varargs,
               });
    *out_signature_index = signature_index;
    array_free(params);
    return true;
}

internal bool ast_error_ffi_block_expected_signature(AstParseState* state,
                                                     AstToken*      token)
{
    return error_0203_expected_token_ex(
        state->lexer->source,
        ast_token_span(state, token),
        TK_LParen,
        token->kind,
        "FFI blocks only contain foreign function signatures of the form "
        "`name (...) -> T` or `local :: foreign (...) -> T`.",
        "Move constants and Nerd bindings outside the `ffi` block.");
}

internal bool ast_parse_type_primary(AstParseState* state, u32* out_node);

bool ast_parse_type(AstParseState* state, u32* out_node)
{
    ASSERT(out_node != NULL, "Type parser requires an output node");

    u32 left = 0;
    if (!ast_parse_type_primary(state, &left)) {
        return false;
    }
    if (ast_peek_kind_at(state, 0) != TK_Backslash) {
        *out_node = left;
        return true;
    }

    u32 separator_token_index = state->token.token_index + 1;
    if (!ast_expect_token(state, TK_Backslash) || !ast_next_token(state)) {
        return false;
    }
    u32 error_type = 0;
    if (!ast_parse_type(state, &error_type)) {
        return false;
    }
    return ast_emit_node(state,
                         (AstNode){
                             .kind        = AK_TypeResult,
                             .token_index = separator_token_index,
                             .a           = left,
                             .b           = error_type,
                         },
                         out_node);
}

internal bool ast_parse_type_primary(AstParseState* state, u32* out_node)
{
    ASSERT(out_node != NULL, "Type parser requires an output node");

    if (state->token.kind == TK_Question) {
        AstToken question = state->token;
        if (!ast_next_token(state)) {
            return error_0201_missing_value(state->token.source,
                                            ast_token_span(state, &question),
                                            TK_Symbol);
        }
        u32 payload = 0;
        if (!ast_parse_type_primary(state, &payload)) {
            return false;
        }
        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_TypeOptional,
                                 .token_index = question.token_index,
                                 .a           = payload,
                             },
                             out_node);
    }

    if (state->token.kind == TK_Bang) {
        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_TypeNever,
                                 .token_index = state->token.token_index,
                             },
                             out_node);
    }

    if (state->token.kind == TK_Symbol) {
        AstNode node = {
            .kind        = AK_SymbolRef,
            .token_index = state->token.token_index,
            .a           = state->token.value.symbol_handle,
        };
        u32 target_node = 0;
        if (!ast_emit_node(state, node, &target_node)) {
            return false;
        }
        while (ast_peek_kind_at(state, 0) == TK_Dot) {
            if (!ast_expect_token(state, TK_Dot) || !ast_next_token(state)) {
                return false;
            }
            if (state->token.kind != TK_Symbol) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_Symbol,
                    state->token.kind);
            }
            if (!ast_emit_node(state,
                               (AstNode){
                                   .kind        = AK_Field,
                                   .token_index = state->token.token_index,
                                   .a           = target_node,
                                   .b = state->token.value.symbol_handle,
                               },
                               &target_node)) {
                return false;
            }
        }
        while (ast_peek_kind_at(state, 0) == TK_LBracket) {
            u32 lbracket_token_index = state->token.token_index + 1;
            if (!ast_expect_token(state, TK_LBracket) ||
                !ast_next_token(state)) {
                return false;
            }

            Array(u32) args = NULL;
            u32 arg_count   = 0;
            if (state->token.kind != TK_RBracket) {
                for (;;) {
                    u32 arg_node = 0;
                    if (!ast_parse_type(state, &arg_node)) {
                        array_free(args);
                        return false;
                    }
                    array_push(args, arg_node);
                    arg_count++;

                    if (ast_peek_kind_at(state, 0) != TK_Comma) {
                        break;
                    }
                    if (!ast_expect_token(state, TK_Comma) ||
                        !ast_next_token(state)) {
                        array_free(args);
                        return false;
                    }
                }
                if (!ast_expect_token(state, TK_RBracket)) {
                    array_free(args);
                    return false;
                }
            }

            u32 first_arg = (u32)array_count(state->tuple_items);
            for (u32 i = 0; i < array_count(args); ++i) {
                array_push(state->tuple_items, args[i]);
            }
            array_free(args);

            u32 apply_index = (u32)array_count(state->type_applications);
            array_push(state->type_applications,
                       (AstTypeApplyInfo){
                           .target_node_index = target_node,
                           .first_arg         = first_arg,
                           .arg_count         = arg_count,
                       });
            if (!ast_emit_node(state,
                               (AstNode){
                                   .kind        = AK_TypeApply,
                                   .token_index = lbracket_token_index,
                                   .a           = apply_index,
                               },
                               &target_node)) {
                return false;
            }
        }
        *out_node = target_node;
        return true;
    }

    if (state->token.kind == TK_LParen) {
        AstToken lparen = state->token;
        if (!ast_next_token(state)) {
            return false;
        }

        Array(u32) items = NULL;
        u32 item_count   = 0;
        u32 first_type   = 0;
        if (!ast_parse_type(state, &first_type)) {
            array_free(items);
            return false;
        }
        array_push(items, first_type);
        item_count++;

        bool is_tuple = false;
        while (ast_peek_kind_at(state, 0) == TK_Comma) {
            is_tuple = true;
            if (!ast_expect_token(state, TK_Comma)) {
                array_free(items);
                return false;
            }
            if (ast_peek_kind_at(state, 0) == TK_RParen) {
                break;
            }
            if (!ast_next_token(state)) {
                array_free(items);
                return false;
            }
            u32 item = 0;
            if (!ast_parse_type(state, &item)) {
                array_free(items);
                return false;
            }
            array_push(items, item);
            item_count++;
        }

        if (!ast_expect_token(state, TK_RParen)) {
            array_free(items);
            return false;
        }
        if (!is_tuple) {
            array_free(items);
            *out_node = first_type;
            return true;
        }
        u32 first_item = (u32)array_count(state->tuple_items);
        for (u32 i = 0; i < array_count(items); ++i) {
            array_push(state->tuple_items, items[i]);
        }
        array_free(items);
        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_TypeTuple,
                                 .token_index = lparen.token_index,
                                 .a           = first_item,
                                 .b           = item_count,
                             },
                             out_node);
    }

    if (state->token.kind == TK_LBracket) {
        AstToken lbracket = state->token;
        if (!ast_next_token(state)) {
            return false;
        }
        if (state->token.kind == TK_Range) {
            if (!ast_expect_token(state, TK_RBracket) ||
                !ast_next_token(state)) {
                return false;
            }
            u32 element_type = 0;
            if (!ast_parse_type_primary(state, &element_type)) {
                return false;
            }
            return ast_emit_node(state,
                                 (AstNode){
                                     .kind        = AK_TypeDynamicArray,
                                     .token_index = lbracket.token_index,
                                     .a           = U32_MAX,
                                     .b           = element_type,
                                 },
                                 out_node);
        }
        if (state->token.kind == TK_RBracket) {
            if (!ast_next_token(state)) {
                return false;
            }
            u32 element_type = 0;
            if (!ast_parse_type_primary(state, &element_type)) {
                return false;
            }
            return ast_emit_node(state,
                                 (AstNode){
                                     .kind        = AK_TypeSlice,
                                     .token_index = lbracket.token_index,
                                     .a           = element_type,
                                 },
                                 out_node);
        }
        u32 length_index = 0;
        if (!ast_parse_expr(state, &length_index)) {
            return false;
        }
        if (state->token.kind == TK_Range) {
            if (!ast_next_token(state) ||
                !ast_expect_token(state, TK_RBracket) ||
                !ast_next_token(state)) {
                return false;
            }
            u32 element_type = 0;
            if (!ast_parse_type_primary(state, &element_type)) {
                return false;
            }
            return ast_emit_node(state,
                                 (AstNode){
                                     .kind        = AK_TypeDynamicArray,
                                     .token_index = lbracket.token_index,
                                     .a           = length_index,
                                     .b           = element_type,
                                 },
                                 out_node);
        }
        if (!ast_expect_token(state, TK_RBracket) || !ast_next_token(state)) {
            return false;
        }
        u32 element_type = 0;
        if (!ast_parse_type_primary(state, &element_type)) {
            return false;
        }
        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_TypeArray,
                                 .token_index = lbracket.token_index,
                                 .a           = length_index,
                                 .b           = element_type,
                             },
                             out_node);
    }

    if (state->token.kind == TK_Caret) {
        AstToken caret = state->token;
        if (!ast_next_token(state)) {
            return false;
        }
        u32 pointee_type = 0;
        if (!ast_parse_type_primary(state, &pointee_type)) {
            return false;
        }
        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_TypePointer,
                                 .token_index = caret.token_index,
                                 .a           = pointee_type,
                             },
                             out_node);
    }

    if (state->token.kind == TK_plex || state->token.kind == TK_union) {
        AstToken type_token = state->token;
        bool     is_union   = state->token.kind == TK_union;
        if (!ast_next_token(state)) {
            return false;
        }

        u32 generic_params_index = U32_MAX;
        if (!ast_parse_optional_generic_params(state, &generic_params_index)) {
            return false;
        }
        if (generic_params_index != U32_MAX && !ast_next_token(state)) {
            return false;
        }

        u32 flags = is_union ? APTF_Union : APTF_None;
        while (!is_union && state->token.kind == TK_Hash) {
            if (!ast_next_token(state) || state->token.kind != TK_Symbol) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &type_token),
                    TK_Symbol,
                    state->token.kind);
            }
            string annotation =
                lex_symbol(state->lexer, state->token.value.symbol_handle);
            if (string_eq(annotation, s("c"))) {
                flags |= APTF_C;
            } else if (string_eq(annotation, s("packed"))) {
                flags |= APTF_C | APTF_Packed;
            } else {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_Symbol,
                    state->token.kind);
            }
            if (!ast_next_token(state)) {
                return false;
            }
        }

        if (state->token.kind != TK_LBrace) {
            return error_0203_expected_token(state->lexer->source,
                                             ast_token_span(state, &type_token),
                                             TK_LBrace,
                                             state->token.kind);
        }
        if (!ast_next_token(state)) {
            return false;
        }

        u32 first_pending = (u32)array_count(state->pending_plex_fields);
        u32 field_count   = 0;
        while (state->token.kind != TK_RBrace) {
            if (!is_union && state->token.kind == TK_Symbol &&
                ast_cursor_kind(state) == TK_LBrace) {
                AstToken storage_token = state->token;
                u32      storage_type  = 0;
                if (!ast_parse_type(state, &storage_type) ||
                    !ast_next_token(state) || state->token.kind != TK_LBrace ||
                    !ast_next_token(state)) {
                    return false;
                }
                u32 first_bit_field = (u32)array_count(state->plex_bit_fields);
                u32 bit_field_count = 0;
                while (state->token.kind != TK_RBrace) {
                    if (state->token.kind != TK_Symbol) {
                        return error_0203_expected_token(
                            state->lexer->source,
                            ast_token_span(state, &state->token),
                            TK_Symbol,
                            state->token.kind);
                    }
                    AstToken bit_field = state->token;
                    if (!ast_next_token(state)) {
                        return false;
                    }
                    u32 type_node = U32_MAX;
                    if (state->token.kind != TK_Colon) {
                        if (!ast_parse_type(state, &type_node) ||
                            !ast_next_token(state)) {
                            return false;
                        }
                    }
                    if (state->token.kind != TK_Colon ||
                        !ast_next_token(state)) {
                        return error_0203_expected_token(
                            state->lexer->source,
                            ast_token_span(state, &state->token),
                            TK_Colon,
                            state->token.kind);
                    }
                    u32  width_node        = 0;
                    bool previous_boundary = state->allow_statement_boundary;
                    state->allow_statement_boundary = true;
                    bool parsed = ast_parse_expr(state, &width_node);
                    state->allow_statement_boundary = previous_boundary;
                    if (!parsed) {
                        return false;
                    }
                    array_push(
                        state->plex_bit_fields,
                        (AstPlexBitField){
                            .token_index      = bit_field.token_index,
                            .symbol_handle    = bit_field.value.symbol_handle,
                            .type_node_index  = type_node,
                            .width_node_index = width_node,
                        });
                    bit_field_count++;
                    if (!ast_next_token(state)) {
                        return false;
                    }
                    if (state->token.kind == TK_Comma &&
                        !ast_next_token(state)) {
                        return false;
                    }
                }
                array_push(state->pending_plex_fields,
                           (AstPlexField){
                               .token_index     = storage_token.token_index,
                               .symbol_handle   = U32_MAX,
                               .type_node_index = storage_type,
                               .first_bit_field = first_bit_field,
                               .bit_field_count = bit_field_count,
                               .bit_field_group = true,
                               .embedded        = false,
                           });
                field_count++;
                if (!ast_next_token(state)) {
                    return false;
                }
                continue;
            }
            if (state->token.kind == TK_plex || state->token.kind == TK_union) {
                AstToken member_token = state->token;
                u32      type_node    = 0;
                if (!ast_parse_type(state, &type_node)) {
                    return false;
                }
                array_push(state->pending_plex_fields,
                           (AstPlexField){
                               .token_index     = member_token.token_index,
                               .symbol_handle   = U32_MAX,
                               .type_node_index = type_node,
                               .first_bit_field = U32_MAX,
                               .embedded        = true,
                           });
                field_count++;
                if (!ast_next_token(state)) {
                    return false;
                }
                continue;
            }
            if (!is_union && state->token.kind == TK_use) {
                AstToken use_token = state->token;
                if (!ast_next_token(state)) {
                    return false;
                }
                u32 type_node = 0;
                if (!ast_parse_type(state, &type_node)) {
                    return false;
                }
                array_push(state->pending_plex_fields,
                           (AstPlexField){
                               .token_index     = use_token.token_index,
                               .symbol_handle   = U32_MAX,
                               .type_node_index = type_node,
                               .first_bit_field = U32_MAX,
                               .embedded        = true,
                           });
                field_count++;
                if (!ast_next_token(state)) {
                    return false;
                }
                continue;
            }
            if (state->token.kind != TK_Symbol) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_Symbol,
                    state->token.kind);
            }
            AstToken field = state->token;
            if (!ast_next_token(state)) {
                return false;
            }
            if (state->token.kind == TK_Colon) {
                return error_0208_expected_type(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    state->token.kind,
                    "Plex field definitions are written as `field Type`.",
                    "Remove the colon. Colons are used in plex literals such "
                    "as `State { loc_index: 0 }`, not in plex definitions.");
            }
            u32 type_node = 0;
            if (!ast_parse_type(state, &type_node)) {
                return false;
            }
            array_push(state->pending_plex_fields,
                       (AstPlexField){
                           .token_index     = field.token_index,
                           .symbol_handle   = field.value.symbol_handle,
                           .type_node_index = type_node,
                           .first_bit_field = U32_MAX,
                           .embedded        = false,
                       });
            field_count++;
            if (!ast_next_token(state)) {
                return false;
            }
        }
        u32 first_field = (u32)array_count(state->plex_fields);
        for (u32 i = first_pending; i < array_count(state->pending_plex_fields);
             ++i) {
            array_push(state->plex_fields, state->pending_plex_fields[i]);
        }
        if (state->pending_plex_fields) {
            __array_count(state->pending_plex_fields) = first_pending;
        }
        u32 plex_type_index = (u32)array_count(state->plex_types);
        array_push(state->plex_types,
                   (AstPlexTypeInfo){
                       .first_field          = first_field,
                       .field_count          = field_count,
                       .generic_params_index = generic_params_index,
                       .flags                = flags,
                   });
        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_TypePlex,
                                 .token_index = type_token.token_index,
                                 .a           = plex_type_index,
                             },
                             out_node);
    }

    if (state->token.kind == TK_enum) {
        AstToken enum_token = state->token;
        if (!ast_next_token(state)) {
            return false;
        }
        u32 generic_params_index = U32_MAX;
        if (!ast_parse_optional_generic_params(state, &generic_params_index)) {
            return false;
        }
        if (generic_params_index != U32_MAX && !ast_next_token(state)) {
            return false;
        }
        if (state->token.kind != TK_LBrace) {
            return error_0203_expected_token(state->lexer->source,
                                             ast_token_span(state, &enum_token),
                                             TK_LBrace,
                                             state->token.kind);
        }
        if (!ast_next_token(state)) {
            return false;
        }

        u32 first_variant = (u32)array_count(state->enum_variants);
        u32 variant_count = 0;
        while (state->token.kind != TK_RBrace) {
            if (state->token.kind != TK_Symbol) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_Symbol,
                    state->token.kind);
            }
            AstToken variant_token      = state->token;
            u32      variant_type_node  = U32_MAX;
            u32      variant_value_node = U32_MAX;
            bool     braced_payload     = false;
            if (ast_peek_kind_at(state, 0) == TK_LBrace) {
                braced_payload = true;
                if (!ast_next_token(state)) {
                    return false;
                }
                AstToken lbrace = state->token;
                if (!ast_next_token(state)) {
                    return false;
                }

                u32 first_field = (u32)array_count(state->plex_fields);
                u32 field_count = 0;
                while (state->token.kind != TK_RBrace) {
                    if (state->token.kind != TK_Symbol) {
                        return error_0203_expected_token(
                            state->lexer->source,
                            ast_token_span(state, &state->token),
                            TK_Symbol,
                            state->token.kind);
                    }
                    AstToken field = state->token;
                    if (!ast_next_token(state)) {
                        return false;
                    }
                    if (state->token.kind == TK_Colon) {
                        return error_0208_expected_type(
                            state->lexer->source,
                            ast_token_span(state, &state->token),
                            state->token.kind,
                            "Enum payload fields are written as `field Type`.",
                            "Remove the colon. Colons are used in plex "
                            "literals such as `Resized { width: 80 }`, not "
                            "in enum payload definitions.");
                    }
                    u32 type_node = 0;
                    if (!ast_parse_type(state, &type_node)) {
                        return false;
                    }
                    array_push(state->plex_fields,
                               (AstPlexField){
                                   .token_index     = field.token_index,
                                   .symbol_handle   = field.value.symbol_handle,
                                   .type_node_index = type_node,
                               });
                    field_count++;
                    if (!ast_next_token(state)) {
                        return false;
                    }
                }
                u32 plex_type_index = (u32)array_count(state->plex_types);
                array_push(state->plex_types,
                           (AstPlexTypeInfo){
                               .first_field          = first_field,
                               .field_count          = field_count,
                               .generic_params_index = U32_MAX,
                               .flags                = APTF_None,
                           });
                if (!ast_emit_node(state,
                                   (AstNode){
                                       .kind        = AK_TypePlex,
                                       .token_index = lbrace.token_index,
                                       .a           = plex_type_index,
                                   },
                                   &variant_type_node)) {
                    return false;
                }
            }
            if (ast_peek_kind_at(state, 0) == TK_LParen) {
                AstToken lparen = state->token;
                if (!ast_expect_token(state, TK_LParen) ||
                    !ast_next_token(state)) {
                    return false;
                }
                u32 first_item = (u32)array_count(state->tuple_items);
                u32 item_count = 0;
                if (state->token.kind != TK_RParen) {
                    for (;;) {
                        u32 item = 0;
                        if (!ast_parse_type(state, &item)) {
                            return false;
                        }
                        array_push(state->tuple_items, item);
                        item_count++;
                        if (ast_peek_kind_at(state, 0) != TK_Comma) {
                            break;
                        }
                        if (!ast_expect_token(state, TK_Comma) ||
                            !ast_next_token(state)) {
                            return false;
                        }
                    }
                }
                if (!ast_expect_token(state, TK_RParen)) {
                    return false;
                }
                if (item_count == 1) {
                    variant_type_node = state->tuple_items[first_item];
                } else {
                    if (!ast_emit_node(state,
                                       (AstNode){
                                           .kind        = AK_TypeTuple,
                                           .token_index = lparen.token_index,
                                           .a           = first_item,
                                           .b           = item_count,
                                       },
                                       &variant_type_node)) {
                        return false;
                    }
                }
            }
            if (ast_peek_kind_at(state, 0) == TK_Equal) {
                if (!ast_expect_token(state, TK_Equal) ||
                    !ast_next_token(state)) {
                    return false;
                }
                bool previous_boundary = state->allow_statement_boundary;
                state->allow_statement_boundary = true;
                bool parsed = ast_parse_expr(state, &variant_value_node);
                state->allow_statement_boundary = previous_boundary;
                if (!parsed) {
                    return false;
                }
            }
            array_push(state->enum_variants,
                       (AstEnumVariant){
                           .token_index     = variant_token.token_index,
                           .symbol_handle   = variant_token.value.symbol_handle,
                           .type_node_index = variant_type_node,
                           .value_node_index = variant_value_node,
                           .braced_payload   = braced_payload,
                       });
            variant_count++;
            if (!ast_next_token(state)) {
                return false;
            }
            if (state->token.kind == TK_Comma) {
                if (!ast_next_token(state)) {
                    return false;
                }
                if (state->token.kind == TK_RBrace) {
                    break;
                }
            }
        }
        u32 enum_type_index = (u32)array_count(state->enum_types);
        array_push(state->enum_types,
                   (AstEnumTypeInfo){
                       .first_variant        = first_variant,
                       .variant_count        = variant_count,
                       .generic_params_index = generic_params_index,
                   });
        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_TypeEnum,
                                 .token_index = enum_token.token_index,
                                 .a           = enum_type_index,
                             },
                             out_node);
    }

    if (state->token.kind != TK_fn) {
        return error_0205_expected_declaration_or_expression(
            state->token.source,
            ast_token_span(state, &state->token),
            state->token.kind,
            "Expected a type annotation after ':', but found " STRINGP,
            STRINGV(token_kind_to_string(state->token.kind)));
    }

    AstToken fn_token        = state->token;
    u32      signature_index = 0;
    if (!ast_parse_type_signature(state, &signature_index)) {
        return false;
    }

    return ast_emit_node(state,
                         (AstNode){
                             .kind        = AK_TypeFn,
                             .token_index = fn_token.token_index,
                             .a           = signature_index,
                         },
                         out_node);
}

//------------------------------------------------------------------------------
// Classify which top-level parser should handle a token.

ParsingQuery ast_parsing_query_for_token(TokenKind kind)
{
    if (kind == TK_fn || kind == TK_ffi || kind == TK_intrinsic ||
        kind == TK_use || kind == TK_trait) {
        return PQ_Declaration;
    }

    if (ast_token_starts_expression(kind)) {
        return PQ_Expression;
    }

    return PQ_Invalid;
}

internal bool ast_parse_trait(AstParseState* state, u32* out_node)
{
    ASSERT(state->token.kind == TK_trait, "Expected 'trait' token");
    AstToken trait_token = state->token;

    if (!ast_next_token(state)) {
        return error_0201_missing_value(state->lexer->source,
                                        ast_token_span(state, &trait_token),
                                        TK_trait);
    }
    u32 generic_params_index = U32_MAX;
    if (!ast_parse_optional_generic_params(state, &generic_params_index)) {
        return false;
    }
    if (generic_params_index != U32_MAX && !ast_next_token(state)) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_LBrace,
                                         TK_EOF);
    }
    u32 self_alias_symbol = U32_MAX;
    if (state->token.kind == TK_for) {
        AstToken for_token = state->token;
        if (!ast_next_token(state)) {
            return error_0201_missing_value(state->lexer->source,
                                            ast_token_span(state, &for_token),
                                            TK_Symbol);
        }
        if (state->token.kind != TK_Symbol) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_Symbol,
                state->token.kind);
        }
        self_alias_symbol = state->token.value.symbol_handle;
        if (!ast_next_token(state)) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_LBrace,
                TK_EOF);
        }
    }
    if (state->token.kind != TK_LBrace) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_LBrace,
                                         state->token.kind);
    }

    u32 trait_info_index = (u32)array_count(state->trait_infos);
    array_push(state->trait_infos,
               (AstTraitInfo){
                   .body_node_index      = U32_MAX,
                   .self_alias_symbol    = self_alias_symbol,
                   .generic_params_index = generic_params_index,
               });

    u32 trait_node = 0;
    if (!ast_emit_node(state,
                       (AstNode){
                           .kind        = AK_Trait,
                           .token_index = trait_token.token_index,
                           .a           = trait_info_index,
                       },
                       &trait_node)) {
        return false;
    }

    AstToken block_open  = state->token;
    u32      block_index = 0;
    if (!ast_emit_node(state,
                       (AstNode){
                           .kind        = AK_Block,
                           .token_index = state->token.token_index,
                       },
                       &block_index)) {
        return false;
    }
    u32 first_item = (u32)array_count(state->nodes);

    if (!ast_next_token(state)) {
        return error_0203_expected_closing_token(
            state->lexer->source,
            ast_token_span(state, &state->token),
            TK_RBrace,
            TK_EOF,
            ast_token_span(state, &block_open));
    }

    while (state->token.kind != TK_RBrace) {
        if (state->token.kind != TK_Symbol) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_Symbol,
                state->token.kind);
        }

        AstToken member_token = state->token;
        if (!ast_next_token(state) || state->token.kind != TK_Colon) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_Colon,
                state->token.kind);
        }
        if (!ast_next_token(state) || state->token.kind != TK_Colon) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_Colon,
                state->token.kind);
        }
        if (!ast_next_token(state)) {
            return error_0201_missing_value(
                state->lexer->source,
                ast_token_span(state, &member_token),
                TK_fn);
        }

        u32 value_node = 0;
        if (!ast_parse_type(state, &value_node)) {
            return false;
        }
        if (state->nodes[value_node].kind != AK_TypeFn) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_fn,
                state->token.kind);
        }
        if (!ast_emit_node(state,
                           (AstNode){
                               .kind        = AK_Bind,
                               .token_index = member_token.token_index,
                               .a           = member_token.value.symbol_handle,
                               .b           = value_node,
                           },
                           NULL)) {
            return false;
        }
        if (!ast_next_token(state)) {
            return error_0203_expected_closing_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_RBrace,
                TK_EOF,
                ast_token_span(state, &block_open));
        }
    }

    state->trait_infos[trait_info_index].body_node_index = block_index;
    state->nodes[block_index].a                          = first_item;
    state->nodes[block_index].b = (u32)array_count(state->nodes);
    if (out_node) {
        *out_node = trait_node;
    }
    return true;
}

#define EMIT_NODE(_kind, _token_index, _a, _b, _out_index)                     \
    do {                                                                       \
        AstNode node = {                                                       \
            .kind        = (_kind),                                            \
            .token_index = (_token_index),                                     \
            .a           = (_a),                                               \
            .b           = (_b),                                               \
        };                                                                     \
        if (!ast_emit_node(state, node, &(_out_index))) {                      \
            return false;                                                      \
        }                                                                      \
    } while (0)

internal bool ast_parse_block_statement(AstParseState* state);
internal bool ast_parse_destructure(AstParseState* state, u32* out_node);
internal bool ast_parse_destructure_pattern(AstParseState* state,
                                            u32*           out_pattern);
internal bool ast_parse_use(AstParseState* state,
                            u32*           out_node,
                            u8             flags,
                            bool           bare_symbol_is_module_path);
internal bool ast_parse_module_path_symbols(AstParseState* state,
                                            Array(u32) * out_symbols);
internal bool ast_emit_use_from_symbols(AstParseState* state,
                                        u32            use_token_index,
                                        u32            path_token_index,
                                        const u32*     symbols,
                                        u32            symbol_count,
                                        u8             flags,
                                        u32*           out_node);
internal bool ast_parse_grouped_use_entries(AstParseState* state,
                                            u32            use_token_index,
                                            u8             flags,
                                            Array(u32) * prefix_symbols);

internal bool ast_symbol_is_underscore(const Lexer* lexer, u32 symbol_handle)
{
    return string_eq_cstr(lex_symbol(lexer, symbol_handle), "_");
}

internal bool
ast_emit_pattern(AstParseState* state, AstPattern pattern, u32* out_pattern)
{
    *out_pattern = (u32)array_count(state->patterns);
    array_push(state->patterns, pattern);
    return true;
}

internal bool ast_parse_plex_pattern_fields(AstParseState* state,
                                            u32            type_node,
                                            u32*           out_pattern,
                                            Array(AstPlexPatternField) * fields)
{
    AstToken open = state->token;
    ASSERT(open.kind == TK_LBrace, "Expected plex pattern");
    if (!ast_next_token(state)) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &open),
                                         TK_RBrace,
                                         TK_EOF);
    }

    u32  field_count = 0;
    bool has_rest    = false;
    while (state->token.kind != TK_RBrace) {
        if (state->token.kind == TK_Ellipsis) {
            has_rest = true;
            if (!ast_next_token(state)) {
                return false;
            }
            if (state->token.kind == TK_Comma && !ast_next_token(state)) {
                return false;
            }
            if (state->token.kind != TK_RBrace) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_RBrace,
                    state->token.kind);
            }
            break;
        }
        if (state->token.kind != TK_Symbol) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_Symbol,
                state->token.kind);
        }
        AstToken field         = state->token;
        u32      field_pattern = U32_MAX;
        if (ast_symbol_is_underscore(state->lexer, field.value.symbol_handle)) {
            if (!ast_emit_pattern(state,
                                  (AstPattern){
                                      .kind        = APK_Ignore,
                                      .token_index = field.token_index,
                                  },
                                  &field_pattern)) {
                return false;
            }
            if (!ast_next_token(state)) {
                return false;
            }
        } else if (ast_peek_kind_at(state, 0) == TK_Colon) {
            if (!ast_next_token(state) || state->token.kind != TK_Colon ||
                !ast_next_token(state)) {
                return false;
            }
            if (!ast_parse_pattern(state, &field_pattern)) {
                return false;
            }
        } else {
            if (!ast_parse_pattern(state, &field_pattern)) {
                return false;
            }
        }
        array_push(*fields,
                   (AstPlexPatternField){
                       .token_index   = field.token_index,
                       .symbol_handle = field.value.symbol_handle,
                       .pattern_index = field_pattern,
                   });
        ++field_count;
        // A nested pattern can leave the closing brace as the current
        // token. Any following comma belongs to the enclosing pattern list,
        // not to this plex's fields.
        if (state->token.kind == TK_RBrace) {
            break;
        }
        if (state->token.kind == TK_Comma) {
            while (state->token.kind == TK_Comma) {
                if (!ast_next_token(state)) {
                    return false;
                }
            }
            if (state->token.kind == TK_RBrace) {
                break;
            }
            continue;
        }
        if (ast_peek_kind_at(state, 0) == TK_Comma) {
            if (!ast_expect_token(state, TK_Comma)) {
                return false;
            }
            if (!ast_next_token(state)) {
                return false;
            }
            if (state->token.kind == TK_RBrace) {
                break;
            }
            continue;
        }
    }

    if (state->token.kind == TK_RBrace &&
        state->token_index == state->token.token_index) {
        if (!ast_next_token(state)) {
            return false;
        }
    } else if (state->token.kind != TK_RBrace &&
               !ast_expect_token(state, TK_RBrace)) {
        return false;
    }
    if (state->token.kind == TK_RBrace &&
        state->token_index != state->token.token_index &&
        !ast_next_token(state)) {
        return false;
    }
    // Nested patterns append their own fields first. Publish this pattern's
    // fields together so its range remains contiguous.
    u32 first_field = (u32)array_count(state->pattern_fields);
    for (u32 i = 0; i < field_count; ++i) {
        array_push(state->pattern_fields, (*fields)[i]);
    }
    return ast_emit_pattern(state,
                            (AstPattern){
                                .kind        = APK_Plex,
                                .token_index = open.token_index,
                                .a           = first_field,
                                .b           = field_count,
                                .has_rest    = has_rest,
                                .c = type_node == U32_MAX ? 0 : type_node + 1,
                            },
                            out_pattern);
}

internal bool
ast_parse_plex_pattern(AstParseState* state, u32 type_node, u32* out_pattern)
{
    Array(AstPlexPatternField) fields = {0};
    bool ok =
        ast_parse_plex_pattern_fields(state, type_node, out_pattern, &fields);
    array_free(fields);
    return ok;
}

internal bool ast_parse_tuple_pattern(AstParseState* state, u32* out_pattern)
{
    AstToken open = state->token;
    ASSERT(open.kind == TK_LParen, "Expected tuple pattern");
    if (!ast_next_token(state)) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &open),
                                         TK_RParen,
                                         TK_EOF);
    }

    u32 first_item = (u32)array_count(state->pattern_items);
    u32 item_count = 0;
    if (state->token.kind != TK_RParen) {
        for (;;) {
            u32 item = U32_MAX;
            if (!ast_parse_pattern(state, &item)) {
                return false;
            }
            array_push(state->pattern_items, item);
            ++item_count;
            if (state->token.kind != TK_Comma &&
                ast_peek_kind_at(state, 0) == TK_Comma) {
                if (!ast_expect_token(state, TK_Comma)) {
                    return false;
                }
            }
            if (state->token.kind != TK_Comma) {
                break;
            }
            while (state->token.kind == TK_Comma) {
                if (!ast_next_token(state)) {
                    return false;
                }
            }
            if (state->token.kind == TK_RParen) {
                break;
            }
        }
    }
    if (state->token.kind == TK_RParen &&
        state->token_index == state->token.token_index) {
        if (!ast_next_token(state)) {
            return false;
        }
    } else if (state->token.kind != TK_RParen &&
               !ast_expect_token(state, TK_RParen)) {
        return false;
    }
    if (state->token.kind == TK_RParen &&
        state->token_index != state->token.token_index &&
        !ast_next_token(state)) {
        return false;
    }
    return ast_emit_pattern(state,
                            (AstPattern){
                                .kind        = APK_Tuple,
                                .token_index = open.token_index,
                                .a           = first_item,
                                .b           = item_count,
                            },
                            out_pattern);
}

internal bool ast_pattern_starts_enum_variant(const AstParseState* state)
{
    if (state->token.kind != TK_Symbol) {
        return false;
    }

    u32 index = state->token.token_index + 1;
    if (index >= array_count(state->lexer->tokens)) {
        return false;
    }

    if (state->lexer->tokens[index].kind == TK_LParen ||
        state->lexer->tokens[index].kind == TK_LBrace) {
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
           (state->lexer->tokens[index].kind == TK_LParen ||
            state->lexer->tokens[index].kind == TK_LBrace);
}

bool ast_pattern_starts_braced_enum_variant(const AstParseState* state)
{
    if (state->token.kind != TK_Symbol) {
        return false;
    }

    u32 index = state->token.token_index + 1;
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

internal bool ast_pattern_starts_typed_plex(const AstParseState* state)
{
    if (state->token.kind != TK_Symbol) {
        return false;
    }

    u32 index = state->token.token_index + 1;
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

internal bool ast_parse_enum_payload_pattern(AstParseState* state,
                                             u32*           out_pattern);

bool ast_parse_enum_variant_pattern(AstParseState* state, u32* out_pattern)
{
    AstToken variant    = state->token;
    u32      qualifier  = U32_MAX;
    u32      symbol     = variant.value.symbol_handle;
    u32      name_token = variant.token_index;

    ASSERT(variant.kind == TK_Symbol, "Expected enum variant pattern");
    if (!ast_next_token(state)) {
        return false;
    }

    if (state->token.kind == TK_Dot) {
        u32 left = U32_MAX;
        if (!ast_emit_node(state,
                           (AstNode){
                               .kind        = AK_SymbolRef,
                               .token_index = variant.token_index,
                               .a           = symbol,
                           },
                           &left)) {
            return false;
        }

        while (state->token.kind == TK_Dot) {
            AstToken dot = state->token;
            if (!ast_next_token(state)) {
                return false;
            }
            if (state->token.kind != TK_Symbol) {
                return error_0203_expected_token(state->lexer->source,
                                                 ast_token_span(state, &dot),
                                                 TK_Symbol,
                                                 state->token.kind);
            }
            symbol     = state->token.value.symbol_handle;
            name_token = state->token.token_index;
            if (ast_peek_kind_at(state, 0) == TK_Dot) {
                u32 field = U32_MAX;
                if (!ast_emit_node(state,
                                   (AstNode){
                                       .kind        = AK_Field,
                                       .token_index = state->token.token_index,
                                       .a           = left,
                                       .b           = symbol,
                                   },
                                   &field)) {
                    return false;
                }
                left = field;
                if (!ast_next_token(state)) {
                    return false;
                }
                continue;
            }
            qualifier = left;
            if (!ast_next_token(state)) {
                return false;
            }
            break;
        }
    }

    bool braced_payload = false;
    if (state->token.kind == TK_LBrace) {
        braced_payload = true;
    } else if (state->token.kind != TK_LParen) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &variant),
                                         TK_LParen,
                                         state->token.kind);
    }

    u32 first_pattern = (u32)array_count(state->pattern_items);
    u32 pattern_count = 0;
    if (braced_payload) {
        u32 payload_pattern = U32_MAX;
        if (!ast_parse_plex_pattern(state, U32_MAX, &payload_pattern)) {
            return false;
        }
        array_push(state->pattern_items, payload_pattern);
        pattern_count = 1;
    } else {
        if (!ast_next_token(state)) {
            return false;
        }
        if (state->token.kind != TK_RParen) {
            for (;;) {
                u32 item = U32_MAX;
                if (!ast_parse_enum_payload_pattern(state, &item)) {
                    return false;
                }
                array_push(state->pattern_items, item);
                pattern_count++;
                if (state->token.kind == TK_RParen ||
                    ast_peek_kind_at(state, 0) == TK_RParen) {
                    break;
                }
                if (state->token.kind != TK_Comma &&
                    ast_peek_kind_at(state, 0) == TK_Comma) {
                    if (!ast_expect_token(state, TK_Comma)) {
                        return false;
                    }
                }
                if (state->token.kind != TK_Comma) {
                    break;
                }
                while (state->token.kind == TK_Comma) {
                    if (!ast_next_token(state)) {
                        return false;
                    }
                }
                if (state->token.kind == TK_RParen) {
                    break;
                }
            }
        }
        if (state->token.kind == TK_RParen &&
            state->token_index == state->token.token_index) {
            if (!ast_next_token(state)) {
                return false;
            }
        } else if (state->token.kind != TK_RParen &&
                   !ast_expect_token(state, TK_RParen)) {
            return false;
        }
        if (state->token.kind == TK_RParen &&
            state->token_index != state->token.token_index &&
            !ast_next_token(state)) {
            return false;
        }
    }

    // The same braced syntax may name a record type. Retain its complete
    // spelling; semantic analysis disambiguates it from an enum payload.
    u32 record_type = U32_MAX;
    if (braced_payload &&
        !ast_emit_node(
            state,
            (AstNode){.kind = qualifier == U32_MAX ? AK_SymbolRef : AK_Field,
                      .token_index = name_token,
                      .a           = qualifier == U32_MAX ? symbol : qualifier,
                      .b           = qualifier == U32_MAX ? 0 : symbol},
            &record_type)) {
        return false;
    }
    u32 enum_pattern_index = (u32)array_count(state->enum_patterns);
    array_push(state->enum_patterns,
               (AstEnumPattern){
                   .token_index          = variant.token_index,
                   .qualifier_node_index = qualifier,
                   .symbol_handle        = symbol,
                   .first_pattern        = first_pattern,
                   .pattern_count        = pattern_count,
                   .braced_payload       = braced_payload,
               });
    return ast_emit_pattern(
        state,
        (AstPattern){
            .kind        = APK_EnumVariant,
            .token_index = variant.token_index,
            .a           = enum_pattern_index,
            .c           = record_type == U32_MAX ? 0 : record_type + 1,
        },
        out_pattern);
}

internal bool ast_parse_enum_payload_pattern(AstParseState* state,
                                             u32*           out_pattern)
{
    if (state->token.kind == TK_as) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_Symbol,
                                         state->token.kind);
    }
    return ast_parse_pattern(state, out_pattern);
}

internal bool ast_symbol_starts_with_uppercase(const Lexer* lexer,
                                               u32          symbol_handle)
{
    string name = lex_symbol(lexer, symbol_handle);
    return name.count > 0 && name.data[0] >= 'A' && name.data[0] <= 'Z';
}

internal bool
ast_symbol_starts_bare_enum_variant_pattern(const AstParseState* state)
{
    if (state->token.kind != TK_Symbol ||
        !ast_symbol_starts_with_uppercase(state->lexer,
                                          state->token.value.symbol_handle)) {
        return false;
    }

    return ast_peek_kind_at(state, 0) == TK_Comma;
}

internal AstPatternKind ast_parse_comparison_pattern_kind(TokenKind kind)
{
    switch (kind) {
    case TK_EqualEqual:
        return APK_Equal;
    case TK_BangEqual:
        return APK_NotEqual;
    case TK_Less:
        return APK_Less;
    case TK_LessEqual:
        return APK_LessEqual;
    case TK_Greater:
        return APK_Greater;
    case TK_GreaterEqual:
        return APK_GreaterEqual;
    default:
        return APK_Value;
    }
}

bool ast_parse_pattern(AstParseState* state, u32* out_pattern)
{
    if (state->token.kind == TK_in) {
        AstToken in_token = state->token;
        if (!ast_next_token(state)) {
            return error_0201_missing_value(state->token.source,
                                            ast_token_span(state, &in_token),
                                            TK_LBracket);
        }
        if (state->token.kind != TK_LBracket) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_LBracket,
                state->token.kind);
        }

        u32 range_node = 0;
        if (!ast_parse_expr_bp(state, 0, &range_node)) {
            return false;
        }
        const AstNode* range = &state->nodes[range_node];
        if (range->kind != AK_RangeExclusive &&
            range->kind != AK_RangeInclusive) {
            return error_0203_expected_token(state->lexer->source,
                                             ast_token_span(state, &in_token),
                                             TK_Range,
                                             in_token.kind);
        }
        return ast_emit_pattern(state,
                                (AstPattern){
                                    .kind = range->kind == AK_RangeExclusive
                                                ? APK_RangeExclusive
                                                : APK_RangeInclusive,
                                    .token_index = in_token.token_index,
                                    .a           = range->a,
                                    .b           = range->b,
                                },
                                out_pattern);
    }

    if (state->token.kind == TK_for) {
        AstToken for_token = state->token;
        if (!ast_next_token(state)) {
            return error_0201_missing_value(state->token.source,
                                            ast_token_span(state, &for_token),
                                            TK_Symbol);
        }

        bool saved_statement_boundary   = state->allow_statement_boundary;
        state->allow_statement_boundary = true;
        u32 value_node                  = 0;
        if (!ast_parse_expr_bp(state, 0, &value_node)) {
            state->allow_statement_boundary = saved_statement_boundary;
            return false;
        }
        state->allow_statement_boundary = saved_statement_boundary;

        return ast_emit_pattern(state,
                                (AstPattern){
                                    .kind        = APK_ForValue,
                                    .token_index = for_token.token_index,
                                    .a           = value_node,
                                },
                                out_pattern);
    }

    if (state->token.kind == TK_as) {
        AstToken as_token = state->token;
        if (!ast_next_token(state)) {
            return error_0203_expected_token(state->lexer->source,
                                             ast_token_span(state, &as_token),
                                             TK_Symbol,
                                             TK_EOF);
        }
        if (state->token.kind != TK_Symbol ||
            ast_symbol_is_underscore(state->lexer,
                                     state->token.value.symbol_handle)) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_Symbol,
                state->token.kind);
        }
        AstToken symbol = state->token;
        if (!ast_next_token(state)) {
            return false;
        }
        return ast_emit_pattern(state,
                                (AstPattern){
                                    .kind        = APK_Bind,
                                    .token_index = symbol.token_index,
                                    .a           = symbol.value.symbol_handle,
                                    .b           = U32_MAX,
                                },
                                out_pattern);
    }

    AstPatternKind comparison_kind =
        ast_parse_comparison_pattern_kind(state->token.kind);
    if (comparison_kind != APK_Value) {
        AstToken comparison = state->token;
        if (!ast_next_token(state)) {
            return error_0201_missing_value(state->token.source,
                                            ast_token_span(state, &comparison),
                                            TK_Integer);
        }

        bool saved_statement_boundary   = state->allow_statement_boundary;
        state->allow_statement_boundary = true;
        u32 value_node                  = 0;
        if (!ast_parse_expr_bp(state, 0, &value_node)) {
            state->allow_statement_boundary = saved_statement_boundary;
            return false;
        }
        state->allow_statement_boundary = saved_statement_boundary;

        return ast_emit_pattern(state,
                                (AstPattern){
                                    .kind        = comparison_kind,
                                    .token_index = comparison.token_index,
                                    .a           = value_node,
                                },
                                out_pattern);
    }

    if (state->token.kind == TK_Symbol &&
        ast_symbol_is_underscore(state->lexer,
                                 state->token.value.symbol_handle)) {
        AstToken token = state->token;
        if (state->token_index == state->token.token_index &&
            !ast_next_token(state)) {
            return false;
        }
        if (!ast_next_token(state)) {
            return false;
        }
        return ast_emit_pattern(state,
                                (AstPattern){
                                    .kind        = APK_Ignore,
                                    .token_index = token.token_index,
                                },
                                out_pattern);
    }

    if (state->token.kind == TK_LParen) {
        return ast_parse_tuple_pattern(state, out_pattern);
    }

    if (state->token.kind == TK_LBrace) {
        return ast_parse_plex_pattern(state, U32_MAX, out_pattern);
    }

    if (ast_pattern_starts_typed_plex(state)) {
        u32 type_node = U32_MAX;
        if (!ast_parse_type(state, &type_node)) {
            return false;
        }
        if (state->token.kind != TK_LBrace &&
            !ast_expect_token(state, TK_LBrace)) {
            return false;
        }
        return ast_parse_plex_pattern(state, type_node, out_pattern);
    }

    if (ast_pattern_starts_enum_variant(state)) {
        return ast_parse_enum_variant_pattern(state, out_pattern);
    }

    if (ast_symbol_starts_bare_enum_variant_pattern(state)) {
        AstToken variant = state->token;
        if (!ast_next_token(state)) {
            return false;
        }

        u32 enum_pattern_index = (u32)array_count(state->enum_patterns);
        array_push(state->enum_patterns,
                   (AstEnumPattern){
                       .token_index          = variant.token_index,
                       .qualifier_node_index = U32_MAX,
                       .symbol_handle        = variant.value.symbol_handle,
                       .first_pattern  = (u32)array_count(state->pattern_items),
                       .pattern_count  = 0,
                       .braced_payload = false,
                   });
        return ast_emit_pattern(state,
                                (AstPattern){
                                    .kind        = APK_EnumVariant,
                                    .token_index = variant.token_index,
                                    .a           = enum_pattern_index,
                                },
                                out_pattern);
    }

    if (state->token.kind == TK_Symbol &&
        !ast_symbol_starts_with_uppercase(state->lexer,
                                          state->token.value.symbol_handle)) {
        AstToken symbol = state->token;
        if (!ast_next_token(state)) {
            return false;
        }
        return ast_emit_pattern(state,
                                (AstPattern){
                                    .kind        = APK_Bind,
                                    .token_index = symbol.token_index,
                                    .a           = symbol.value.symbol_handle,
                                    .b           = U32_MAX,
                                },
                                out_pattern);
    }

    bool saved_statement_boundary      = state->allow_statement_boundary;
    bool saved_stop_before_branch_head = state->stop_before_on_branch_head;
    state->allow_statement_boundary    = true;
    state->stop_before_on_branch_head  = true;
    u32 start_node                     = 0;
    if (!ast_parse_expr_bp(state, 0, &start_node)) {
        state->allow_statement_boundary   = saved_statement_boundary;
        state->stop_before_on_branch_head = saved_stop_before_branch_head;
        return false;
    }
    state->allow_statement_boundary   = saved_statement_boundary;
    state->stop_before_on_branch_head = saved_stop_before_branch_head;

    AstPatternKind range_kind         = APK_Value;
    if (state->token.kind == TK_Range) {
        range_kind = APK_RangeExclusive;
    } else if (state->token.kind == TK_RangeInclusive) {
        range_kind = APK_RangeInclusive;
    } else {
        return ast_emit_pattern(
            state,
            (AstPattern){
                .kind        = APK_Value,
                .token_index = state->nodes[start_node].token_index,
                .a           = start_node,
            },
            out_pattern);
    }

    AstToken range_token = state->token;
    if (!ast_next_token(state) || !ast_next_token(state)) {
        return error_0201_missing_value(state->token.source,
                                        ast_token_span(state, &range_token),
                                        TK_Integer);
    }

    saved_statement_boundary        = state->allow_statement_boundary;
    state->allow_statement_boundary = true;
    u32 end_node                    = 0;
    if (!ast_parse_expr_bp(state, 0, &end_node)) {
        state->allow_statement_boundary = saved_statement_boundary;
        return false;
    }
    state->allow_statement_boundary = saved_statement_boundary;
    return ast_emit_pattern(state,
                            (AstPattern){
                                .kind        = range_kind,
                                .token_index = range_token.token_index,
                                .a           = start_node,
                                .b           = end_node,
                            },
                            out_pattern);
}

internal bool
ast_parse_destructure_raw(AstParseState* state, u32* cursor, u32* out_pattern)
{
    u32       token = *cursor;
    TokenKind kind  = ast_kind_at_stream_index(state, token);
    if (kind == TK_Symbol) {
        u32 symbol = ast_symbol_handle_at(state, token);
        (*cursor)++;
        return ast_emit_pattern(
            state,
            (AstPattern){.kind = ast_symbol_is_underscore(state->lexer, symbol)
                                     ? APK_Ignore
                                     : APK_Bind,
                         .token_index = token,
                         .a           = symbol,
                         .b           = U32_MAX},
            out_pattern);
    }
    if (kind != TK_LParen && kind != TK_LBrace) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_span_for_token_index(state, token),
                                         TK_Symbol,
                                         kind);
    }
    TokenKind close  = kind == TK_LParen ? TK_RParen : TK_RBrace;
    Array(u32) items = NULL;
    Array(AstPlexPatternField) fields = NULL;
    (*cursor)++;
    while (ast_kind_at_stream_index(state, *cursor) != close) {
        u32 child, field_token = *cursor, symbol = U32_MAX;
        if (kind == TK_LBrace) {
            if (ast_kind_at_stream_index(state, *cursor) != TK_Symbol) {
                goto malformed;
            }
            symbol = ast_symbol_handle_at(state, *cursor);
            if (ast_kind_at_stream_index(state, *cursor + 1) == TK_Colon) {
                *cursor += 2;
            }
        }
        if (!ast_parse_destructure_raw(state, cursor, &child)) {
            array_free(items);
            array_free(fields);
            return false;
        }
        if (kind == TK_LBrace) {
            array_push(fields,
                       ((AstPlexPatternField){.token_index   = field_token,
                                              .symbol_handle = symbol,
                                              .pattern_index = child}));
        } else {
            array_push(items, child);
        }
        if (ast_kind_at_stream_index(state, *cursor) != TK_Comma) {
            break;
        }
        (*cursor)++;
    }
    if (ast_kind_at_stream_index(state, *cursor) != close) {
        goto malformed;
    }
    (*cursor)++;
    u32 first = kind == TK_LBrace ? (u32)array_count(state->pattern_fields)
                                  : (u32)array_count(state->pattern_items);
    u32 count =
        kind == TK_LBrace ? (u32)array_count(fields) : (u32)array_count(items);
    for (u32 i = 0; i < array_count(items); ++i) {
        array_push(state->pattern_items, items[i]);
    }
    for (u32 i = 0; i < array_count(fields); ++i) {
        array_push(state->pattern_fields, fields[i]);
    }
    array_free(items);
    array_free(fields);
    return ast_emit_pattern(
        state,
        (AstPattern){.kind        = kind == TK_LBrace ? APK_Plex : APK_Tuple,
                     .token_index = token,
                     .a           = first,
                     .b           = count},
        out_pattern);
malformed:
    array_free(items);
    array_free(fields);
    return error_0203_expected_token(state->lexer->source,
                                     ast_span_for_token_index(state, *cursor),
                                     close,
                                     ast_kind_at_stream_index(state, *cursor));
}

internal bool ast_parse_destructure_tuple_pattern(AstParseState* state,
                                                  u32*           out_pattern)
{
    u32 cursor = state->token.token_index;
    if (!ast_parse_destructure_raw(state, &cursor, out_pattern)) {
        return false;
    }
    state->token_index = cursor;
    ast_sync_value_indices(state, cursor);
    return ast_next_token(state);
}
internal bool ast_parse_destructure_plex_pattern(AstParseState* state,
                                                 u32*           out_pattern)
{
    return ast_parse_destructure_tuple_pattern(state, out_pattern);
}

internal bool ast_parse_destructure_pattern(AstParseState* state,
                                            u32*           out_pattern)
{
    if (state->token.kind == TK_Symbol) {
        AstToken token = state->token;
        if (!ast_next_token(state)) {
            return false;
        }
        return ast_emit_pattern(
            state,
            (AstPattern){
                .kind = ast_symbol_is_underscore(state->lexer,
                                                 token.value.symbol_handle)
                            ? APK_Ignore
                            : APK_Bind,
                .token_index = token.token_index,
                .a           = token.value.symbol_handle,
                .b           = U32_MAX,
            },
            out_pattern);
    }
    if (state->token.kind == TK_LParen) {
        return ast_parse_destructure_tuple_pattern(state, out_pattern);
    }
    if (state->token.kind == TK_LBrace) {
        return ast_parse_destructure_plex_pattern(state, out_pattern);
    }
    return ast_parse_pattern(state, out_pattern);
}

//------------------------------------------------------------------------------
// Parse one standalone block statement.

bool ast_parse_nested_block(AstParseState* state, u32* out_node)
{
    ASSERT(state->token.kind == TK_LBrace, "Expected '{' token for block");

    AstToken block_open        = state->token;
    u32      block_token_index = state->token.token_index;
    u32      block_index       = 0;
    if (!ast_emit_node(state,
                       (AstNode){
                           .kind        = AK_Block,
                           .token_index = block_token_index,
                       },
                       &block_index)) {
        return false;
    }
    u32 first_statement = (u32)array_count(state->nodes);

    if (!ast_next_token(state)) {
        return error_0203_expected_closing_token(
            state->lexer->source,
            ast_token_span(state, &state->token),
            TK_RBrace,
            TK_EOF,
            ast_token_span(state, &block_open));
    }

    while (state->token.kind != TK_RBrace) {
        if (!ast_parse_block_statement(state)) {
            return false;
        }

        if (!ast_next_token(state)) {
            return error_0203_expected_closing_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_RBrace,
                TK_EOF,
                ast_token_span(state, &block_open));
        }

        if (state->token.kind == TK_RBrace) {
            break;
        }
    }

    state->nodes[block_index].a = first_statement;
    state->nodes[block_index].b = (u32)array_count(state->nodes);
    if (out_node) {
        *out_node = block_index;
    }
    return true;
}

//------------------------------------------------------------------------------
// Parse one comma-separated item in a C-style for clause.

internal bool ast_parse_for_clause_item(AstParseState* state,
                                        bool           allow_declaration,
                                        u32*           out_node,
                                        bool*          out_raw_expr)
{
    if (allow_declaration && ast_symbol_starts_bind(state)) {
        if (ast_symbol_starts_variable(state)) {
            *out_raw_expr = false;
            return ast_parse_variable(state, out_node);
        }

        bool previous_boundary          = state->allow_statement_boundary;
        state->allow_statement_boundary = true;
        bool ok                         = ast_parse_bind(state, out_node);
        state->allow_statement_boundary = previous_boundary;
        *out_raw_expr                   = false;
        return ok;
    }

    if (allow_declaration && ast_symbol_starts_variable(state)) {
        *out_raw_expr = false;
        return ast_parse_variable(state, out_node);
    }

    ErrorSpan bare_destructure_span = {0};
    if (allow_declaration && ast_symbol_starts_bare_tuple_destructure(
                                 state, &bare_destructure_span)) {
        return error_0206_tuple_destructure_requires_parens(
            state->lexer->source, bare_destructure_span);
    }

    u32  expr_node                  = 0;
    bool previous_boundary          = state->allow_statement_boundary;
    state->allow_statement_boundary = true;
    bool previous_for_body          = state->stop_before_for_body;
    state->stop_before_for_body     = true;
    bool ok                         = ast_parse_expr(state, &expr_node);
    state->stop_before_for_body     = previous_for_body;
    state->allow_statement_boundary = previous_boundary;
    if (!ok) {
        return false;
    }

    if (ast_cursor_starts_binding_operator(state)) {
        return error_0206_invalid_binding_target(
            state->lexer->source, ast_token_span(state, &state->token));
    }

    *out_node     = expr_node;
    *out_raw_expr = true;
    return true;
}

internal bool
ast_wrap_for_expr_item(AstParseState* state, u32 token_index, u32* in_out_node)
{
    return ast_emit_node(state,
                         (AstNode){
                             .kind        = AK_Statement,
                             .token_index = token_index,
                             .a           = *in_out_node,
                         },
                         in_out_node);
}

internal bool ast_parse_for_item_list(AstParseState* state,
                                      bool           allow_declaration,
                                      TokenKind      terminator,
                                      u32            first_node,
                                      bool           first_raw_expr,
                                      u32            first_token_index,
                                      u32*           out_first_item,
                                      u32*           out_item_count)
{
    u32 first_item = (u32)array_count(state->for_items);
    u32 item_count = 0;
    u32 item       = first_node;
    if (first_raw_expr &&
        !ast_wrap_for_expr_item(state, first_token_index, &item)) {
        return false;
    }
    array_push(state->for_items, item);
    item_count++;

    while (state->token.kind == TK_Comma) {
        if (!ast_next_token(state) || !ast_next_token(state)) {
            return error_0201_missing_value(
                state->token.source,
                ast_token_span(state, &state->token),
                state->token.kind);
        }

        u32  next_item        = 0;
        bool next_is_raw_expr = false;
        u32  next_token_index = state->token.token_index;
        if (!ast_parse_for_clause_item(
                state, allow_declaration, &next_item, &next_is_raw_expr)) {
            return false;
        }
        if (next_is_raw_expr &&
            !ast_wrap_for_expr_item(state, next_token_index, &next_item)) {
            return false;
        }
        array_push(state->for_items, next_item);
        item_count++;
    }

    if (state->token.kind != terminator &&
        !(terminator == TK_LBrace && state->token.kind == TK_Dollar)) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         terminator,
                                         state->token.kind);
    }

    *out_first_item = first_item;
    *out_item_count = item_count;
    return true;
}

//------------------------------------------------------------------------------
// Parse a `for` loop statement or expression. The current token must be `for`.

internal bool ast_for_token_is_body_start(TokenKind kind)
{
    return kind == TK_LBrace || kind == TK_Dollar;
}

internal bool ast_token_starts_for_in(const AstParseState* state)
{
    if (state->token.kind == TK_Symbol) {
        return ast_cursor_kind(state) == TK_in ||
               (ast_cursor_kind(state) == TK_Comma &&
                ast_peek_kind_at(state, 1) == TK_Symbol);
    }
    return false;
}

internal u32 ast_find_unparenthesized_for_membership(const AstParseState* state)
{
    u32 depth = 0;
    for (u32 i = state->token.token_index;
         i < array_count(state->lexer->tokens);
         ++i) {
        TokenKind kind = state->lexer->tokens[i].kind;
        if (depth == 0 && kind == TK_in) {
            return i;
        }
        if (depth == 0 && (kind == TK_LBrace || kind == TK_Dollar ||
                           kind == TK_Semicolon || kind == TK_EOF)) {
            break;
        }
        if (kind == TK_LParen || kind == TK_LBracket) {
            depth++;
        } else if (kind == TK_RParen || kind == TK_RBracket) {
            if (depth == 0) {
                break;
            }
            depth--;
        }
    }
    return U32_MAX;
}

internal bool ast_parse_for_body(AstParseState* state,
                                 AstForInfo*    for_info,
                                 u32*           out_body_node)
{
    if (!ast_for_token_is_body_start(state->token.kind) &&
        ast_for_token_is_body_start(ast_cursor_kind(state))) {
        if (!ast_next_token(state)) {
            return false;
        }
    }

    if (state->token.kind == TK_Dollar) {
        if (!ast_next_token(state) || state->token.kind != TK_Symbol) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_Symbol,
                state->token.kind);
        }
        for_info->label_symbol = state->token.value.symbol_handle;
        if (!ast_next_token(state)) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_LBrace,
                state->token.kind);
        }
    }

    if (state->token.kind != TK_LBrace) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_LBrace,
                                         state->token.kind);
    }

    return ast_parse_nested_block(state, out_body_node);
}

bool ast_parse_for(AstParseState* state, u32* out_node)
{
    u32        for_token_index = state->token.token_index;
    u32        for_node        = 0;
    AstForInfo for_info        = {
        .mode                 = AFM_Condition,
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
    u32 body_node = 0;
    if (!ast_emit_node(state,
                       (AstNode){
                           .kind        = AK_For,
                           .token_index = for_token_index,
                       },
                       &for_node)) {
        return false;
    }
    if (!ast_next_token(state)) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_LBrace,
                                         TK_EOF);
    }
    if (!ast_for_token_is_body_start(state->token.kind) &&
        ast_token_starts_for_in(state)) {
        for_info.mode = AFM_In;
        ASSERT(state->token.kind == TK_Symbol,
               "Expected symbol token for for-in loop item");
        if (ast_cursor_kind(state) == TK_Comma) {
            for_info.index_symbol      = state->token.value.symbol_handle;
            for_info.index_token_index = state->token.token_index;
            if (!ast_next_token(state) || state->token.kind != TK_Comma ||
                !ast_next_token(state)) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_Symbol,
                    state->token.kind);
            }
            if (state->token.kind != TK_Symbol) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_Symbol,
                    state->token.kind);
            }
        }
        for_info.item_symbol      = state->token.value.symbol_handle;
        for_info.item_token_index = state->token.token_index;
        if (!ast_expect_token(state, TK_in) || !ast_next_token(state)) {
            return error_0201_missing_value(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_LBrace);
        }
        bool previous_boundary          = state->allow_statement_boundary;
        bool previous_stop_for_body     = state->stop_before_for_body;
        state->allow_statement_boundary = true;
        state->stop_before_for_body     = true;
        bool ok = ast_parse_expr(state, &for_info.iterable_node_index);
        state->stop_before_for_body     = previous_stop_for_body;
        state->allow_statement_boundary = previous_boundary;
        if (!ok) {
            return false;
        }
    } else if (!ast_for_token_is_body_start(state->token.kind)) {
        u32 membership_token = ast_find_unparenthesized_for_membership(state);
        if (membership_token != U32_MAX) {
            return error_0203_expected_token_ex(
                state->lexer->source,
                ast_span_for_token_index(state, membership_token),
                TK_LParen,
                TK_in,
                "A top-level `in` in a condition loop would be ambiguous with "
                "`for item in iterable`.",
                "Parenthesise the membership condition: `for (value in "
                "[start .. end]) { ... }`");
        }
        if (state->token.kind == TK_Semicolon) {
            for_info.mode = AFM_CStyle;
            if (ast_cursor_kind(state) != TK_Semicolon) {
                if (!ast_next_token(state)) {
                    return false;
                }
                bool previous_boundary = state->allow_statement_boundary;
                state->allow_statement_boundary = true;
                if (!ast_parse_expr(state, &for_info.condition_node_index)) {
                    state->allow_statement_boundary = previous_boundary;
                    return false;
                }
                state->allow_statement_boundary = previous_boundary;
            } else if (!ast_next_token(state)) {
                return false;
            }

            if (state->token.kind != TK_Semicolon) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_Semicolon,
                    state->token.kind);
            }
            if (!ast_expect_token(state, TK_Semicolon)) {
                return false;
            }

            if (!ast_for_token_is_body_start(ast_cursor_kind(state))) {
                if (!ast_next_token(state)) {
                    return false;
                }
                u32  update_node        = 0;
                bool update_raw_expr    = false;
                u32  update_token_index = state->token.token_index;
                if (!ast_parse_for_clause_item(
                        state, false, &update_node, &update_raw_expr) ||
                    !ast_parse_for_item_list(state,
                                             false,
                                             TK_LBrace,
                                             update_node,
                                             update_raw_expr,
                                             update_token_index,
                                             &for_info.first_update,
                                             &for_info.update_count)) {
                    return false;
                }
            } else if (!ast_next_token(state)) {
                return false;
            }
        } else {
            u32  first_node        = 0;
            bool first_raw_expr    = false;
            u32  first_token_index = state->token.token_index;
            if (!ast_parse_for_clause_item(
                    state, true, &first_node, &first_raw_expr)) {
                return false;
            }

            if (ast_for_token_is_body_start(state->token.kind)) {
                if (!first_raw_expr) {
                    return error_0203_expected_token(
                        state->lexer->source,
                        ast_token_span(state, &state->token),
                        TK_Semicolon,
                        state->token.kind);
                }
                for_info.condition_node_index = first_node;
            } else if (state->token.kind == TK_Comma ||
                       state->token.kind == TK_Semicolon) {
                for_info.mode = AFM_CStyle;
                if (state->token.kind == TK_Comma) {
                    if (!ast_parse_for_item_list(state,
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
                        !ast_wrap_for_expr_item(
                            state, first_token_index, &init_item)) {
                        return false;
                    }
                    for_info.first_init = (u32)array_count(state->for_items);
                    for_info.init_count = 1;
                    array_push(state->for_items, init_item);
                }

                if (!ast_expect_token(state, TK_Semicolon)) {
                    return false;
                }

                if (ast_cursor_kind(state) != TK_Semicolon) {
                    if (!ast_next_token(state)) {
                        return false;
                    }
                    bool previous_boundary = state->allow_statement_boundary;
                    state->allow_statement_boundary = true;
                    if (!ast_parse_expr(state,
                                        &for_info.condition_node_index)) {
                        state->allow_statement_boundary = previous_boundary;
                        return false;
                    }
                    state->allow_statement_boundary = previous_boundary;
                } else if (!ast_next_token(state)) {
                    return false;
                }

                if (state->token.kind != TK_Semicolon) {
                    return error_0203_expected_token(
                        state->lexer->source,
                        ast_token_span(state, &state->token),
                        TK_Semicolon,
                        state->token.kind);
                }
                if (!ast_expect_token(state, TK_Semicolon)) {
                    return false;
                }

                if (!ast_for_token_is_body_start(ast_cursor_kind(state))) {
                    if (!ast_next_token(state)) {
                        return false;
                    }
                    u32  update_node        = 0;
                    bool update_raw_expr    = false;
                    u32  update_token_index = state->token.token_index;
                    if (!ast_parse_for_clause_item(
                            state, false, &update_node, &update_raw_expr)) {
                        return false;
                    }
                    if (!ast_parse_for_item_list(state,
                                                 false,
                                                 TK_LBrace,
                                                 update_node,
                                                 update_raw_expr,
                                                 update_token_index,
                                                 &for_info.first_update,
                                                 &for_info.update_count)) {
                        return false;
                    }
                } else if (!ast_next_token(state)) {
                    return false;
                }
            } else {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_LBrace,
                    state->token.kind);
            }
        }
    }
    if (state->token_index == state->token.token_index &&
        !ast_next_token(state)) {
        return false;
    }
    if (for_info.mode == AFM_In && (state->token.kind == TK_Range ||
                                    state->token.kind == TK_RangeInclusive)) {
        return error_0203_expected_token_ex(
            state->lexer->source,
            ast_token_span(state, &state->token),
            TK_LBrace,
            state->token.kind,
            "Range expressions in `for` loops must be enclosed in square "
            "brackets",
            "Add square brackets around the range: `for item in [start .. end] "
            "{ ... }`");
    }
    if (!ast_parse_for_body(state, &for_info, &body_node)) {
        return false;
    }
    if (ast_cursor_kind(state) == TK_else) {
        if (!ast_next_token(state) || !ast_next_token(state)) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_LBrace,
                state->token.kind);
        }
        if (state->token.kind != TK_LBrace) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_LBrace,
                state->token.kind);
        }
        if (!ast_parse_nested_block(state, &for_info.else_block_index)) {
            return false;
        }
    }
    u32 for_info_index = (u32)array_count(state->fors);
    array_push(state->fors, for_info);
    state->nodes[for_node].a = for_info_index;
    state->nodes[for_node].b = body_node;
    if (out_node) {
        *out_node = for_node;
    }
    return true;
}

//------------------------------------------------------------------------------
// Parse `pragma name` or `pragma name(...)`.

internal bool ast_parse_pragma(AstParseState* state, u32* out_node)
{
    ASSERT(state->token.kind == TK_pragma, "Expected pragma token");
    AstToken pragma_token = state->token;

    if (!ast_next_token(state)) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &pragma_token),
                                         TK_Symbol,
                                         TK_EOF);
    }
    if (state->token.kind != TK_Symbol) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_Symbol,
                                         state->token.kind);
    }

    u32 symbol_handle = state->token.value.symbol_handle;
    u32 first_param   = (u32)array_count(state->pragma_params);
    u32 param_count   = 0;

    if (ast_peek_kind_at(state, 0) == TK_LParen) {
        if (!ast_expect_token(state, TK_LParen)) {
            return false;
        }
        if (ast_peek_kind_at(state, 0) == TK_RParen) {
            if (!ast_expect_token(state, TK_RParen)) {
                return false;
            }
        } else {
            for (;;) {
                if (!ast_next_token(state)) {
                    return error_0203_expected_token(
                        state->lexer->source,
                        ast_token_span(state, &state->token),
                        TK_RParen,
                        TK_EOF);
                }

                AstPragmaParam param = {.token_index =
                                            state->token.token_index};
                switch (state->token.kind) {
                case TK_Integer:
                    param.kind        = APPK_Integer;
                    param.value_index = state->token.value.integer_index;
                    break;
                case TK_Float:
                    param.kind        = APPK_Float;
                    param.value_index = state->token.value.float_index;
                    break;
                case TK_String:
                    param.kind        = APPK_String;
                    param.value_index = state->token.value.string_index;
                    break;
                case TK_yes:
                case TK_no:
                    param.kind       = APPK_Bool;
                    param.bool_value = state->token.kind == TK_yes;
                    break;
                default:
                    return error_0204_unexpected_token(
                        state->lexer->source,
                        ast_token_span(state, &state->token),
                        state->token.kind,
                        "Expected an integer, float, string, or boolean pragma "
                        "parameter");
                }
                array_push(state->pragma_params, param);
                ++param_count;

                if (ast_peek_kind_at(state, 0) == TK_Comma) {
                    if (!ast_expect_token(state, TK_Comma)) {
                        return false;
                    }
                    continue;
                }
                if (!ast_expect_token(state, TK_RParen)) {
                    return false;
                }
                break;
            }
        }
    }

    u32 pragma_index = (u32)array_count(state->pragmas);
    array_push(state->pragmas,
               (AstPragmaInfo){
                   .symbol_handle = symbol_handle,
                   .first_param   = first_param,
                   .param_count   = param_count,
               });
    return ast_emit_node(state,
                         (AstNode){
                             .kind        = AK_Pragma,
                             .token_index = pragma_token.token_index,
                             .a           = pragma_index,
                         },
                         out_node);
}

//------------------------------------------------------------------------------
// Parse one statement inside a function or nested block.

internal bool ast_parse_block_on(AstParseState* state, u32* out_node);

internal bool ast_symbol_looks_like_misspelled_on(const AstParseState* state,
                                                  ErrorSpan* value_span)
{
    if (state->token.kind != TK_Symbol ||
        !string_eq_cstr(
            lex_symbol(state->lexer, state->token.value.symbol_handle), "n") ||
        ast_peek_kind_at(state, 0) == TK_EOF ||
        ast_tokens_cross_line_break(
            state, state->token.token_index, state->token.token_index + 1)) {
        return false;
    }

    u32 cursor        = state->token.token_index + 1;
    u32 value_token   = cursor;
    u32 paren_depth   = 0;
    u32 bracket_depth = 0;
    for (;; cursor++) {
        TokenKind kind = ast_kind_at_stream_index(state, cursor);
        if (kind == TK_EOF || kind == TK_RBrace || kind == TK_FatArrow) {
            return false;
        }
        if (kind == TK_LParen) {
            paren_depth++;
        } else if (kind == TK_RParen) {
            if (paren_depth == 0) {
                return false;
            }
            paren_depth--;
        } else if (kind == TK_LBracket) {
            bracket_depth++;
        } else if (kind == TK_RBracket) {
            if (bracket_depth == 0) {
                return false;
            }
            bracket_depth--;
        } else if (kind == TK_LBrace && paren_depth == 0 &&
                   bracket_depth == 0) {
            break;
        }
    }

    u32 brace_depth = 1;
    for (cursor++; cursor < array_count(state->lexer->tokens); cursor++) {
        TokenKind kind = ast_kind_at_stream_index(state, cursor);
        if (kind == TK_LBrace) {
            brace_depth++;
        } else if (kind == TK_RBrace) {
            if (--brace_depth == 0) {
                return false;
            }
        } else if (kind == TK_FatArrow && brace_depth == 1) {
            *value_span = ast_span_for_token_index(state, value_token);
            return true;
        } else if (kind == TK_EOF) {
            return false;
        }
    }
    return false;
}

internal bool ast_parse_block_statement(AstParseState* state)
{
    ErrorSpan misspelled_on_value = {0};
    if (ast_symbol_looks_like_misspelled_on(state, &misspelled_on_value)) {
        return error_0213_misspelled_on(state->lexer->source,
                                        ast_token_span(state, &state->token),
                                        misspelled_on_value);
    }

    if (state->token.kind == TK_Symbol &&
        string_eq_cstr(
            lex_symbol(state->lexer, state->token.value.symbol_handle),
            "arena") &&
        ast_peek_kind_at(state, 0) == TK_Symbol &&
        !ast_tokens_cross_line_break(
            state, state->token.token_index, state->token.token_index + 1)) {
        u32 binding_token = state->token.token_index + 1;
        return error_0211_arena_type_before_binding(
            state->lexer->source,
            ast_token_span(state, &state->token),
            ast_span_for_token_index(state, binding_token),
            lex_symbol(state->lexer,
                       ast_symbol_handle_at(state, binding_token)));
    }

    if (state->token.kind == TK_pragma) {
        return ast_parse_pragma(state, NULL);
    }

    if (state->token.kind == TK_ffi || state->token.kind == TK_intrinsic) {
        return ast_parse_declaration(state, NULL, true, ANF_None);
    }

    if (state->token.kind == TK_use) {
        return ast_parse_use(state, NULL, 0, false);
    }

    if (state->token.kind == TK_on &&
        ((ast_peek_kind_at(state, 0) == TK_String &&
          ast_peek_kind_at(state, 1) == TK_LBrace) ||
         (ast_peek_kind_at(state, 0) == TK_Bang &&
          ast_peek_kind_at(state, 1) == TK_String &&
          ast_peek_kind_at(state, 2) == TK_LBrace))) {
        return ast_parse_block_on(state, NULL);
    }

    if (state->token.kind == TK_defer || state->token.kind == TK_undo) {
        u32 defer_token_index = state->token.token_index;
        u32 defer_node        = 0;
        if (!ast_emit_node(state,
                           (AstNode){
                               .kind        = AK_Defer,
                               .b           = state->token.kind == TK_undo,
                               .token_index = defer_token_index,
                               .a           = U32_MAX,
                           },
                           &defer_node)) {
            return false;
        }
        if (!ast_next_token(state)) {
            return error_0205_expected_declaration_or_expression(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_EOF,
                state->nodes[defer_node].b
                    ? "Expected a statement after `undo`, but found end of file"
                    : "Expected a statement after `defer`, but found end of "
                      "file");
        }
        u32 first_deferred_node = (u32)array_count(state->nodes);
        if (!ast_parse_block_statement(state)) {
            return false;
        }
        u32 deferred_statement = first_deferred_node;
        if (state->nodes[first_deferred_node].kind != AK_Block &&
            state->nodes[first_deferred_node].kind != AK_For &&
            state->nodes[first_deferred_node].kind != AK_Return &&
            state->nodes[first_deferred_node].kind != AK_Break &&
            state->nodes[first_deferred_node].kind != AK_Continue &&
            state->nodes[first_deferred_node].kind != AK_Defer) {
            for (u32 i = first_deferred_node + 1; i < array_count(state->nodes);
                 ++i) {
                if (ast_node_is_block_statement(&state->nodes[i])) {
                    deferred_statement = i;
                }
            }
        }
        state->nodes[defer_node].a = deferred_statement;
        return true;
    }

    if (state->token.kind == TK_assert) {
        u32 assert_token_index = state->token.token_index;
        u32 condition_node     = 0;
        u32 message_node       = U32_MAX;
        if (!ast_next_token(state)) {
            return error_0201_missing_value(
                state->token.source,
                ast_token_span(state, &state->token),
                state->token.kind);
        }
        bool previous_boundary          = state->allow_statement_boundary;
        state->allow_statement_boundary = true;
        if (!ast_parse_expr(state, &condition_node)) {
            state->allow_statement_boundary = previous_boundary;
            return false;
        }
        state->allow_statement_boundary = previous_boundary;

        bool has_message                = state->token.kind == TK_Comma;
        if (!has_message && ast_peek_kind_at(state, 0) == TK_Comma) {
            if (!ast_expect_token(state, TK_Comma)) {
                return false;
            }
            has_message = true;
        }
        if (has_message) {
            while (state->token.kind == TK_Comma) {
                if (!ast_next_token(state)) {
                    return false;
                }
            }
            previous_boundary               = state->allow_statement_boundary;
            state->allow_statement_boundary = true;
            if (!ast_parse_expr(state, &message_node)) {
                state->allow_statement_boundary = previous_boundary;
                return false;
            }
            state->allow_statement_boundary = previous_boundary;
        }

        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_Assert,
                                 .token_index = assert_token_index,
                                 .a           = condition_node,
                                 .b           = message_node,
                             },
                             NULL);
    }

    if (state->token.kind == TK_break || state->token.kind == TK_again) {
        AstKind kind = state->token.kind == TK_break ? AK_Break : AK_Continue;
        u32     token_index = state->token.token_index;
        u32     payload     = U32_MAX;
        u32     label       = U32_MAX;
        if (ast_cursor_kind(state) == TK_Dollar) {
            if (!ast_next_token(state) || !ast_next_token(state) ||
                state->token.kind != TK_Symbol) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_Symbol,
                    state->token.kind);
            }
            label = state->token.value.symbol_handle;
        }
        if (kind == AK_Break && ast_cursor_kind(state) == TK_on) {
            if (!ast_next_token(state)) {
                return false;
            }
            u32  on_node       = 0;
            bool unconditional = false;
            if (!ast_parse_break_on_expr(
                    state, token_index, label, &unconditional, &on_node)) {
                return false;
            }
            if (unconditional) {
                ASSERT(state->nodes[on_node].kind == AK_BreakExpr,
                       "Expected unconditional break expression");
                return ast_emit_node(state,
                                     (AstNode){
                                         .kind        = AK_Break,
                                         .token_index = token_index,
                                         .a           = state->nodes[on_node].a,
                                         .b           = label,
                                     },
                                     NULL);
            }
            return ast_emit_node(state,
                                 (AstNode){
                                     .kind        = AK_Statement,
                                     .token_index = token_index,
                                     .a           = on_node,
                                 },
                                 NULL);
        }
        if (kind == AK_Break &&
            ast_token_starts_expression(ast_cursor_kind(state))) {
            if (!ast_next_token(state)) {
                return false;
            }
            bool previous_boundary          = state->allow_statement_boundary;
            state->allow_statement_boundary = true;
            if (!ast_parse_expr(state, &payload)) {
                state->allow_statement_boundary = previous_boundary;
                return false;
            }
            state->allow_statement_boundary = previous_boundary;
        }
        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = kind,
                                 .token_index = token_index,
                                 .a           = payload,
                                 .b           = label,
                             },
                             NULL);
    }

    if (state->token.kind == TK_return) {
        u32 return_token_index   = state->token.token_index;
        u32 statement_expr_index = 0;
        if (ast_peek_kind_at(state, 0) == TK_RBrace ||
            ast_peek_kind_at(state, 0) == TK_EOF) {
            return ast_emit_node(state,
                                 (AstNode){
                                     .kind        = AK_Return,
                                     .token_index = return_token_index,
                                     .a           = U32_MAX,
                                 },
                                 NULL);
        }
        if (!ast_next_token(state)) {
            return error_0201_missing_value(
                state->token.source,
                ast_token_span(state, &state->token),
                state->token.kind);
        }
        bool previous_boundary          = state->allow_statement_boundary;
        state->allow_statement_boundary = true;
        if (!ast_parse_expr(state, &statement_expr_index)) {
            state->allow_statement_boundary = previous_boundary;
            return false;
        }
        state->allow_statement_boundary = previous_boundary;

        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_Return,
                                 .token_index = return_token_index,
                                 .a           = statement_expr_index,
                             },
                             NULL);
    }

    if (state->token.kind == TK_LParen || state->token.kind == TK_LBrace) {
        u32 cursor = state->token.token_index;
        if (ast_skip_balanced_tokens(
                state,
                &cursor,
                state->token.kind,
                state->token.kind == TK_LParen ? TK_RParen : TK_RBrace) &&
            (ast_kind_at_stream_index(state, cursor) == TK_Colon ||
             ast_kind_at_stream_index(state, cursor) == TK_Equal)) {
            return ast_parse_destructure(state, NULL);
        }
    }

    if (state->token.kind == TK_LBrace) {
        return ast_parse_nested_block(state, NULL);
    }

    if (state->token.kind == TK_for) {
        return ast_parse_for(state, NULL);
    }

    if (ast_symbol_starts_bind(state)) {
        if (ast_symbol_starts_variable(state)) {
            return ast_parse_variable(state, NULL);
        }
        bool previous_boundary          = state->allow_statement_boundary;
        state->allow_statement_boundary = true;
        bool ok                         = ast_parse_bind(state, NULL);
        state->allow_statement_boundary = previous_boundary;
        return ok;
    }

    if (ast_symbol_starts_variable(state)) {
        return ast_parse_variable(state, NULL);
    }

    ErrorSpan bare_destructure_span = {0};
    if (ast_symbol_starts_bare_tuple_destructure(state,
                                                 &bare_destructure_span)) {
        return error_0206_tuple_destructure_requires_parens(
            state->lexer->source, bare_destructure_span);
    }

    u32 statement_expr_index        = 0;
    u32 statement_token             = state->token.token_index;

    bool previous_boundary          = state->allow_statement_boundary;
    state->allow_statement_boundary = true;
    if (!ast_parse_expr(state, &statement_expr_index)) {
        state->allow_statement_boundary = previous_boundary;
        return false;
    }
    state->allow_statement_boundary = previous_boundary;

    if (ast_cursor_starts_binding_operator(state)) {
        return error_0206_invalid_binding_target(
            state->lexer->source, ast_token_span(state, &state->token));
    }

    return ast_emit_node(state,
                         (AstNode){
                             .kind        = AK_Statement,
                             .token_index = statement_token,
                             .a           = statement_expr_index,
                         },
                         NULL);
}

internal bool ast_parse_module_ref_after_use(AstParseState* state,
                                             u32*           out_node)
{
    ASSERT(state->token.kind == TK_use, "Expected 'use' token");
    AstToken use_token = state->token;

    if (!ast_next_token(state)) {
        return error_0205_expected_declaration_or_expression(
            state->lexer->source,
            ast_token_span(state, &use_token),
            TK_EOF,
            "Expected a module expression after 'use', but found end of file");
    }
    if (state->token.kind == TK_Colon) {
        return error_0209_reserved_keyword_binding_name(
            state->lexer->source, ast_token_span(state, &use_token), s("use"));
    }

    AstToken path_token = state->token;
    Array(u32) symbols  = NULL;
    if (!ast_parse_module_path_symbols(state, &symbols)) {
        array_free(symbols);
        return false;
    }

    u32 first_symbol = (u32)array_count(state->module_path_symbols);
    for (u32 i = 0; i < array_count(symbols); ++i) {
        array_push(state->module_path_symbols, symbols[i]);
    }

    u32 module_path_index = (u32)array_count(state->module_paths);
    array_push(state->module_paths,
               (AstModulePath){
                   .first_symbol = first_symbol,
                   .symbol_count = (u32)array_count(symbols),
               });
    array_free(symbols);

    return ast_emit_node(state,
                         (AstNode){
                             .kind        = AK_ModRef,
                             .token_index = path_token.token_index,
                             .a           = module_path_index,
                         },
                         out_node);
}

internal bool ast_parse_use(AstParseState* state,
                            u32*           out_node,
                            u8             flags,
                            bool           bare_symbol_is_module_path)
{
    ASSERT(state->token.kind == TK_use, "Expected 'use' token");
    AstToken use_token = state->token;

    if (!ast_next_token(state)) {
        return error_0205_expected_declaration_or_expression(
            state->lexer->source,
            ast_token_span(state, &use_token),
            TK_EOF,
            "Expected a module expression after 'use', but found end of file");
    }
    if (state->token.kind == TK_Colon) {
        return error_0209_reserved_keyword_binding_name(
            state->lexer->source, ast_token_span(state, &use_token), s("use"));
    }

    if (state->token.kind == TK_Symbol &&
        (bare_symbol_is_module_path || (flags & ANF_Public) ||
         ast_peek_kind_at(state, 0) == TK_Dot ||
         ast_peek_kind_at(state, 0) == TK_LBrace)) {
        AstToken path_token = state->token;
        Array(u32) symbols  = NULL;
        if (!ast_parse_module_path_symbols(state, &symbols)) {
            array_free(symbols);
            return false;
        }

        if (ast_peek_kind_at(state, 0) == TK_LBrace) {
            if (!ast_expect_token(state, TK_LBrace) || !ast_next_token(state)) {
                array_free(symbols);
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &path_token),
                    TK_Symbol,
                    TK_EOF);
            }
            if (state->token.kind == TK_RBrace) {
                array_free(symbols);
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_Symbol,
                    state->token.kind);
            }
            bool ok = ast_parse_grouped_use_entries(
                state, use_token.token_index, flags, &symbols);
            array_free(symbols);
            return ok;
        }

        bool ok = ast_emit_use_from_symbols(state,
                                            use_token.token_index,
                                            path_token.token_index,
                                            symbols,
                                            (u32)array_count(symbols),
                                            flags,
                                            out_node);
        array_free(symbols);
        return ok;
    }

    u32  module_node                = 0;
    bool previous_boundary          = state->allow_statement_boundary;
    state->allow_statement_boundary = true;
    bool ok                         = ast_parse_expr(state, &module_node);
    state->allow_statement_boundary = previous_boundary;
    if (!ok) {
        return false;
    }

    return ast_emit_node(state,
                         (AstNode){
                             .kind        = AK_Use,
                             .flags       = flags,
                             .token_index = use_token.token_index,
                             .a           = module_node,
                         },
                         out_node);
}

internal bool ast_parse_module_path_symbols(AstParseState* state,
                                            Array(u32) * out_symbols)
{
    if (state->token.kind != TK_Symbol) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_Symbol,
                                         state->token.kind);
    }

    for (;;) {
        array_push(*out_symbols, state->token.value.symbol_handle);
        if (ast_peek_kind_at(state, 0) != TK_Dot) {
            break;
        }
        if (!ast_expect_token(state, TK_Dot) || !ast_next_token(state) ||
            state->token.kind != TK_Symbol) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_Symbol,
                state->token.kind);
        }
    }

    return true;
}

internal bool ast_emit_use_from_symbols(AstParseState* state,
                                        u32            use_token_index,
                                        u32            path_token_index,
                                        const u32*     symbols,
                                        u32            symbol_count,
                                        u8             flags,
                                        u32*           out_node)
{
    u32 first_symbol = (u32)array_count(state->module_path_symbols);
    for (u32 i = 0; i < symbol_count; ++i) {
        array_push(state->module_path_symbols, symbols[i]);
    }

    u32 module_path_index = (u32)array_count(state->module_paths);
    array_push(state->module_paths,
               (AstModulePath){
                   .first_symbol = first_symbol,
                   .symbol_count = symbol_count,
               });

    u32 module_node = 0;
    if (!ast_emit_node(state,
                       (AstNode){
                           .kind        = AK_ModRef,
                           .token_index = path_token_index,
                           .a           = module_path_index,
                       },
                       &module_node)) {
        return false;
    }

    return ast_emit_node(state,
                         (AstNode){
                             .kind        = AK_Use,
                             .flags       = flags,
                             .token_index = use_token_index,
                             .a           = module_node,
                         },
                         out_node);
}

internal bool ast_parse_grouped_use_entries(AstParseState* state,
                                            u32            use_token_index,
                                            u8             flags,
                                            Array(u32) * prefix_symbols)
{
    for (;;) {
        if (state->token.kind != TK_Symbol) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_Symbol,
                state->token.kind);
        }

        AstToken path_token   = state->token;
        usize    prefix_count = array_count(*prefix_symbols);
        if (!ast_parse_module_path_symbols(state, prefix_symbols)) {
            return false;
        }

        if (ast_peek_kind_at(state, 0) == TK_LBrace) {
            if (!ast_expect_token(state, TK_LBrace) || !ast_next_token(state)) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &path_token),
                    TK_Symbol,
                    TK_EOF);
            }
            if (state->token.kind == TK_RBrace) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_Symbol,
                    state->token.kind);
            }
            if (!ast_parse_grouped_use_entries(
                    state, use_token_index, flags, prefix_symbols)) {
                return false;
            }
        } else if (!ast_emit_use_from_symbols(state,
                                              use_token_index,
                                              path_token.token_index,
                                              *prefix_symbols,
                                              (u32)array_count(*prefix_symbols),
                                              flags,
                                              NULL)) {
            return false;
        }

        __array_count(*prefix_symbols) = prefix_count;

        TokenKind next                 = ast_peek_kind_at(state, 0);
        if (next == TK_EOF) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_RBrace,
                TK_EOF);
        }
        if (!ast_next_token(state)) {
            return false;
        }
        if (state->token.kind == TK_RBrace) {
            return true;
        }
    }
}

internal bool ast_parse_top_level_item(AstParseState* state);

internal bool ast_parse_top_level_on_condition(AstParseState* state,
                                               AstToken       on_token,
                                               u32*           out_string_index,
                                               bool*          out_is_negated)
{
    if (!ast_next_token(state)) {
        return error_0201_missing_value(
            state->lexer->source, ast_token_span(state, &on_token), TK_on);
    }

    bool is_negated = false;
    if (state->token.kind == TK_Bang) {
        is_negated = true;
        if (!ast_next_token(state)) {
            return error_0203_expected_token(state->lexer->source,
                                             ast_token_span(state, &on_token),
                                             TK_String,
                                             TK_EOF);
        }
    }

    if (state->token.kind != TK_String) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_String,
                                         state->token.kind);
    }
    *out_string_index = state->token.value.string_index;
    *out_is_negated   = is_negated;
    return true;
}

internal bool ast_parse_block_on(AstParseState* state, u32* out_node)
{
    ASSERT(state->token.kind == TK_on, "Expected 'on' token");
    AstToken on_token     = state->token;
    u32      string_index = U32_MAX;
    bool     is_negated   = false;
    if (!ast_parse_top_level_on_condition(
            state, on_token, &string_index, &is_negated)) {
        return false;
    }

    if (!ast_next_token(state)) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_LBrace,
                                         TK_EOF);
    }
    if (state->token.kind != TK_LBrace) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_LBrace,
                                         state->token.kind);
    }

    u32 on_node = 0;
    if (!ast_emit_node(state,
                       (AstNode){
                           .kind        = AK_TopOn,
                           .token_index = on_token.token_index,
                       },
                       &on_node)) {
        return false;
    }

    u32 body_node = 0;
    if (!ast_parse_nested_block(state, &body_node)) {
        return false;
    }

    u32 info_index = (u32)array_count(state->top_ons);
    array_push(state->top_ons,
               (AstTopOnInfo){
                   .string_index    = string_index,
                   .body_node_index = body_node,
                   .is_negated      = is_negated,
                   .is_assert       = false,
                   .is_statement    = true,
               });
    state->nodes[on_node].a = info_index;
    if (out_node) {
        *out_node = on_node;
    }
    return true;
}

internal bool ast_parse_top_level_on(AstParseState* state, u32* out_node)
{
    ASSERT(state->token.kind == TK_on, "Expected 'on' token");
    AstToken on_token     = state->token;
    u32      string_index = U32_MAX;
    bool     is_negated   = false;
    if (!ast_parse_top_level_on_condition(
            state, on_token, &string_index, &is_negated)) {
        return false;
    }

    if (!ast_next_token(state)) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_LBrace,
                                         TK_EOF);
    }
    if (state->token.kind != TK_LBrace) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_LBrace,
                                         state->token.kind);
    }

    u32 top_on_node = 0;
    if (!ast_emit_node(state,
                       (AstNode){
                           .kind        = AK_TopOn,
                           .token_index = on_token.token_index,
                       },
                       &top_on_node)) {
        return false;
    }

    AstToken block_open        = state->token;
    u32      block_token_index = state->token.token_index;
    u32      block_index       = 0;
    if (!ast_emit_node(state,
                       (AstNode){
                           .kind        = AK_Block,
                           .token_index = block_token_index,
                       },
                       &block_index)) {
        return false;
    }
    u32 first_item = (u32)array_count(state->nodes);

    if (!ast_next_token(state)) {
        return error_0203_expected_closing_token(
            state->lexer->source,
            ast_token_span(state, &state->token),
            TK_RBrace,
            TK_EOF,
            ast_token_span(state, &block_open));
    }

    while (state->token.kind != TK_RBrace) {
        bool previous_boundary          = state->allow_statement_boundary;
        state->allow_statement_boundary = true;
        bool ok                         = ast_parse_top_level_item(state);
        state->allow_statement_boundary = previous_boundary;
        if (!ok) {
            return false;
        }

        if (!ast_next_token(state)) {
            return error_0203_expected_closing_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_RBrace,
                TK_EOF,
                ast_token_span(state, &block_open));
        }
    }

    u32 top_on_index = (u32)array_count(state->top_ons);
    array_push(state->top_ons,
               (AstTopOnInfo){
                   .string_index    = string_index,
                   .body_node_index = block_index,
                   .is_negated      = is_negated,
                   .is_assert       = false,
               });
    state->nodes[top_on_node].a = top_on_index;
    state->nodes[block_index].a = first_item;
    state->nodes[block_index].b = (u32)array_count(state->nodes);
    if (out_node) {
        *out_node = top_on_node;
    }
    return true;
}

internal bool ast_parse_top_level_assert_on(AstParseState* state, u32* out_node)
{
    ASSERT(state->token.kind == TK_assert, "Expected 'assert' token");
    AstToken assert_token = state->token;

    if (!ast_next_token(state)) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &assert_token),
                                         TK_on,
                                         TK_EOF);
    }
    if (state->token.kind != TK_on) {
        return error_0204_unexpected_token_ex(
            state->lexer->source,
            ast_token_span(state, &state->token),
            state->token.kind,
            "Top-level assertions are written as `assert on \"key\"`.",
            "Move runtime assertions inside a function body.");
    }

    AstToken on_token     = state->token;
    u32      string_index = U32_MAX;
    bool     is_negated   = false;
    if (!ast_parse_top_level_on_condition(
            state, on_token, &string_index, &is_negated)) {
        return false;
    }

    u32 top_on_node = 0;
    if (!ast_emit_node(state,
                       (AstNode){
                           .kind        = AK_TopOn,
                           .token_index = assert_token.token_index,
                       },
                       &top_on_node)) {
        return false;
    }

    u32 block_index = 0;
    if (!ast_emit_node(state,
                       (AstNode){
                           .kind        = AK_Block,
                           .token_index = assert_token.token_index,
                       },
                       &block_index)) {
        return false;
    }

    u32 top_on_index = (u32)array_count(state->top_ons);
    array_push(state->top_ons,
               (AstTopOnInfo){
                   .string_index    = string_index,
                   .body_node_index = block_index,
                   .is_negated      = is_negated,
                   .is_assert       = true,
               });

    state->nodes[top_on_node].a = top_on_index;
    state->nodes[block_index].a = (u32)array_count(state->nodes);
    state->nodes[block_index].b = (u32)array_count(state->nodes);
    if (out_node) {
        *out_node = top_on_node;
    }
    return true;
}

internal bool
ast_impl_member_looks_like_top_level_type_decl(const AstParseState* state)
{
    u32 cursor = state->token.token_index;
    if (ast_kind_at_stream_index(state, cursor) == TK_pub) {
        cursor++;
    }
    if (ast_kind_at_stream_index(state, cursor) != TK_Symbol ||
        ast_kind_at_stream_index(state, cursor + 1) != TK_Colon ||
        ast_kind_at_stream_index(state, cursor + 2) != TK_Colon) {
        return false;
    }

    TokenKind value_kind = ast_kind_at_stream_index(state, cursor + 3);
    return value_kind == TK_trait || value_kind == TK_plex ||
           value_kind == TK_union || value_kind == TK_enum;
}

internal bool
ast_parse_impl(AstParseState* state, u32* out_node, AstNodeFlag flags)
{
    ASSERT(state->token.kind == TK_impl, "Expected 'impl' token");
    AstToken impl_token      = state->token;

    u32 generic_params_index = U32_MAX;
    if (ast_peek_kind_at(state, 0) == TK_LBracket &&
        ast_peek_kind_at(state, 1) != TK_RBracket) {
        if (!ast_parse_optional_generic_params(state, &generic_params_index)) {
            return false;
        }
    }
    if (!ast_next_token(state)) {
        return error_0201_missing_value(
            state->lexer->source, ast_token_span(state, &impl_token), TK_impl);
    }

    u32 trait_type  = U32_MAX;
    u32 target_type = 0;
    if (!ast_parse_type(state, &target_type)) {
        return false;
    }

    if (ast_peek_kind_at(state, 0) == TK_for) {
        trait_type = target_type;
        if (!ast_next_token(state) || !ast_next_token(state)) {
            return error_0201_missing_value(state->lexer->source,
                                            ast_token_span(state, &impl_token),
                                            TK_for);
        }
        if (!ast_parse_type(state, &target_type)) {
            return false;
        }
    }

    u32 first_constraint = U32_MAX;
    u32 constraint_count = 0;
    if (!ast_parse_optional_where_constraints(
            state, &first_constraint, &constraint_count)) {
        return false;
    }

    if (!ast_next_token(state) || state->token.kind != TK_LBrace) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_LBrace,
                                         state->token.kind);
    }

    u32 impl_node = 0;
    if (!ast_emit_node(state,
                       (AstNode){
                           .kind        = AK_Impl,
                           .flags       = (u8)flags,
                           .token_index = impl_token.token_index,
                       },
                       &impl_node)) {
        return false;
    }

    AstToken block_open  = state->token;
    u32      block_index = 0;
    if (!ast_emit_node(state,
                       (AstNode){
                           .kind        = AK_Block,
                           .token_index = state->token.token_index,
                       },
                       &block_index)) {
        return false;
    }
    u32 first_item = (u32)array_count(state->nodes);

    if (!ast_next_token(state)) {
        return error_0203_expected_closing_token(
            state->lexer->source,
            ast_token_span(state, &state->token),
            TK_RBrace,
            TK_EOF,
            ast_token_span(state, &block_open));
    }

    while (state->token.kind != TK_RBrace) {
        if (ast_impl_member_looks_like_top_level_type_decl(state)) {
            return error_0203_expected_closing_token_before(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_RBrace,
                ast_token_span(state, &block_open));
        }

        bool previous_boundary          = state->allow_statement_boundary;
        state->allow_statement_boundary = true;
        bool ok                         = ast_parse_top_level_item(state);
        state->allow_statement_boundary = previous_boundary;
        if (!ok) {
            return false;
        }

        if (!ast_next_token(state)) {
            return error_0203_expected_closing_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_RBrace,
                TK_EOF,
                ast_token_span(state, &block_open));
        }
    }

    u32 impl_index = (u32)array_count(state->impls);
    array_push(state->impls,
               (AstImplInfo){
                   .trait_type_node_index  = trait_type,
                   .target_type_node_index = target_type,
                   .body_node_index        = block_index,
                   .generic_params_index   = generic_params_index,
                   .first_constraint       = first_constraint,
                   .constraint_count       = constraint_count,
               });
    state->nodes[impl_node].a   = impl_index;
    state->nodes[block_index].a = first_item;
    state->nodes[block_index].b = (u32)array_count(state->nodes);
    if (out_node) {
        *out_node = impl_node;
    }
    return true;
}

internal bool ast_current_symbol_is_cstr(const AstParseState* state, cstr name)
{
    if (state->token.kind != TK_Symbol) {
        return false;
    }
    return string_eq_cstr(
        lex_symbol(state->lexer, state->token.value.symbol_handle), name);
}

internal bool ast_parse_test_decl(AstParseState* state)
{
    ASSERT(ast_current_symbol_is_cstr(state, "test"), "Expected `test` symbol");
    AstToken test_token = state->token;

    if (!ast_next_token(state)) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &test_token),
                                         TK_LBrace,
                                         TK_EOF);
    }

    bool is_decl_block = false;
    if (state->token.kind == TK_String) {
        if (!ast_next_token(state)) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_LBrace,
                TK_EOF);
        }
    } else if (state->token.kind == TK_LBrace) {
        is_decl_block = true;
    } else {
        return error_0204_unexpected_token(
            state->lexer->source,
            ast_token_span(state, &state->token),
            state->token.kind,
            "Expected a string literal or block after `test`");
    }

    if (state->token.kind != TK_LBrace) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_LBrace,
                                         state->token.kind);
    }

    u32 brace_depth = 1;
    while (ast_next_token(state)) {
        if (state->token.kind == TK_LBrace) {
            brace_depth += 1;
        } else if (is_decl_block && brace_depth == 1 &&
                   state->token.kind == TK_pub) {
            return error_0204_unexpected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                state->token.kind,
                "`pub` is not valid inside a test-only declaration block");
        } else if (state->token.kind == TK_RBrace) {
            brace_depth -= 1;
            if (brace_depth == 0) {
                return true;
            }
        }
    }

    return error_0203_expected_token(state->lexer->source,
                                     ast_token_span(state, &test_token),
                                     TK_RBrace,
                                     TK_EOF);
}

// Build entries use pragma metadata: they have no runtime representation.
internal bool ast_parse_build_entry(AstParseState* state)
{
    if (state->token.kind == TK_on) {
        return ast_parse_top_level_on(state, NULL);
    }
    AstToken key      = state->token;
    bool     path     = ast_current_symbol_is_cstr(state, "library_path");
    bool     define   = ast_current_symbol_is_cstr(state, "define");
    bool     windowed = ast_current_symbol_is_cstr(state, "windowed");
    if (!path && !define && !windowed) {
        return error_0204_unexpected_token(state->lexer->source,
                                           ast_token_span(state, &key),
                                           key.kind,
                                           "Unknown build setting");
    }
    if (!ast_expect_token(state, TK_Colon) || !ast_next_token(state)) {
        return false;
    }
    AstPragmaParam param       = {.token_index = state->token.token_index};
    bool           environment = path && state->token.kind == TK_Dollar;
    if (windowed &&
        (state->token.kind == TK_yes || state->token.kind == TK_no)) {
        param.kind       = APPK_Bool;
        param.bool_value = state->token.kind == TK_yes;
    } else if (path && state->token.kind == TK_String) {
        param.kind        = APPK_String;
        param.value_index = state->token.value.string_index;
    } else if (define && state->token.kind == TK_Symbol) {
        param.kind        = APPK_String;
        param.value_index = (u32)array_count(state->lexer->strings);
        array_push(state->lexer->strings,
                   lex_symbol(state->lexer, state->token.value.symbol_handle));
    } else if (environment) {
        usize start = state->token.offset;
        usize end   = start + 1;
        if (!ast_expect_token(state, TK_Symbol) || state->token.offset != end) {
            return error_0204_unexpected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                state->token.kind,
                "Expected an environment variable immediately after '$'");
        }
        end = lex_token_end_offset(
            state->lexer, &state->lexer->tokens[state->token.token_index]);
        while (state->token.token_index + 1 <
               array_count(state->lexer->tokens)) {
            const Token* next =
                &state->lexer->tokens[state->token.token_index + 1];
            if (next->offset != end || next->kind == TK_RBrace ||
                next->kind == TK_EOF) {
                break;
            }
            if (!ast_next_token(state)) {
                break;
            }
            end = lex_token_end_offset(
                state->lexer, &state->lexer->tokens[state->token.token_index]);
        }
        param.kind        = APPK_String;
        param.value_index = (u32)array_count(state->lexer->strings);
        array_push(state->lexer->strings,
                   ((string){.data  = state->lexer->source.source.data + start,
                             .count = end - start}));
    } else {
        return error_0204_unexpected_token(
            state->lexer->source,
            ast_token_span(state, &state->token),
            state->token.kind,
            "Expected a build value: library_path takes a quoted path or "
            "$ENV/path, define takes a name, windowed takes yes/no");
    }
    u32 index = (u32)array_count(state->pragmas);
    array_push(
        state->pragmas,
        ((AstPragmaInfo){.symbol_handle = key.value.symbol_handle,
                         .first_param = (u32)array_count(state->pragma_params),
                         .param_count = 1,
                         .build_entry = true,
                         .environment_path = environment}));
    array_push(state->pragma_params, param);
    return ast_emit_node(state,
                         (AstNode){.kind        = AK_Pragma,
                                   .token_index = key.token_index,
                                   .a           = index},
                         NULL);
}

internal bool ast_parse_build(AstParseState* state)
{
    // Retain an empty block as a declaration too.
    u32 index = (u32)array_count(state->pragmas);
    array_push(
        state->pragmas,
        ((AstPragmaInfo){.symbol_handle = state->token.value.symbol_handle,
                         .build_entry   = true}));
    ast_emit_node(state,
                  (AstNode){.kind        = AK_Pragma,
                            .token_index = state->token.token_index,
                            .a           = index},
                  NULL);
    if (!ast_expect_token(state, TK_LBrace)) {
        return false;
    }
    state->in_build_config = true;
    while (ast_next_token(state)) {
        if (state->token.kind == TK_RBrace) {
            state->in_build_config = false;
            return true;
        }
        if (!ast_parse_build_entry(state)) {
            return false;
        }
    }
    return error_0203_expected_token(state->lexer->source,
                                     ast_token_span(state, &state->token),
                                     TK_RBrace,
                                     TK_EOF);
}

internal bool ast_parse_top_level_item(AstParseState* state)
{
    if (state->in_build_config) {
        return ast_parse_build_entry(state);
    }
    if (ast_current_symbol_is_cstr(state, "build") &&
        ast_peek_kind_at(state, 0) == TK_LBrace) {
        return ast_parse_build(state);
    }
    bool is_public = false;
    if (state->token.kind == TK_pub) {
        is_public = true;
        if (!ast_next_token(state)) {
            return error_0205_expected_declaration_or_expression(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_EOF,
                "Expected a top-level binding after 'pub', but found end of "
                "file");
        }
    }

    switch (state->token.kind) {
    case TK_ffi:
    case TK_intrinsic:
        return ast_parse_declaration(
            state, NULL, true, is_public ? ANF_Public : ANF_None);
    case TK_use:
        return ast_parse_use(state, NULL, is_public ? ANF_Public : 0, true);
    case TK_on:
        if (is_public) {
            return error_0204_unexpected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                state->token.kind,
                "Expected a symbol to start a "
                "public binding");
        }
        return ast_parse_top_level_on(state, NULL);
    case TK_assert:
        if (is_public) {
            return error_0204_unexpected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                state->token.kind,
                "Top-level assertions cannot be public");
        }
        return ast_parse_top_level_assert_on(state, NULL);
    case TK_pragma:
        if (is_public) {
            return error_0204_unexpected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                state->token.kind,
                "Pragma statements cannot be public");
        }
        return ast_parse_pragma(state, NULL);
    case TK_impl:
        return ast_parse_impl(state, NULL, is_public ? ANF_Public : ANF_None);
    case TK_Symbol:
        if (ast_current_symbol_is_cstr(state, "test") &&
            ast_peek_kind_at(state, 0) != TK_Colon) {
            if (is_public) {
                return error_0204_unexpected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    state->token.kind,
                    ast_peek_kind_at(state, 0) == TK_LBrace
                        ? "Test-only declaration blocks cannot be public"
                        : "Source test declarations cannot be public");
            }
            return ast_parse_test_decl(state);
        }
        if (ast_peek_kind_at(state, 0) != TK_Colon) {
            break;
        }
        if (ast_symbol_starts_bind(state)) {
            u32 bind_index = 0;
            if (!ast_parse_bind(state, &bind_index)) {
                return false;
            }
            if (is_public) {
                ast_set_flag(&state->nodes[bind_index], ANF_Public);
            }
            return true;
        }
        {
            u32 variable_index = 0;
            if (!ast_parse_variable(state, &variable_index)) {
                return false;
            }
            if (is_public) {
                ast_set_flag(&state->nodes[variable_index], ANF_Public);
            }
            return true;
        }
    default:
        break;
    }

    if (is_public) {
        return error_0204_unexpected_token(state->lexer->source,
                                           ast_token_span(state, &state->token),
                                           state->token.kind,
                                           "Expected a symbol to start a "
                                           "public binding");
    }

    if (!ast_parse_expr(state, NULL)) {
        return false;
    }

    if (ast_peek_token(state)) {
        error_0204_unexpected_token(state->lexer->source,
                                    ast_token_span(state, &state->token),
                                    state->token.kind,
                                    "Expected a symbol to start a binding");
    } else {
        AstToken eof = {
            .kind        = TK_EOF,
            .source      = state->lexer->source,
            .offset      = state->lexer->source.source.count,
            .token_index = (u32)array_count(state->lexer->tokens),
        };
        error_0204_unexpected_token(state->lexer->source,
                                    ast_token_span(state, &eof),
                                    eof.kind,
                                    "Expected a symbol to start a binding");
    }
    return false;
}

//------------------------------------------------------------------------------
// Parse one function block body as a sequence of statements.

internal bool ast_parse_fn_block(AstParseState* state, u32 fn_start_index)
{
    ASSERT(state->token.kind == TK_LBrace, "Expected '{' token for fn block");

    AstToken block_open = state->token;
    if (!ast_next_token(state)) {
        return error_0203_expected_closing_token(
            state->lexer->source,
            ast_token_span(state, &state->token),
            TK_RBrace,
            TK_EOF,
            ast_token_span(state, &block_open));
    }

    while (state->token.kind != TK_RBrace) {
        if (!ast_parse_block_statement(state)) {
            return false;
        }

        if (!ast_next_token(state)) {
            return error_0203_expected_closing_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_RBrace,
                TK_EOF,
                ast_token_span(state, &block_open));
        }

        if (state->token.kind == TK_RBrace) {
            break;
        }
    }

    UNUSED(fn_start_index);
    return true;
}

//------------------------------------------------------------------------------
// Parses a declaration of the form `fn (...) => <expression>` or
// `fn (...) -> <type> { ... }`.
//
// Emits the node sequence:
//      f -> AK_FnStart(d,g)
//      <expression nodes>
//      g -> AK_FnEnd(d,f)
//      d -> AK_FnDef(f,0)
//
bool ast_parse_declaration(AstParseState* state,
                           u32*           out_node,
                           bool           allow_ffi_block,
                           AstNodeFlag    flags)
{
    if (state->token.kind == TK_use) {
        return ast_parse_module_ref_after_use(state, out_node);
    }

    if (state->token.kind == TK_trait) {
        UNUSED(allow_ffi_block);
        return ast_parse_trait(state, out_node);
    }

    if (state->token.kind == TK_ffi || state->token.kind == TK_intrinsic) {
        AstToken decl_token   = state->token;
        bool     is_intrinsic = state->token.kind == TK_intrinsic;

        if (!ast_next_token(state)) {
            return error_0201_missing_value(state->lexer->source,
                                            ast_token_span(state, &decl_token),
                                            decl_token.kind);
        }

        u32 library_node_index = U32_MAX;
        if (is_intrinsic) {
            if (state->token.kind != TK_String) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_String,
                    state->token.kind);
            }
        } else {
            bool old_stop_before_ffi_name = state->stop_before_ffi_name;
            state->stop_before_ffi_name   = true;
            bool parsed_library = ast_parse_expr(state, &library_node_index);
            state->stop_before_ffi_name = old_stop_before_ffi_name;
            if (!parsed_library) {
                return false;
            }
        }

        if (state->token.kind == TK_LBrace) {
            if (!allow_ffi_block && out_node != NULL) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_Symbol,
                    state->token.kind);
            }

            if (state->token_index == state->token.token_index &&
                !ast_next_token(state)) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_RBrace,
                    TK_EOF);
            }
            if (!ast_next_token(state)) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_RBrace,
                    TK_EOF);
            }

            while (state->token.kind != TK_RBrace) {
                if (state->token.kind == TK_FatArrow) {
                    return error_0203_expected_token_ex(
                        state->lexer->source,
                        ast_token_span(state, &state->token),
                        TK_ThinArrow,
                        state->token.kind,
                        "FFI signatures use `->` for return types; `=>` starts "
                        "an expression function body.",
                        "Write `name (...) -> T` inside an `ffi` block.");
                }
                AstNodeFlag entry_flags = flags;
                if (state->token.kind == TK_pub) {
                    entry_flags |= ANF_Public;
                    if (state->token_index == state->token.token_index &&
                        !ast_next_token(state)) {
                        return error_0203_expected_token(
                            state->lexer->source,
                            ast_token_span(state, &state->token),
                            TK_Symbol,
                            TK_EOF);
                    }
                    if (!ast_next_token(state)) {
                        return error_0203_expected_token(
                            state->lexer->source,
                            ast_token_span(state, &state->token),
                            TK_Symbol,
                            TK_EOF);
                    }
                }
                if (state->token.kind != TK_Symbol) {
                    return error_0203_expected_token(
                        state->lexer->source,
                        ast_token_span(state, &state->token),
                        TK_Symbol,
                        state->token.kind);
                }

                u32 symbol_handle         = state->token.value.symbol_handle;
                u32 symbol_token_index    = state->token.token_index;
                u32 foreign_symbol_handle = symbol_handle;
                u32 foreign_symbol_token_index = state->token.token_index;
                if (state->token_index == state->token.token_index &&
                    !ast_next_token(state)) {
                    return error_0203_expected_token(
                        state->lexer->source,
                        ast_token_span(state, &state->token),
                        TK_LParen,
                        TK_EOF);
                }
                if (!ast_next_token(state)) {
                    return error_0203_expected_token(
                        state->lexer->source,
                        ast_token_span(state, &state->token),
                        TK_LParen,
                        TK_EOF);
                }

                if (state->token.kind == TK_Colon &&
                    ast_peek_kind_at(state, 0) == TK_Colon) {
                    if (!ast_expect_token(state, TK_Colon) ||
                        !ast_next_token(state)) {
                        return error_0203_expected_token(
                            state->lexer->source,
                            ast_token_span(state, &state->token),
                            TK_Symbol,
                            TK_EOF);
                    }
                    if (state->token.kind != TK_Symbol) {
                        return ast_error_ffi_block_expected_signature(
                            state, &state->token);
                    }
                    foreign_symbol_handle = state->token.value.symbol_handle;
                    foreign_symbol_token_index = state->token.token_index;
                    if (state->token_index == state->token.token_index &&
                        !ast_next_token(state)) {
                        return error_0203_expected_token(
                            state->lexer->source,
                            ast_token_span(state, &state->token),
                            TK_LParen,
                            TK_EOF);
                    }
                    if (!ast_next_token(state)) {
                        return error_0203_expected_token(
                            state->lexer->source,
                            ast_token_span(state, &state->token),
                            TK_LParen,
                            TK_EOF);
                    }
                }

                if (state->token.kind != TK_LParen) {
                    if (state->token.kind == TK_Colon ||
                        state->token.kind == TK_Equal) {
                        return ast_error_ffi_block_expected_signature(
                            state, &state->token);
                    }
                    return error_0203_expected_token(
                        state->lexer->source,
                        ast_token_span(state, &state->token),
                        TK_LParen,
                        state->token.kind);
                }
                if (state->token_index == state->token.token_index &&
                    !ast_next_token(state)) {
                    return false;
                }

                u32 signature_index = 0;
                if (!ast_parse_ffi_signature(state, &signature_index)) {
                    return false;
                }

                u32 ffi_index = (u32)array_count(state->ffi_infos);
                array_push(
                    state->ffi_infos,
                    (AstFfiInfo){.library_node_index    = library_node_index,
                                 .symbol_handle         = symbol_handle,
                                 .symbol_token_index    = symbol_token_index,
                                 .foreign_symbol_handle = foreign_symbol_handle,
                                 .foreign_symbol_token_index =
                                     foreign_symbol_token_index,
                                 .signature_index = signature_index});

                if (!ast_emit_node(
                        state,
                        (AstNode){.kind        = AK_FfiDef,
                                  .flags       = entry_flags,
                                  .token_index = decl_token.token_index,
                                  .a           = ffi_index},
                        NULL)) {
                    return false;
                }

                if (!ast_next_token(state)) {
                    return error_0203_expected_token(
                        state->lexer->source,
                        ast_token_span(state, &state->token),
                        TK_RBrace,
                        TK_EOF);
                }
            }

            return true;
        }

        if (state->token.kind != TK_Symbol) {
            if (!is_intrinsic) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_Symbol,
                    state->token.kind);
            }
        }
        u32 symbol_handle      = U32_MAX;
        u32 symbol_token_index = state->token.token_index;
        if (is_intrinsic) {
            string intrinsic_name =
                state->lexer->strings[state->token.value.string_index];
            InternAddResult ignored = {0};
            symbol_handle =
                lex_add_symbol(state->lexer, intrinsic_name, &ignored);
        } else {
            symbol_handle = state->token.value.symbol_handle;
        }
        if (state->token_index == state->token.token_index &&
            !ast_next_token(state)) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_LParen,
                TK_EOF);
        }
        if (!ast_next_token(state)) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_LParen,
                TK_EOF);
        }

        if (state->token.kind != TK_LParen) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_LParen,
                state->token.kind);
        }
        if (state->token_index == state->token.token_index &&
            !ast_next_token(state)) {
            return false;
        }

        u32 signature_index = 0;
        if (!ast_parse_ffi_signature(state, &signature_index)) {
            return false;
        }

        u32 ffi_index = (u32)array_count(state->ffi_infos);
        array_push(
            state->ffi_infos,
            (AstFfiInfo){.library_node_index         = library_node_index,
                         .symbol_handle              = symbol_handle,
                         .symbol_token_index         = symbol_token_index,
                         .foreign_symbol_handle      = symbol_handle,
                         .foreign_symbol_token_index = symbol_token_index,
                         .signature_index            = signature_index});

        return ast_emit_node(state,
                             (AstNode){.kind        = AK_FfiDef,
                                       .flags       = flags,
                                       .token_index = decl_token.token_index,
                                       .a           = ffi_index},
                             out_node);
    }

    // A compound function is a closed list of function-name expressions.
    // Member expressions are emitted normally and their root indices are kept
    // in a compact side table; semantic analysis validates their meaning.
    if (state->token.kind == TK_fn && ast_peek_kind_at(state, 0) == TK_LBrace) {
        AstToken fn_token     = state->token;
        u32      first_member = (u32)array_count(state->compound_fn_members);
        u32      member_count = 0;
        if (!ast_next_token(state) || state->token.kind != TK_LBrace) {
            return false;
        }
        AstToken block_open = state->token;
        if (!ast_next_token(state)) {
            return error_0203_expected_closing_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_RBrace,
                TK_EOF,
                ast_token_span(state, &block_open));
        }
        while (state->token.kind != TK_RBrace) {
            u32  member_node                  = U32_MAX;
            bool old_allow_statement_boundary = state->allow_statement_boundary;
            state->allow_statement_boundary   = true;
            bool parsed_member = ast_parse_expr(state, &member_node);
            state->allow_statement_boundary = old_allow_statement_boundary;
            if (!parsed_member) {
                return false;
            }
            array_push(state->compound_fn_members, member_node);
            member_count++;
            if (!ast_next_token(state)) {
                return error_0203_expected_closing_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_RBrace,
                    TK_EOF,
                    ast_token_span(state, &block_open));
            }
        }
        u32 info_index = (u32)array_count(state->compound_fns);
        array_push(state->compound_fns,
                   (AstCompoundFnInfo){.first_member = first_member,
                                       .member_count = member_count});
        return ast_emit_node(state,
                             (AstNode){.kind        = AK_CompoundFn,
                                       .flags       = flags,
                                       .token_index = fn_token.token_index,
                                       .a           = info_index},
                             out_node);
    }

    // Assume current token is `fn`
    ASSERT(state->token.kind == TK_fn, "Expected 'fn' token for declaration");
    AstToken fn_token        = state->token;
    u32      signature_index = 0;

    if (!ast_parse_fn_signature(state, true, false, &signature_index)) {
        return false;
    }
    if (!ast_next_token(state)) {
        return error_0201_missing_value(state->token.source,
                                        ast_token_span(state, &state->token),
                                        state->token.kind);
    }
    u32 fn_start_index;
    u32 fn_end_index;
    u32 fn_def_index;

    EMIT_NODE(
        AK_FnStart, fn_token.token_index, signature_index, 0, fn_start_index);
    u32 fn_kind = AFK_Expr;

    if (state->token.kind == TK_FatArrow) {
        if (!ast_next_token(state)) {
            return error_0201_missing_value(
                state->token.source,
                ast_token_span(state, &state->token),
                state->token.kind);
        }
        if (!ast_parse_expr(state, NULL)) {
            return false;
        }
    } else if (state->token.kind == TK_LBrace) {
        fn_kind = AFK_Block;
        if (!ast_parse_fn_block(state, fn_start_index)) {
            return false;
        }
    } else {
        return error_0203_expected_token(state->token.source,
                                         ast_token_span(state, &state->token),
                                         TK_FatArrow,
                                         state->token.kind);
    }

    EMIT_NODE(AK_FnEnd, fn_token.token_index, 0, fn_start_index, fn_end_index);
    state->nodes[fn_start_index].b = fn_end_index;

    EMIT_NODE(
        AK_FnDef, fn_token.token_index, fn_start_index, fn_kind, fn_def_index);

    if (out_node) {
        *out_node = fn_def_index;
    }

    return true;
}

internal bool ast_bind_value_looks_like_missing_fn(AstParseState* state)
{
    bool bare_params  = state->token.kind == TK_LParen;
    bool named_params = state->token.kind == TK_Symbol &&
                        ast_peek_kind_at(state, 0) == TK_LParen;
    if (!bare_params && !named_params) {
        return false;
    }

    u32 paren_index =
        bare_params ? state->token.token_index : state->token.token_index + 1;
    if (!ast_skip_balanced_tokens(state, &paren_index, TK_LParen, TK_RParen)) {
        return false;
    }

    if (named_params &&
        ast_kind_at_stream_index(state, paren_index) == TK_LBrace) {
        u32 after = paren_index;
        if (ast_skip_balanced_tokens(state, &after, TK_LBrace, TK_RBrace) &&
            (ast_kind_at_stream_index(state, after) == TK_Colon ||
             ast_kind_at_stream_index(state, after) == TK_Equal)) {
            return false;
        }
    }
    TokenKind next = ast_kind_at_stream_index(state, paren_index);
    return next == TK_LBrace || next == TK_FatArrow || next == TK_ThinArrow;
}

internal bool ast_fn_after_single_colon_looks_like_value(AstParseState* state,
                                                         u32* out_bad_token)
{
    if (state->token.kind != TK_fn || ast_peek_kind_at(state, 0) != TK_LParen) {
        return false;
    }

    u32 cursor = state->token.token_index + 1;
    u32 depth  = 0;
    while (cursor < array_count(state->lexer->tokens)) {
        TokenKind kind = ast_kind_at_stream_index(state, cursor);
        if (kind == TK_LParen) {
            depth++;
        } else if (kind == TK_RParen) {
            if (depth == 0) {
                break;
            }
            depth--;
            if (depth == 0) {
                return false;
            }
        } else if (kind == TK_Colon && depth == 1) {
            // Named parameters are also required in function types. Only a
            // following body distinguishes a misplaced function definition.
            u32 after_type = state->token.token_index;
            if (!ast_skip_type_tokens(state, &after_type)) {
                return false;
            }
            TokenKind next = ast_kind_at_stream_index(state, after_type);
            *out_bad_token = state->token.token_index;
            return next == TK_LBrace || next == TK_FatArrow;
        } else if (kind == TK_EOF) {
            return false;
        }
        cursor++;
    }
    return false;
}

internal bool ast_error_fn_after_single_colon(AstParseState* state,
                                              u32            token_index)
{
    return error_0203_expected_token_ex(
        state->lexer->source,
        ast_span_for_token_index(state, token_index),
        TK_Colon,
        TK_fn,
        "Function values use a binding operator before `fn`, not a type "
        "annotation colon.",
        "Use `:: fn (...) { ... }` for a constant function binding, or `:= fn "
        "(...) { ... }` for a mutable function value.");
}

internal bool ast_error_missing_fn_in_binding_value(AstParseState* state,
                                                    bool is_const_bind)
{
    cstr note = is_const_bind
                    ? "Function values after `::` start with `fn` before the "
                      "parameter list."
                    : "Function values after `:=` start with `fn` before the "
                      "parameter list.";
    cstr help = is_const_bind
                    ? "Did you forget `fn` before the parameter list? Write "
                      "`:: fn (...) { ... }`."
                    : "Did you forget `fn` before the parameter list? Write "
                      "`:= fn (...) { ... }`.";
    return error_0203_expected_token_ex(state->lexer->source,
                                        ast_token_span(state, &state->token),
                                        TK_fn,
                                        state->token.kind,
                                        note,
                                        help);
}

//------------------------------------------------------------------------------
// Parses a binding of the form `<symbol> :: <declaration or expression>`
//
// Emits the node sequence:
//      i -> <declaration or expression>
//      AK_Bind(sym_index, i)
//
bool ast_parse_bind(AstParseState* state, u32* out_node)
{
    // Assume current token is a symbol
    ASSERT(state->token.kind == TK_Symbol, "Expected symbol token for binding");
    AstToken bind_token = state->token;
    u32      type_index = U32_MAX;

    if (!ast_expect_token(state, TK_Colon)) {
        return false;
    }

    if (!ast_peek_token(state)) {
        return error_0205_expected_declaration_or_expression(
            state->token.source,
            ast_token_span(state, &state->token),
            TK_EOF,
            "Expected a declaration or expression after ':', but found end of "
            "file");
    }

    if (state->token.kind == TK_Colon) {
        if (!ast_next_token(state)) {
            return error_0205_expected_declaration_or_expression(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_EOF,
                "Expected a declaration or expression after '::', but found "
                "end of file");
        }
        if (!ast_next_token(state)) {
            return error_0205_expected_declaration_or_expression(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_EOF,
                "Expected a declaration or expression after '::', but found "
                "end of file");
        }
    } else {
        if (!ast_next_token(state)) {
            return error_0205_expected_declaration_or_expression(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_EOF,
                "Expected a type after ':', but found end of file");
        }

        if (!ast_parse_type(state, &type_index)) {
            return false;
        }
        if (!ast_reject_fn_definition_after_type_annotation(
                state, type_index, TK_Colon)) {
            return false;
        }

        if (!ast_expect_token(state, TK_Colon)) {
            return false;
        }

        if (!ast_next_token(state)) {
            return error_0205_expected_declaration_or_expression(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_EOF,
                "Expected a declaration or expression after the type "
                "annotation, but found end of file");
        }
    }

    if (ast_bind_value_looks_like_missing_fn(state)) {
        return ast_error_missing_fn_in_binding_value(state, true);
    }

    bool         starts_type = state->token.kind == TK_plex ||
                               state->token.kind == TK_union ||
                               state->token.kind == TK_enum ||
                               ast_remaining_bind_value_is_type_syntax(state);
    ParsingQuery query = starts_type
                             ? PQ_Invalid
                             : ast_parsing_query_for_token(state->token.kind);
    if (query == PQ_Invalid && !starts_type) {
        return error_0205_expected_declaration_or_expression(
            state->token.source,
            ast_token_span(state, &state->token),
            state->token.kind,
            "Expected a declaration or expression after '::', but "
            "found " STRINGP,
            STRINGV(token_kind_to_string(state->token.kind)));
    }

    AstNode node = {0};
    u32     expr_index;

    if (starts_type) {
        if (!ast_parse_type(state, &expr_index)) {
            return false;
        }
    } else if (query == PQ_Declaration) {
        if (!ast_parse_declaration(state, &expr_index, false, ANF_None)) {
            return false;
        }

    } else {
        if (!ast_parse_expr(state, &expr_index)) {
            return false;
        }
    }

    if (type_index != U32_MAX) {
        AstNode annotated = {
            .kind        = AK_AnnotatedValue,
            .token_index = bind_token.token_index,
            .a           = type_index,
            .b           = expr_index,
        };
        if (!ast_emit_node(state, annotated, &expr_index)) {
            return false;
        }
    }

    node = (AstNode){
        .kind        = AK_Bind,
        .token_index = bind_token.token_index,
        .a           = bind_token.value.symbol_handle,
        .b           = expr_index,
    };

    return ast_emit_node(state, node, out_node);
}

internal bool ast_parse_variable_payload(AstParseState* state,
                                         AstToken       symbol_token,
                                         u32*           out_value_node)
{
    u32 type_index = U32_MAX;

    if (!ast_expect_token(state, TK_Colon)) {
        return false;
    }

    if (!ast_next_token(state)) {
        return error_0205_expected_declaration_or_expression(
            state->token.source,
            ast_token_span(state, &state->token),
            TK_EOF,
            "Expected a type or initializer after ':', but found end of file");
    }

    if (state->token.kind == TK_Equal) {
        if (!ast_next_token(state)) {
            return error_0205_expected_declaration_or_expression(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_EOF,
                "Expected an initializer after ':=', but found end of file");
        }
        if (ast_bind_value_looks_like_missing_fn(state)) {
            return ast_error_missing_fn_in_binding_value(state, false);
        }
        if (ast_variable_initializer_is_array_type_syntax(state)) {
            return error_0210_type_used_as_initializer(
                state->lexer->source,
                ast_token_span(state, &state->token),
                lex_symbol(state->lexer, symbol_token.value.symbol_handle));
        }
        bool previous_boundary          = state->allow_statement_boundary;
        state->allow_statement_boundary = true;
        bool ok                         = ast_parse_expr(state, out_value_node);
        state->allow_statement_boundary = previous_boundary;
        return ok;
    }

    u32 bad_token = U32_MAX;
    if (ast_fn_after_single_colon_looks_like_value(state, &bad_token)) {
        return ast_error_fn_after_single_colon(state, bad_token);
    }

    if (!ast_parse_type(state, &type_index)) {
        return false;
    }
    if (!ast_reject_fn_definition_after_type_annotation(
            state, type_index, TK_Equal)) {
        return false;
    }

    if (ast_peek_token(state) && state->token.kind == TK_Equal) {
        if (!ast_expect_token(state, TK_Equal) || !ast_next_token(state)) {
            return error_0205_expected_declaration_or_expression(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_EOF,
                "Expected an initializer after '=', but found end of file");
        }
        if (state->token.kind == TK_undefined) {
            return ast_emit_node(state,
                                 (AstNode){
                                     .kind        = AK_Undefined,
                                     .token_index = state->token.token_index,
                                     .a           = type_index,
                                 },
                                 out_value_node);
        }
        u32  value_index                = 0;
        bool previous_boundary          = state->allow_statement_boundary;
        state->allow_statement_boundary = true;
        bool ok                         = ast_parse_expr(state, &value_index);
        state->allow_statement_boundary = previous_boundary;
        if (!ok) {
            return false;
        }
        AstNode annotated = {
            .kind        = AK_AnnotatedValue,
            .token_index = symbol_token.token_index,
            .a           = type_index,
            .b           = value_index,
        };
        return ast_emit_node(state, annotated, out_value_node);
    }

    return ast_emit_node(state,
                         (AstNode){
                             .kind        = AK_ZeroInit,
                             .token_index = symbol_token.token_index,
                             .a           = type_index,
                         },
                         out_value_node);
}

bool ast_parse_variable(AstParseState* state, u32* out_node)
{
    ASSERT(state->token.kind == TK_Symbol,
           "Expected symbol token for variable");
    AstToken symbol_token = state->token;
    u32      payload_node = 0;
    if (!ast_parse_variable_payload(state, symbol_token, &payload_node)) {
        return false;
    }

    return ast_emit_node(state,
                         (AstNode){
                             .kind        = AK_Variable,
                             .token_index = symbol_token.token_index,
                             .a           = symbol_token.value.symbol_handle,
                             .b           = payload_node,
                         },
                         out_node);
}

internal bool ast_parse_destructure(AstParseState* state, u32* out_node)
{
    ASSERT(state->token.kind == TK_LParen || state->token.kind == TK_LBrace,
           "Expected destructuring pattern");
    AstToken start_token = state->token;
    u32      pattern     = U32_MAX;
    if (!ast_parse_destructure_pattern(state, &pattern)) {
        return false;
    }

    if (state->token.kind != TK_Colon && state->token.kind != TK_Equal) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_Equal,
                                         state->token.kind);
    }

    AstKind node_kind  = AK_DestructureBind;
    u32     type_index = U32_MAX;
    if (state->token.kind == TK_Equal) {
        node_kind = AK_DestructureAssign;
        if (!ast_next_token(state)) {
            return error_0205_expected_declaration_or_expression(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_EOF,
                "Expected destructuring assignment value, but found end of "
                "file");
        }
        goto parse_value;
    }

    if (!ast_next_token(state)) {
        return error_0205_expected_declaration_or_expression(
            state->token.source,
            ast_token_span(state, &state->token),
            TK_EOF,
            "Expected destructuring initializer, but found end of file");
    }

    if (state->token.kind == TK_Colon) {
        if (!ast_next_token(state)) {
            return error_0205_expected_declaration_or_expression(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_EOF,
                "Expected destructuring initializer after '::', but found end "
                "of file");
        }
    } else if (state->token.kind == TK_Equal) {
        node_kind = AK_DestructureVariable;
        if (!ast_next_token(state)) {
            return error_0205_expected_declaration_or_expression(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_EOF,
                "Expected destructuring initializer after ':=', but found end "
                "of file");
        }
    } else {
        node_kind = AK_DestructureVariable;
        if (!ast_parse_type(state, &type_index)) {
            return false;
        }
        if (!ast_peek_token(state)) {
            return error_0205_expected_declaration_or_expression(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_EOF,
                "Expected ':' or '=' after destructuring type annotation, but "
                "found end of file");
        }
        if (state->token.kind != TK_Colon && state->token.kind != TK_Equal) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_Equal,
                state->token.kind);
        }
        if (state->token.kind == TK_Colon) {
            node_kind = AK_DestructureBind;
        }
        if (!ast_next_token(state)) {
            return error_0205_expected_declaration_or_expression(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_EOF,
                "Expected destructuring initializer after type annotation, "
                "but found end of file");
        }
        if (!ast_next_token(state)) {
            return error_0205_expected_declaration_or_expression(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_EOF,
                "Expected destructuring initializer after type annotation, "
                "but found end of file");
        }
    }

parse_value:
    u32  value_node                 = 0;
    bool previous_boundary          = state->allow_statement_boundary;
    state->allow_statement_boundary = true;
    bool ok                         = ast_parse_expr(state, &value_node);
    state->allow_statement_boundary = previous_boundary;
    if (!ok) {
        return false;
    }

    if (type_index != U32_MAX) {
        AstNode annotated = {
            .kind        = AK_AnnotatedValue,
            .token_index = start_token.token_index,
            .a           = type_index,
            .b           = value_node,
        };
        if (!ast_emit_node(state, annotated, &value_node)) {
            return false;
        }
    }

    return ast_emit_node(state,
                         (AstNode){
                             .kind        = node_kind,
                             .token_index = start_token.token_index,
                             .a           = pattern,
                             .b           = value_node,
                         },
                         out_node);
}

bool ast_parse_assignment(AstParseState* state, u32* out_node)
{
    ASSERT(state->token.kind == TK_Equal || state->token.kind == TK_PlusEqual ||
               state->token.kind == TK_MinusEqual ||
               state->token.kind == TK_StarEqual ||
               state->token.kind == TK_SlashEqual ||
               state->token.kind == TK_PercentEqual ||
               state->token.kind == TK_AmpEqual ||
               state->token.kind == TK_TildeEqual ||
               state->token.kind == TK_PipeEqual ||
               state->token.kind == TK_ShiftLeftEqual ||
               state->token.kind == TK_ShiftRightEqual ||
               state->token.kind == TK_AmpAmpEqual ||
               state->token.kind == TK_PipePipeEqual,
           "Expected assignment operator");
    ASSERT(out_node != NULL && *out_node < array_count(state->nodes),
           "Expected assignment target node");
    u32 target_node = *out_node;
    if (state->nodes[target_node].kind == AK_Expression) {
        target_node = state->nodes[target_node].a;
    }

    AstToken assign_token = state->token;
    if (assign_token.kind != TK_Equal) {
        AstKind ignored = AK_IntegerPlus;
        if (!ast_compound_assignment_binary_kind(assign_token.kind, &ignored)) {
            return error_0203_expected_token(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_Equal,
                state->token.kind);
        }
    }
    if (!ast_next_token(state)) {
        return error_0205_expected_declaration_or_expression(
            state->token.source,
            ast_token_span(state, &state->token),
            TK_EOF,
            "Expected an expression after '=', but found end of file");
    }

    u32  value_node                 = 0;
    bool previous_boundary          = state->allow_statement_boundary;
    state->allow_statement_boundary = true;
    bool ok                         = ast_parse_expr(state, &value_node);
    state->allow_statement_boundary = previous_boundary;
    if (!ok) {
        return false;
    }

    AstKind binary_kind = AK_IntegerPlus;
    if (ast_compound_assignment_binary_kind(assign_token.kind, &binary_kind)) {
        if (!ast_node_can_be_assignment_target(state, target_node)) {
            return error_0203_expected_token(
                state->token.source,
                ast_token_span(state, &assign_token),
                TK_Equal,
                assign_token.kind);
        }
        if (!ast_emit_node(state,
                           (AstNode){
                               .kind        = binary_kind,
                               .token_index = assign_token.token_index,
                               .a           = target_node,
                               .b           = value_node,
                           },
                           &value_node)) {
            return false;
        }
    }

    return ast_emit_node(
        state,
        (AstNode){
            .kind        = AK_Assign,
            .token_index = state->nodes[target_node].token_index,
            .a           = target_node,
            .b           = value_node,
        },
        out_node);
}

//------------------------------------------------------------------------------
// Parse the full source file as a sequence of top-level bindings.

Ast ast_parse(Lexer* lexer)
{
    AstParseState state = {
        .lexer                    = lexer,
        .token_index              = 0,
        .integer_index            = 0,
        .string_index             = 0,
        .symbol_index             = 0,
        .allow_statement_boundary = false,
        .token =
            (AstToken){
                .kind   = TK_EOF,
                .source = lexer->source,
                .offset = 0,
            },
        .nodes             = 0,
        .start_node_index  = 0,
        .start_token_index = 0,
    };

    while (ast_next_token(&state)) {
        AstToken token          = state.token;
        state.start_token_index = token.token_index;
        state.start_node_index  = array_count(state.nodes);

        // <program> :: <binding>*

        if (!ast_parse_top_level_item(&state)) {
            goto error;
        }
        // An item may stop after peeking at the next item's first token, so
        // each item ends where the next one starts (fixed up below).
        array_push(state.top_items,
                   ((AstTopItem){
                       .first_token = state.start_token_index,
                       .end_token   = (u32)array_count(lexer->tokens),
                       .first_node  = state.start_node_index,
                       .end_node    = (u32)array_count(state.nodes),
                   }));
    }
    for (usize i = 1; i < array_count(state.top_items); ++i) {
        state.top_items[i - 1].end_token = state.top_items[i].first_token;
    }

    array_free(state.pending_plex_fields);
    return (Ast){
        .nodes                 = state.nodes,
        .generic_params        = state.generic_params,
        .generic_param_symbols = state.generic_param_symbols,
        .where_constraints     = state.where_constraints,
        .params                = state.params,
        .fn_signatures         = state.fn_signatures,
        .compound_fns          = state.compound_fns,
        .compound_fn_members   = state.compound_fn_members,
        .ffi_infos             = state.ffi_infos,
        .module_paths          = state.module_paths,
        .module_path_symbols   = state.module_path_symbols,
        .call_args             = state.call_args,
        .tuple_items           = state.tuple_items,
        .calls                 = state.calls,
        .casts                 = state.casts,
        .type_applications     = state.type_applications,
        .slices                = state.slices,
        .plex_fields           = state.plex_fields,
        .plex_bit_fields       = state.plex_bit_fields,
        .plex_types            = state.plex_types,
        .enum_variants         = state.enum_variants,
        .enum_types            = state.enum_types,
        .trait_infos           = state.trait_infos,
        .plex_literal_fields   = state.plex_literal_fields,
        .plex_literals         = state.plex_literals,
        .patterns              = state.patterns,
        .pattern_items         = state.pattern_items,
        .pattern_fields        = state.pattern_fields,
        .enum_patterns         = state.enum_patterns,
        .on_branches           = state.on_branches,
        .ons                   = state.ons,
        .top_ons               = state.top_ons,
        .pragma_params         = state.pragma_params,
        .pragmas               = state.pragmas,
        .impls                 = state.impls,
        .for_items             = state.for_items,
        .fors                  = state.fors,
        .top_items             = state.top_items,
    };

error:
    array_free(state.pending_plex_fields);
    ast_done(&(Ast){.nodes                 = state.nodes,
                    .generic_params        = state.generic_params,
                    .generic_param_symbols = state.generic_param_symbols,
                    .where_constraints     = state.where_constraints,
                    .params                = state.params,
                    .fn_signatures         = state.fn_signatures,
                    .compound_fns          = state.compound_fns,
                    .compound_fn_members   = state.compound_fn_members,
                    .ffi_infos             = state.ffi_infos,
                    .module_paths          = state.module_paths,
                    .module_path_symbols   = state.module_path_symbols,
                    .call_args             = state.call_args,
                    .tuple_items           = state.tuple_items,
                    .calls                 = state.calls,
                    .casts                 = state.casts,
                    .type_applications     = state.type_applications,
                    .slices                = state.slices,
                    .plex_fields           = state.plex_fields,
                    .plex_bit_fields       = state.plex_bit_fields,
                    .plex_types            = state.plex_types,
                    .enum_variants         = state.enum_variants,
                    .enum_types            = state.enum_types,
                    .trait_infos           = state.trait_infos,
                    .plex_literal_fields   = state.plex_literal_fields,
                    .plex_literals         = state.plex_literals,
                    .patterns              = state.patterns,
                    .pattern_items         = state.pattern_items,
                    .pattern_fields        = state.pattern_fields,
                    .enum_patterns         = state.enum_patterns,
                    .on_branches           = state.on_branches,
                    .ons                   = state.ons,
                    .top_ons               = state.top_ons,
                    .pragma_params         = state.pragma_params,
                    .pragmas               = state.pragmas,
                    .impls                 = state.impls,
                    .for_items             = state.for_items,
                    .fors                  = state.fors,
                    .top_items             = state.top_items});
    return (Ast){0};
}

//------------------------------------------------------------------------------
// Free the parser's AST node table.

void ast_done(Ast* ast)
{
    array_free(ast->nodes);
    array_free(ast->generic_params);
    array_free(ast->generic_param_symbols);
    array_free(ast->where_constraints);
    array_free(ast->params);
    array_free(ast->fn_signatures);
    array_free(ast->compound_fns);
    array_free(ast->compound_fn_members);
    array_free(ast->ffi_infos);
    array_free(ast->module_paths);
    array_free(ast->module_path_symbols);
    array_free(ast->call_args);
    array_free(ast->tuple_items);
    array_free(ast->calls);
    array_free(ast->casts);
    array_free(ast->type_applications);
    array_free(ast->slices);
    array_free(ast->plex_fields);
    array_free(ast->plex_bit_fields);
    array_free(ast->plex_types);
    array_free(ast->enum_variants);
    array_free(ast->enum_types);
    array_free(ast->trait_infos);
    array_free(ast->plex_literal_fields);
    array_free(ast->plex_literals);
    array_free(ast->patterns);
    array_free(ast->pattern_items);
    array_free(ast->pattern_fields);
    array_free(ast->enum_patterns);
    array_free(ast->on_branches);
    array_free(ast->ons);
    array_free(ast->top_ons);
    array_free(ast->pragma_params);
    array_free(ast->pragmas);
    array_free(ast->impls);
    array_free(ast->for_items);
    array_free(ast->fors);
    array_free(ast->top_items);
    *ast = (Ast){0};
}

//------------------------------------------------------------------------------
//------------------------------------------------------------------------------
