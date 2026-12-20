//------------------------------------------------------------------------------
// AST expression parsing
//
// Copyright (C)2026 Matt Davies, all rights reserved
//------------------------------------------------------------------------------

#include <compiler/ast/parse_internal.h>
#include <stdio.h>

//------------------------------------------------------------------------------
// Map a token kind to the corresponding binary AST node kind.

internal AstKind ast_binary_kind_from_token(TokenKind kind)
{
    switch (kind) {
    case TK_Plus:
        return AK_IntegerPlus;
    case TK_Minus:
        return AK_IntegerMinus;
    case TK_Star:
        return AK_IntegerMultiply;
    case TK_Slash:
        return AK_IntegerDivide;
    case TK_Percent:
        return AK_IntegerModulo;
    case TK_Amp:
        return AK_BitwiseAnd;
    case TK_Tilde:
        return AK_BitwiseXor;
    case TK_Pipe:
        return AK_BitwiseOr;
    case TK_ShiftLeft:
        return AK_ShiftLeft;
    case TK_ShiftRight:
        return AK_ShiftRight;
    case TK_EqualEqual:
        return AK_Equal;
    case TK_BangEqual:
        return AK_NotEqual;
    case TK_Less:
        return AK_Less;
    case TK_LessEqual:
        return AK_LessEqual;
    case TK_Greater:
        return AK_Greater;
    case TK_GreaterEqual:
        return AK_GreaterEqual;
    case TK_in:
        return AK_InRange;
    case TK_AmpAmp:
        return AK_LogicalAnd;
    case TK_PipePipe:
        return AK_LogicalOr;
    default:
        error_ice("Unhandled binary token kind: %d", kind);
        return AK_IntegerPlus;
    }
}

//------------------------------------------------------------------------------
// Report whether a token can begin an expression.

bool ast_token_starts_expression(TokenKind kind)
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

internal bool
ast_parse_builtin_macro(AstParseState* state, AstToken token, u32* out_node)
{
    if (!ast_next_token(state)) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &token),
                                         TK_Symbol,
                                         state->token.kind);
    }
    if (state->token.kind != TK_Symbol) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_Symbol,
                                         state->token.kind);
    }

    u32    symbol_handle = state->token.value.symbol_handle;
    string name          = lex_symbol(state->lexer, symbol_handle);
    if (string_eq_cstr(name, "file") || string_eq_cstr(name, "line")) {
        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_BuiltinMacro,
                                 .token_index = token.token_index,
                                 .a           = symbol_handle,
                                 .b           = U32_MAX,
                             },
                             out_node);
    }

    if (string_eq_cstr(name, "embed")) {
        if (!ast_next_token(state)) {
            return error_0203_expected_token(state->lexer->source,
                                             ast_token_span(state, &token),
                                             TK_LParen,
                                             state->token.kind);
        }
        if (state->token.kind != TK_LParen) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_LParen,
                state->token.kind);
        }
        if (!ast_next_token(state)) {
            return error_0203_expected_token(state->lexer->source,
                                             ast_token_span(state, &token),
                                             TK_String,
                                             state->token.kind);
        }

        if (state->token.kind != TK_String) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_String,
                state->token.kind);
        }

        u32 arg_node = 0;
        if (!ast_emit_node(state,
                           (AstNode){
                               .kind        = AK_StringLiteral,
                               .token_index = state->token.token_index,
                               .a           = state->token.value.string_index,
                           },
                           &arg_node)) {
            return false;
        }

        if (!ast_next_token(state)) {
            return error_0203_expected_token(state->lexer->source,
                                             ast_token_span(state, &token),
                                             TK_RParen,
                                             state->token.kind);
        }
        if (state->token.kind != TK_RParen) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_RParen,
                state->token.kind);
        }

        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_BuiltinMacro,
                                 .token_index = token.token_index,
                                 .a           = symbol_handle,
                                 .b           = arg_node,
                             },
                             out_node);
    }

    return error_0204_unexpected_token_here(
        state->token.source,
        ast_token_span(state, &state->token),
        state->token.kind,
        "unknown built-in macro",
        "Use `@file`, `@line`, or `@embed(\"path\")`");
}

internal TokenKind ast_expr_cursor_kind(const AstParseState* state)
{
    if (state->token_index >= array_count(state->lexer->tokens)) {
        return TK_EOF;
    }
    return state->lexer->tokens[state->token_index].kind;
}

internal bool ast_parse_plex_literal_field_value(AstParseState* state,
                                                 AstToken       field,
                                                 u32*           out_value_node)
{
    if (ast_peek_kind_at(state, 0) == TK_Colon) {
        if (!ast_expect_token(state, TK_Colon) || !ast_next_token(state)) {
            return false;
        }

        bool previous_boundary             = state->allow_statement_boundary;
        bool previous_param_separator      = state->stop_before_param_separator;
        state->allow_statement_boundary    = true;
        state->stop_before_param_separator = true;
        bool parsed = ast_parse_expr_bp(state, 0, out_value_node);
        state->stop_before_param_separator = previous_param_separator;
        state->allow_statement_boundary    = previous_boundary;
        return parsed;
    }

    return ast_emit_node(state,
                         (AstNode){
                             .kind        = AK_SymbolRef,
                             .token_index = field.token_index,
                             .a           = field.value.symbol_handle,
                         },
                         out_value_node);
}

internal bool ast_parse_plex_literal_fields(AstParseState* state,
                                            u32*           out_flags,
                                            u32*           out_first_field,
                                            u32*           out_field_count)
{
    Array(AstPlexLiteralField) fields = NULL;
    u32 flags                         = APLF_None;
    while (state->token.kind != TK_RBrace) {
        if (state->token.kind == TK_Ellipsis) {
            flags |= APLF_DefaultMissing;
            if (!ast_next_token(state) ||
                (state->token.kind == TK_Comma &&
                 !ast_expect_token(state, TK_Comma))) {
                array_free(fields);
                return false;
            }
            break;
        }
        if (state->token.kind != TK_Symbol) {
            bool result =
                error_0203_expected_token(state->lexer->source,
                                          ast_token_span(state, &state->token),
                                          TK_Symbol,
                                          state->token.kind);
            array_free(fields);
            return result;
        }
        AstToken field      = state->token;
        u32      value_node = 0;
        if (!ast_parse_plex_literal_field_value(state, field, &value_node)) {
            array_free(fields);
            return false;
        }
        array_push(fields,
                   (AstPlexLiteralField){
                       .token_index      = field.token_index,
                       .symbol_handle    = field.value.symbol_handle,
                       .value_node_index = value_node,
                   });
        if (state->token.kind == TK_Comma) {
            if (!ast_next_token(state) || !ast_next_token(state)) {
                array_free(fields);
                return false;
            }
            if (state->token.kind == TK_RBrace) {
                break;
            }
            continue;
        }
        if (ast_expr_cursor_kind(state) == TK_Comma) {
            if (!ast_expect_token(state, TK_Comma) || !ast_next_token(state)) {
                array_free(fields);
                return false;
            }
            if (state->token.kind == TK_RBrace) {
                break;
            }
            continue;
        }
        if (state->token.kind == TK_Ellipsis) {
            continue;
        }
        if (state->token.kind == TK_Symbol) {
            if (!ast_next_token(state)) {
                array_free(fields);
                return false;
            }
            continue;
        }
    }
    if (state->token.kind == TK_RBrace &&
        state->token_index == state->token.token_index) {
        if (!ast_next_token(state)) {
            array_free(fields);
            return false;
        }
    } else if (state->token.kind != TK_RBrace &&
               !ast_expect_token(state, TK_RBrace)) {
        array_free(fields);
        return false;
    }

    *out_first_field = (u32)array_count(state->plex_literal_fields);
    for (u32 i = 0; i < array_count(fields); ++i) {
        array_push(state->plex_literal_fields, fields[i]);
    }
    *out_field_count = (u32)array_count(fields);
    *out_flags       = flags;
    array_free(fields);
    return true;
}

internal bool ast_token_has_newline_before(const AstParseState* state,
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

internal bool ast_token_is_adjacent_to_previous(const AstParseState* state,
                                                u32 token_index)
{
    if (token_index == 0 || token_index >= array_count(state->lexer->tokens)) {
        return false;
    }
    usize previous_end = lex_token_end_offset(
        state->lexer, &state->lexer->tokens[token_index - 1]);
    return previous_end == state->lexer->tokens[token_index].offset;
}

internal bool ast_postfix_token_can_cross_statement_boundary(TokenKind kind)
{
    return kind == TK_with || kind == TK_Dot;
}

internal bool ast_token_can_continue_on_branch_head(TokenKind kind)
{
    return kind == TK_FatArrow || kind == TK_as || kind == TK_on;
}

internal bool ast_token_is_assignment_operator(TokenKind kind)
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
    case TK_ShiftLeftEqual:
    case TK_ShiftRightEqual:
    case TK_AmpAmpEqual:
    case TK_PipePipeEqual:
        return true;
    default:
        return false;
    }
}

internal bool ast_next_token_starts_on_branch_head(const AstParseState* state,
                                                   AstToken             next)
{
    if (next.kind == TK_else || next.kind == TK_FatArrow) {
        return true;
    }

    if (next.kind == TK_in || next.kind == TK_EqualEqual ||
        next.kind == TK_BangEqual || next.kind == TK_Less ||
        next.kind == TK_LessEqual || next.kind == TK_Greater ||
        next.kind == TK_GreaterEqual) {
        if (ast_token_has_newline_before(state, next.token_index)) {
            return true;
        }

        u32 depth = 0;
        for (u32 i = next.token_index + 1;
             i < array_count(state->lexer->tokens);
             ++i) {
            TokenKind kind = state->lexer->tokens[i].kind;
            // Match CST lookahead: a same-line comparison pattern keeps its
            // head on one line. A following line (a statement-form on, or
            // the next branch of a value table) owns its own arrow.
            if (depth == 0 && ast_token_has_newline_before(state, i)) {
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

    if (next.kind == TK_Symbol) {
        return ast_token_can_continue_on_branch_head(
            ast_peek_kind_at(state, 0));
    }

    if (next.kind == TK_String || next.kind == TK_CString ||
        next.kind == TK_InterpolatedStringStart) {
        return ast_token_can_continue_on_branch_head(
            ast_peek_kind_at(state, 0));
    }

    return false;
}

internal bool
ast_lbrace_starts_on_value_branch_block(const AstParseState* state)
{
    TokenKind first = ast_peek_kind_at(state, 0);
    if (first == TK_else || first == TK_in || first == TK_RBrace) {
        return true;
    }

    if (first != TK_Symbol) {
        return false;
    }

    TokenKind second = ast_peek_kind_at(state, 1);
    return second == TK_Comma || second == TK_FatArrow || second == TK_as ||
           second == TK_on || second == TK_LBrace;
}

//------------------------------------------------------------------------------
// Return Pratt binding powers for supported infix operators.

bool ast_infix_binding_power(TokenKind kind, u8* out_left_bp, u8* out_right_bp)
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
    case TK_ShiftLeftEqual:
    case TK_ShiftRightEqual:
    case TK_AmpAmpEqual:
    case TK_PipePipeEqual:
        *out_left_bp  = AST_BP_ASSIGNMENT;
        *out_right_bp = AST_BP_ASSIGNMENT;
        return true;
    case TK_else:
        *out_left_bp  = AST_BP_HANDLER;
        *out_right_bp = AST_BP_HANDLER;
        return true;
    case TK_LParen:
    case TK_LBracket:
    case TK_LBrace:
    case TK_with:
    case TK_Caret:
    case TK_Bang:
    case TK_Question:
        *out_left_bp  = AST_BP_POSTFIX;
        *out_right_bp = AST_BP_POSTFIX;
        return true;
    case TK_Dot:
        *out_left_bp  = AST_BP_POSTFIX;
        *out_right_bp = AST_BP_POSTFIX;
        return true;
    case TK_Plus:
    case TK_Minus:
        *out_left_bp  = AST_BP_ADDITIVE;
        *out_right_bp = AST_BP_ADDITIVE + 1;
        return true;
    case TK_ShiftLeft:
    case TK_ShiftRight:
        *out_left_bp  = AST_BP_SHIFT;
        *out_right_bp = AST_BP_SHIFT + 1;
        return true;
    case TK_Less:
    case TK_LessEqual:
    case TK_Greater:
    case TK_GreaterEqual:
    case TK_in:
        *out_left_bp  = AST_BP_COMPARISON;
        *out_right_bp = AST_BP_COMPARISON + 1;
        return true;
    case TK_EqualEqual:
    case TK_BangEqual:
        *out_left_bp  = AST_BP_EQUALITY;
        *out_right_bp = AST_BP_EQUALITY + 1;
        return true;
    case TK_Amp:
        *out_left_bp  = AST_BP_BITWISE_AND;
        *out_right_bp = AST_BP_BITWISE_AND + 1;
        return true;
    case TK_Tilde:
        *out_left_bp  = AST_BP_BITWISE_XOR;
        *out_right_bp = AST_BP_BITWISE_XOR + 1;
        return true;
    case TK_Pipe:
        *out_left_bp  = AST_BP_BITWISE_OR;
        *out_right_bp = AST_BP_BITWISE_OR + 1;
        return true;
    case TK_AmpAmp:
        *out_left_bp  = AST_BP_LOGICAL_AND;
        *out_right_bp = AST_BP_LOGICAL_AND + 1;
        return true;
    case TK_PipePipe:
        *out_left_bp  = AST_BP_LOGICAL_OR;
        *out_right_bp = AST_BP_LOGICAL_OR + 1;
        return true;
    case TK_Star:
    case TK_Slash:
    case TK_Percent:
        *out_left_bp  = AST_BP_MULTIPLICATIVE;
        *out_right_bp = AST_BP_MULTIPLICATIVE + 1;
        return true;
    case TK_Backslash:
        *out_left_bp  = AST_BP_FALLBACK;
        *out_right_bp = AST_BP_FALLBACK;
        return true;
    default:
        return false;
    }
}

//------------------------------------------------------------------------------
// Report whether the upcoming token sequence starts a new top-level binding.

internal bool ast_next_tokens_start_binding(const AstParseState* state)
{
    if (state->token_index + 1 >= array_count(state->lexer->tokens)) {
        return false;
    }

    const Token* tokens = state->lexer->tokens;
    return tokens[state->token_index].kind == TK_Symbol &&
           (tokens[state->token_index + 1].kind == TK_Colon ||
            (tokens[state->token_index + 1].kind == TK_LBrace &&
             string_eq_cstr(
                 lex_symbol(state->lexer, state->token.value.symbol_handle),
                 "build")));
}

//------------------------------------------------------------------------------
// Return whether a platform block (`on "linux" {`) starts on the next line. It
// begins a new item, so it ends the module-level constant before it.

internal bool ast_next_tokens_start_platform_block(const AstParseState* state)
{
    if (ast_expr_cursor_kind(state) != TK_on ||
        !ast_token_has_newline_before(state, (u32)state->token_index)) {
        return false;
    }
    u32 name = ast_peek_kind_at(state, 0) == TK_Bang ? 1 : 0;
    return ast_peek_kind_at(state, name) == TK_String &&
           ast_peek_kind_at(state, name + 1) == TK_LBrace;
}

//------------------------------------------------------------------------------
// Return whether one AST node already represents a string-literal chain.

internal bool ast_node_is_stringish(const AstParseState* state, u32 node_index)
{
    switch (state->nodes[node_index].kind) {
    case AK_StringLiteral:
    case AK_StringConcat:
    case AK_InterpolatedString:
        return true;
    default:
        return false;
    }
}

internal bool ast_emit_interpolated_string_continuation(AstParseState* state,
                                                        AstToken       token,
                                                        u32  left_node,
                                                        u32  right_node,
                                                        u32* out_node)
{
    AstKind left_kind        = state->nodes[left_node].kind;
    u32     left_token_index = state->nodes[left_node].token_index;
    u32     left_a           = state->nodes[left_node].a;
    u32     left_b           = state->nodes[left_node].b;
    AstNode right_copy       = state->nodes[right_node];
    ASSERT(left_kind == AK_InterpolatedString,
           "Expected interpolated string on lhs");
    UNUSED(left_kind);

    u32 part_start = (u32)array_count(state->nodes);
    for (u32 i = left_a; i < left_b; ++i) {
        if (!ast_emit_node(state, state->nodes[i], NULL)) {
            return false;
        }
    }

    if (right_copy.kind == AK_StringLiteral) {
        if (!ast_emit_node(state, right_copy, NULL)) {
            return false;
        }
    } else if (right_copy.kind == AK_InterpolatedString) {
        for (u32 i = right_copy.a; i < right_copy.b; ++i) {
            if (!ast_emit_node(state, state->nodes[i], NULL)) {
                return false;
            }
        }
    } else {
        AstNode node = {
            .kind        = AK_StringConcat,
            .token_index = token.token_index,
            .a           = left_node,
            .b           = right_node,
        };
        return ast_emit_node(state, node, out_node);
    }

    AstNode node = {
        .kind        = AK_InterpolatedString,
        .token_index = left_token_index,
        .a           = part_start,
        .b           = (u32)array_count(state->nodes),
    };
    return ast_emit_node(state, node, out_node);
}

internal bool ast_parse_interpolated_string(AstParseState* state,
                                            AstToken       start_token,
                                            u32*           out_node)
{
    typedef struct {
        bool is_expr;
        u32  token_index;
        u32  payload;
        u32  format;
    } InterpPart;

    Array(InterpPart) parts = NULL;

    for (;;) {
        if (!ast_peek_token(state)) {
            array_free(parts);
            return error_0106_unterminated_string_literal(
                state->lexer->source,
                (ErrorSpan){.start = start_token.offset,
                            .end   = state->lexer->source.source.count});
        }

        if (state->token.kind == TK_InterpolatedStringEnd) {
            if (!ast_next_token(state)) {
                array_free(parts);
                return false;
            }

            if (start_token.kind == TK_StringContinuationStart &&
                array_count(parts) == 1 && !parts[0].is_expr) {
                AstNode node = {
                    .kind        = AK_StringLiteral,
                    .token_index = parts[0].token_index,
                    .a           = parts[0].payload,
                };
                array_free(parts);
                return ast_emit_node(state, node, out_node);
            }

            u32 part_start = (u32)array_count(state->nodes);
            for (u32 i = 0; i < array_count(parts); ++i) {
                AstNode part_node = {
                    .kind =
                        parts[i].is_expr ? AK_InterpPartExpr : AK_StringLiteral,
                    .token_index = parts[i].token_index,
                    .a           = parts[i].payload,
                    .b           = parts[i].format,
                };
                if (!ast_emit_node(state, part_node, NULL)) {
                    array_free(parts);
                    return false;
                }
            }

            AstNode node = {
                .kind        = AK_InterpolatedString,
                .token_index = start_token.token_index,
                .a           = part_start,
                .b           = (u32)array_count(state->nodes),
            };
            array_free(parts);
            return ast_emit_node(state, node, out_node);
        }

        if (state->token.kind == TK_String) {
            AstToken part_token = state->token;
            if (!ast_next_token(state)) {
                array_free(parts);
                return false;
            }

            array_push(parts,
                       ((InterpPart){
                           .is_expr     = false,
                           .token_index = part_token.token_index,
                           .payload     = part_token.value.string_index,
                       }));
            continue;
        }

        if (state->token.kind == TK_LBrace) {
            u32 expr_root = 0;
            if (!ast_next_token(state)) {
                array_free(parts);
                return false;
            }
            if (!ast_next_token(state)) {
                array_free(parts);
                return error_0201_missing_value(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_RBrace);
            }
            if (!ast_parse_expr_bp(state, 0, &expr_root)) {
                array_free(parts);
                return false;
            }
            u32 format = 0;
            if (ast_expr_cursor_kind(state) == TK_InterpolationFormat) {
                if (!ast_next_token(state)) {
                    array_free(parts);
                    return false;
                }
                format = lex_interpolation_format(
                    state->lexer,
                    &state->lexer->tokens[state->token.token_index]);
                if (!format) {
                    array_free(parts);
                    return error_0204_unexpected_token(
                        state->lexer->source,
                        ast_token_span(state, &state->token),
                        TK_InterpolationFormat,
                        "Use [0][width][d|b|o|x|X], with a width no greater "
                        "than 1024.");
                }
            }
            if (!ast_expect_token(state, TK_RBrace)) {
                array_free(parts);
                return false;
            }

            array_push(parts,
                       ((InterpPart){
                           .is_expr     = true,
                           .token_index = start_token.token_index,
                           .payload     = expr_root,
                           .format      = format,
                       }));
            continue;
        }

        array_free(parts);
        return error_0204_unexpected_token(
            state->lexer->source,
            ast_token_span(state, &state->token),
            state->token.kind,
            "Continue the interpolated string or close it with `\"`.");
    }
}

internal bool ast_parse_on_branch_expr(AstParseState* state, u32* out_node);

bool ast_parse_break_on_expr(AstParseState* state,
                             u32            break_token_index,
                             u32            label,
                             bool*          out_unconditional,
                             u32*           out_node)
{
    *out_unconditional = false;
    ASSERT(state->token.kind == TK_on, "Expected on token");
    AstToken on_token = state->token;
    if (!ast_next_token(state)) {
        return error_0201_missing_value(
            state->token.source, ast_token_span(state, &on_token), TK_FatArrow);
    }

    u32  condition_node                    = 0;
    bool previous_allow_statement_boundary = state->allow_statement_boundary;
    bool previous_stop_before_on_branch_head =
        state->stop_before_on_branch_head;
    state->allow_statement_boundary   = true;
    state->stop_before_on_branch_head = false;
    if (!ast_parse_expr_bp(state, 0, &condition_node)) {
        state->allow_statement_boundary   = previous_allow_statement_boundary;
        state->stop_before_on_branch_head = previous_stop_before_on_branch_head;
        return false;
    }
    state->allow_statement_boundary   = previous_allow_statement_boundary;
    state->stop_before_on_branch_head = previous_stop_before_on_branch_head;

    if (state->token.kind != TK_FatArrow) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_FatArrow,
                                         state->token.kind);
    }
    if (state->token.token_index == state->token_index &&
        !ast_next_token(state)) {
        return error_0201_missing_value(
            state->token.source, ast_token_span(state, &state->token), TK_EOF);
    }
    if (!ast_next_token(state)) {
        return error_0201_missing_value(
            state->token.source, ast_token_span(state, &state->token), TK_EOF);
    }

    u32 payload                         = 0;
    previous_allow_statement_boundary   = state->allow_statement_boundary;
    previous_stop_before_on_branch_head = state->stop_before_on_branch_head;
    state->allow_statement_boundary     = true;
    state->stop_before_on_branch_head   = true;
    if (!ast_parse_expr_bp(state, 0, &payload)) {
        state->allow_statement_boundary   = previous_allow_statement_boundary;
        state->stop_before_on_branch_head = previous_stop_before_on_branch_head;
        return false;
    }
    state->allow_statement_boundary   = previous_allow_statement_boundary;
    state->stop_before_on_branch_head = previous_stop_before_on_branch_head;

    if (state->token.kind != TK_else) {
        if (ast_expr_cursor_kind(state) == TK_else) {
            if (!ast_next_token(state)) {
                return false;
            }
        } else if (ast_peek_kind_at(state, 1) == TK_else) {
            if (!ast_next_token(state) || !ast_next_token(state)) {
                return false;
            }
        }
    }
    if (state->token.kind == TK_else) {
        if (state->token.token_index == state->token_index &&
            !ast_next_token(state)) {
            return false;
        }
        if (!ast_next_token(state)) {
            return false;
        }
        u32 false_payload = 0;
        if (!ast_parse_on_branch_expr(state, &false_payload)) {
            return false;
        }

        u32 true_node = 0;
        if (!ast_emit_node(state,
                           (AstNode){
                               .kind        = AK_BoolLiteral,
                               .token_index = on_token.token_index,
                               .a           = 1,
                           },
                           &true_node)) {
            return false;
        }
        u32 true_pattern = (u32)array_count(state->patterns);
        array_push(state->patterns,
                   (AstPattern){
                       .kind        = APK_Value,
                       .token_index = on_token.token_index,
                       .a           = true_node,
                   });
        u32 first_pattern = (u32)array_count(state->pattern_items);
        array_push(state->pattern_items, true_pattern);
        u32 first_branch = (u32)array_count(state->on_branches);
        array_push(state->on_branches,
                   (AstOnBranch){
                       .token_index          = on_token.token_index,
                       .pattern_index        = first_pattern,
                       .expr_node_index      = payload,
                       .pattern_count        = 1,
                       .guard_node_index     = U32_MAX,
                       .flags                = AOBF_None,
                       .binder_symbol_handle = U32_MAX,
                       .binder_token_index   = U32_MAX,
                   });
        array_push(state->on_branches,
                   (AstOnBranch){
                       .token_index          = on_token.token_index,
                       .pattern_index        = U32_MAX,
                       .expr_node_index      = false_payload,
                       .pattern_count        = 0,
                       .guard_node_index     = U32_MAX,
                       .flags                = AOBF_Else,
                       .binder_symbol_handle = U32_MAX,
                       .binder_token_index   = U32_MAX,
                   });
        u32 on_index = (u32)array_count(state->ons);
        array_push(state->ons,
                   (AstOnInfo){
                       .kind         = AOK_Bool,
                       .first_branch = first_branch,
                       .branch_count = 2,
                   });
        u32 on_node = 0;
        if (!ast_emit_node(state,
                           (AstNode){
                               .kind        = AK_On,
                               .token_index = on_token.token_index,
                               .a           = condition_node,
                               .b           = on_index,
                           },
                           &on_node)) {
            return false;
        }
        *out_unconditional = true;
        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_BreakExpr,
                                 .token_index = break_token_index,
                                 .a           = on_node,
                                 .b           = label,
                             },
                             out_node);
    }

    u32 break_node = 0;
    if (!ast_emit_node(state,
                       (AstNode){
                           .kind        = AK_BreakExpr,
                           .token_index = break_token_index,
                           .a           = payload,
                           .b           = label,
                       },
                       &break_node)) {
        return false;
    }

    u32 true_node = 0;
    if (!ast_emit_node(state,
                       (AstNode){
                           .kind        = AK_BoolLiteral,
                           .token_index = on_token.token_index,
                           .a           = 1,
                       },
                       &true_node)) {
        return false;
    }
    u32 true_pattern = (u32)array_count(state->patterns);
    array_push(state->patterns,
               (AstPattern){
                   .kind        = APK_Value,
                   .token_index = on_token.token_index,
                   .a           = true_node,
               });
    u32 first_pattern = (u32)array_count(state->pattern_items);
    array_push(state->pattern_items, true_pattern);
    u32 first_branch = (u32)array_count(state->on_branches);
    array_push(state->on_branches,
               (AstOnBranch){
                   .token_index          = on_token.token_index,
                   .pattern_index        = first_pattern,
                   .expr_node_index      = break_node,
                   .pattern_count        = 1,
                   .guard_node_index     = U32_MAX,
                   .flags                = AOBF_None,
                   .binder_symbol_handle = U32_MAX,
                   .binder_token_index   = U32_MAX,
               });

    u32 on_index = (u32)array_count(state->ons);
    array_push(state->ons,
               (AstOnInfo){
                   .kind         = AOK_Bool,
                   .first_branch = first_branch,
                   .branch_count = 1,
               });

    return ast_emit_node(state,
                         (AstNode){
                             .kind        = AK_On,
                             .token_index = on_token.token_index,
                             .a           = condition_node,
                             .b           = on_index,
                         },
                         out_node);
}

internal bool ast_parse_on_branch_expr(AstParseState* state, u32* out_node)
{
    if (state->token.kind == TK_LBrace) {
        u32 block_node = 0;
        if (!ast_parse_nested_block(state, &block_node)) {
            return false;
        }
        bool emitted = ast_emit_node(
            state,
            (AstNode){
                .kind        = AK_ExprBlock,
                .token_index = state->nodes[block_node].token_index,
                .a           = block_node,
                .b           = U32_MAX,
            },
            out_node);
        if (emitted && state->token.token_index != state->token_index) {
            ast_peek_token(state);
        }
        return emitted;
    }

    if (state->token.kind == TK_return) {
        u32 token_index = state->token.token_index;
        u32 payload     = U32_MAX;
        if (!ast_token_has_newline_before(state, state->token_index) &&
            ast_token_starts_expression(ast_expr_cursor_kind(state))) {
            if (!ast_next_token(state)) {
                return false;
            }
            bool previous_allow_statement_boundary =
                state->allow_statement_boundary;
            bool previous_stop_before_on_branch_head =
                state->stop_before_on_branch_head;
            state->allow_statement_boundary   = true;
            state->stop_before_on_branch_head = true;
            if (!ast_parse_expr_bp(state, 0, &payload)) {
                state->allow_statement_boundary =
                    previous_allow_statement_boundary;
                state->stop_before_on_branch_head =
                    previous_stop_before_on_branch_head;
                return false;
            }
            state->allow_statement_boundary = previous_allow_statement_boundary;
            state->stop_before_on_branch_head =
                previous_stop_before_on_branch_head;
        }
        bool emitted = ast_emit_node(state,
                                     (AstNode){
                                         .kind        = AK_ReturnExpr,
                                         .token_index = token_index,
                                         .a           = payload,
                                     },
                                     out_node);
        if (emitted && state->token.token_index != state->token_index) {
            ast_peek_token(state);
        }
        return emitted;
    }

    if (state->token.kind == TK_break || state->token.kind == TK_again) {
        AstKind kind =
            state->token.kind == TK_break ? AK_BreakExpr : AK_ContinueExpr;
        u32 token_index = state->token.token_index;
        u32 payload     = U32_MAX;
        u32 label       = U32_MAX;
        if (ast_expr_cursor_kind(state) == TK_Dollar) {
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
        if (kind == AK_BreakExpr &&
            !ast_token_has_newline_before(state, state->token_index) &&
            ast_expr_cursor_kind(state) == TK_on) {
            if (!ast_next_token(state)) {
                return false;
            }
            bool unconditional = false;
            return ast_parse_break_on_expr(
                state, token_index, label, &unconditional, out_node);
        }
        if (kind == AK_BreakExpr &&
            !ast_token_has_newline_before(state, state->token_index) &&
            ast_token_starts_expression(ast_expr_cursor_kind(state))) {
            if (!ast_next_token(state)) {
                return false;
            }
            bool previous_allow_statement_boundary =
                state->allow_statement_boundary;
            bool previous_stop_before_on_branch_head =
                state->stop_before_on_branch_head;
            state->allow_statement_boundary   = true;
            state->stop_before_on_branch_head = true;
            if (!ast_parse_expr_bp(state, 0, &payload)) {
                state->allow_statement_boundary =
                    previous_allow_statement_boundary;
                state->stop_before_on_branch_head =
                    previous_stop_before_on_branch_head;
                return false;
            }
            state->allow_statement_boundary = previous_allow_statement_boundary;
            state->stop_before_on_branch_head =
                previous_stop_before_on_branch_head;
        }
        bool emitted = ast_emit_node(state,
                                     (AstNode){
                                         .kind        = kind,
                                         .token_index = token_index,
                                         .a           = payload,
                                         .b           = label,
                                     },
                                     out_node);
        if (emitted && state->token.token_index != state->token_index) {
            ast_peek_token(state);
        }
        return emitted;
    }

    bool previous_allow_statement_boundary = state->allow_statement_boundary;
    bool previous_stop_before_on_branch_head =
        state->stop_before_on_branch_head;
    state->allow_statement_boundary   = true;
    state->stop_before_on_branch_head = true;
    bool parsed                       = ast_parse_expr_bp(state, 0, out_node);
    state->allow_statement_boundary   = previous_allow_statement_boundary;
    state->stop_before_on_branch_head = previous_stop_before_on_branch_head;
    return parsed;
}

internal bool ast_parse_on_extract_binder(AstParseState* state,
                                          u32*           out_symbol,
                                          u32*           out_token)
{
    *out_symbol = U32_MAX;
    *out_token  = U32_MAX;
    if (state->token.kind != TK_LBracket) {
        return true;
    }
    if (!ast_next_token(state) || state->token.kind != TK_Symbol) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_Symbol,
                                         state->token.kind);
    }
    *out_symbol = state->token.value.symbol_handle;
    *out_token  = state->token.token_index;
    if (!ast_expect_token(state, TK_RBracket) || !ast_next_token(state)) {
        return false;
    }
    return true;
}

internal bool ast_on_branch_references_symbol(const AstParseState* state,
                                              u32                  first_node,
                                              u32 symbol_handle)
{
    for (u32 i = first_node; i < array_count(state->nodes); ++i) {
        if (state->nodes[i].kind == AK_SymbolRef &&
            state->nodes[i].a == symbol_handle) {
            return true;
        }
    }
    return false;
}

internal bool ast_parse_on_error_pattern_table(AstParseState* state,
                                               Array(AstOnBranch) * branches)
{
    if (!ast_next_token(state)) {
        return error_0201_missing_value(state->token.source,
                                        ast_token_span(state, &state->token),
                                        TK_RBrace);
    }
    while (state->token.kind != TK_RBrace) {
        AstOnBranch branch = {
            .token_index          = state->token.token_index,
            .pattern_index        = U32_MAX,
            .guard_node_index     = U32_MAX,
            .flags                = AOBF_Error,
            .error_token_index    = U32_MAX,
            .binder_symbol_handle = U32_MAX,
            .binder_token_index   = U32_MAX,
        };
        Array(u32) patterns = NULL;
        if (state->token.kind == TK_else) {
            u32 pattern_index = (u32)array_count(state->patterns);
            array_push(state->patterns,
                       (AstPattern){
                           .kind        = APK_Ignore,
                           .token_index = state->token.token_index,
                       });
            array_push(patterns, pattern_index);
            if (!ast_next_token(state)) {
                array_free(patterns);
                return false;
            }
        }
        for (;;) {
            if (array_count(patterns) > 0) {
                break;
            }
            u32  pattern           = 0;
            bool saved_branch_head = state->stop_before_on_branch_head;
            bool saved_boundary    = state->allow_statement_boundary;
            state->stop_before_on_branch_head = true;
            state->allow_statement_boundary   = true;
            if (ast_pattern_starts_braced_enum_variant(state)) {
                if (!ast_parse_enum_variant_pattern(state, &pattern)) {
                    state->stop_before_on_branch_head = saved_branch_head;
                    state->allow_statement_boundary   = saved_boundary;
                    array_free(patterns);
                    return false;
                }
            } else if (!ast_parse_pattern(state, &pattern)) {
                state->stop_before_on_branch_head = saved_branch_head;
                state->allow_statement_boundary   = saved_boundary;
                array_free(patterns);
                return false;
            }
            state->stop_before_on_branch_head = saved_branch_head;
            state->allow_statement_boundary   = saved_boundary;
            array_push(patterns, pattern);
            if (state->token.kind != TK_Comma &&
                ast_peek_kind_at(state, 0) != TK_Comma) {
                break;
            }
            if (state->token.kind != TK_Comma && !ast_next_token(state)) {
                array_free(patterns);
                return false;
            }
            while (state->token.kind == TK_Comma) {
                if (!ast_next_token(state)) {
                    array_free(patterns);
                    return false;
                }
            }
        }
        branch.pattern_index = (u32)array_count(state->pattern_items);
        branch.pattern_count = (u32)array_count(patterns);
        for (u32 i = 0; i < branch.pattern_count; ++i) {
            array_push(state->pattern_items, patterns[i]);
        }
        array_free(patterns);

        if (state->token.kind != TK_as && state->token.kind != TK_on &&
            state->token.kind != TK_FatArrow &&
            (ast_peek_kind_at(state, 0) == TK_as ||
             ast_peek_kind_at(state, 0) == TK_on ||
             ast_peek_kind_at(state, 0) == TK_FatArrow) &&
            !ast_next_token(state)) {
            return false;
        }

        if (state->token.kind == TK_as) {
            if (!ast_next_token(state) || !ast_next_token(state) ||
                state->token.kind != TK_Symbol) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_Symbol,
                    state->token.kind);
            }
            branch.binder_symbol_handle = state->token.value.symbol_handle;
            branch.binder_token_index   = state->token.token_index;
            if (!ast_next_token(state)) {
                return false;
            }
        }
        if (state->token.kind == TK_on) {
            if (!ast_next_token(state) || !ast_next_token(state) ||
                !ast_parse_expr_bp(state, 0, &branch.guard_node_index)) {
                return false;
            }
        }
        if (state->token.kind != TK_FatArrow) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_FatArrow,
                state->token.kind);
        }
        if (state->token.token_index == state->token_index &&
            !ast_next_token(state)) {
            return false;
        }
        if (!ast_next_token(state) ||
            !ast_parse_on_branch_expr(state, &branch.expr_node_index)) {
            return false;
        }
        array_push(*branches, branch);
    }
    return ast_expect_token(state, TK_RBrace);
}

internal bool ast_on_else_is_pattern_table(const AstParseState* state)
{
    u32 depth = 0;
    for (u32 i = state->token_index; i < array_count(state->lexer->tokens);
         ++i) {
        TokenKind kind = state->lexer->tokens[i].kind;
        if (kind == TK_LBrace || kind == TK_LParen || kind == TK_LBracket) {
            depth++;
        } else if (kind == TK_RBrace || kind == TK_RParen ||
                   kind == TK_RBracket) {
            if (depth == 0) {
                return false;
            }
            depth--;
        } else if (kind == TK_FatArrow && depth == 0) {
            return true;
        }
    }
    return false;
}

internal bool ast_on_expr_is_condition_shaped(const AstParseState* state,
                                              u32                  node_index)
{
    if (node_index >= array_count(state->nodes)) {
        return false;
    }
    switch (state->nodes[node_index].kind) {
    case AK_BoolLiteral:
    case AK_LogicalNot:
    case AK_Equal:
    case AK_NotEqual:
    case AK_Less:
    case AK_LessEqual:
    case AK_Greater:
    case AK_GreaterEqual:
    case AK_InRange:
    case AK_LogicalAnd:
    case AK_LogicalOr:
        return true;
    default:
        return false;
    }
}

// Normalise a bare else handler into a private payload binder and append
// ordinary propagation inside the handler scope, so its defers/undos
// see the failure exit and the original operation is evaluated only once.
internal bool ast_parse_failure_handler(AstParseState* state,
                                        AstToken       handler_token,
                                        u32            condition,
                                        u32*           out_node)
{
    u32 else_token = state->token.token_index;
    if (!ast_next_token(state)) {
        return false;
    }
    u32 propagation_token = else_token;
    u32 error_binder = U32_MAX, error_token = U32_MAX;
    if (!ast_parse_on_extract_binder(state, &error_binder, &error_token)) {
        return false;
    }
    char            name[64];
    InternAddResult ignored = {0};
    snprintf(
        name, sizeof(name), "$on_payload_%u", (u32)array_count(state->nodes));
    u32 payload = lex_add_symbol(
        state->lexer, string_from((u8*)name, strlen(name)), &ignored);
    u32 success;
    if (!ast_emit_node(state,
                       (AstNode){.kind        = AK_SymbolRef,
                                 .token_index = handler_token.token_index,
                                 .a           = payload},
                       &success)) {
        return false;
    }
    if (state->token.kind != TK_LBrace) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_LBrace,
                                         state->token.kind);
    }
    u32  handler;
    bool boundary                   = state->allow_statement_boundary;
    state->allow_statement_boundary = true;
    bool parsed                     = ast_parse_on_branch_expr(state, &handler);
    state->allow_statement_boundary = boundary;
    if (!parsed) {
        return false;
    }
    // Ordinary extraction handler braces are statement scopes, not value
    // blocks.
    if (state->nodes[handler].kind == AK_ExprBlock &&
        state->lexer->tokens[state->nodes[handler].token_index].kind ==
            TK_LBrace) {
        u32 body = state->nodes[handler].a;
        ASSERT(handler + 1 == array_count(state->nodes),
               "Expected final branch wrapper");
        array_pop(state->nodes);
        handler = body;
    }
    bool implicit_error = false;
    if (error_binder == U32_MAX &&
        state->nodes[condition].kind == AK_SymbolRef &&
        ast_on_branch_references_symbol(
            state, success + 1, state->nodes[condition].a)) {
        error_binder   = state->nodes[condition].a;
        error_token    = state->nodes[condition].token_index;
        implicit_error = true;
    }
    u32 wrapper = U32_MAX;
    {
        if (state->nodes[handler].kind != AK_Block) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_LBrace,
                state->token.kind);
        }
        snprintf(name, sizeof(name), "$on_wrapper_%u", success);
        wrapper = lex_add_symbol(
            state->lexer, string_from((u8*)name, strlen(name)), &ignored);
        u32 ref, forward, statement;
        if (!ast_emit_node(state,
                           (AstNode){.kind        = AK_SymbolRef,
                                     .token_index = propagation_token,
                                     .a           = wrapper},
                           &ref) ||
            !ast_emit_node(state,
                           (AstNode){.kind        = AK_Propagate,
                                     .token_index = propagation_token,
                                     .a           = ref,
                                     .flags       = ANF_ImplicitPropagation},
                           &forward) ||
            !ast_emit_node(state,
                           (AstNode){.kind        = AK_Statement,
                                     .token_index = propagation_token,
                                     .a           = forward,
                                     .flags       = ANF_ImplicitPropagation},
                           &statement)) {
            return false;
        }
        state->nodes[handler].b = (u32)array_count(state->nodes);
    }
    u32 first = (u32)array_count(state->on_branches);
    array_push(state->on_branches,
               ((AstOnBranch){.token_index          = handler_token.token_index,
                              .expr_node_index      = success,
                              .guard_node_index     = U32_MAX,
                              .binder_symbol_handle = payload,
                              .binder_token_index   = U32_MAX,
                              .flags                = AOBF_ImplicitBinder}));
    array_push(
        state->on_branches,
        ((AstOnBranch){.token_index      = else_token,
                       .expr_node_index  = handler,
                       .guard_node_index = U32_MAX,
                       .flags = AOBF_Else |
                                (implicit_error ? AOBF_ImplicitBinder : 0),
                       .binder_symbol_handle = error_binder,
                       .binder_token_index   = error_token}));
    u32 index = (u32)array_count(state->ons);
    array_push(state->ons,
               ((AstOnInfo){.kind              = AOK_Extract,
                            .shorthand         = true,
                            .propagate_failure = true,
                            .wrapper_symbol    = wrapper,
                            .first_branch      = first,
                            .branch_count      = 2}));
    return ast_emit_node(state,
                         (AstNode){.kind        = AK_On,
                                   .token_index = handler_token.token_index,
                                   .a           = condition,
                                   .b           = index},
                         out_node);
}

internal bool
ast_parse_on_expr(AstParseState* state, AstToken on_token, u32* out_node)
{
    if (!ast_next_token(state)) {
        return error_0201_missing_value(
            state->token.source, ast_token_span(state, &on_token), TK_FatArrow);
    }

    if (state->token.kind == TK_LBrace) {
        Array(AstOnBranch) branches = NULL;
        if (!ast_next_token(state)) {
            return error_0201_missing_value(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_else);
        }

        while (state->token.kind != TK_RBrace) {
            if (state->token.kind == TK_EOF) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_RBrace,
                    state->token.kind);
            }

            if (state->token.token_index == state->token_index &&
                !ast_next_token(state)) {
                return error_0201_missing_value(
                    state->token.source,
                    ast_token_span(state, &state->token),
                    TK_RBrace);
            }

            AstOnBranch branch          = {0};
            branch.token_index          = state->token.token_index;
            branch.pattern_index        = U32_MAX;
            branch.pattern_count        = 0;
            branch.binder_symbol_handle = U32_MAX;
            branch.binder_token_index   = U32_MAX;
            branch.guard_node_index     = U32_MAX;
            branch.error_token_index    = U32_MAX;

            if (state->token.kind == TK_else) {
                branch.flags = AOBF_Else;
                if (!ast_next_token(state)) {
                    return error_0201_missing_value(
                        state->token.source,
                        ast_token_span(state, &state->token),
                        TK_FatArrow);
                }
            } else {
                bool saved_statement_boundary = state->allow_statement_boundary;
                state->allow_statement_boundary = true;
                if (!ast_parse_expr_bp(state, 0, &branch.guard_node_index)) {
                    state->allow_statement_boundary = saved_statement_boundary;
                    return false;
                }
                state->allow_statement_boundary = saved_statement_boundary;
            }

            if (state->token.kind != TK_FatArrow) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_FatArrow,
                    state->token.kind);
            }
            if (state->token.token_index == state->token_index &&
                !ast_next_token(state)) {
                return error_0201_missing_value(
                    state->token.source,
                    ast_token_span(state, &state->token),
                    TK_RBrace);
            }
            if (!ast_next_token(state)) {
                return error_0201_missing_value(
                    state->token.source,
                    ast_token_span(state, &state->token),
                    TK_RBrace);
            }

            bool saved_statement_boundary   = state->allow_statement_boundary;
            state->allow_statement_boundary = true;
            bool parsed_branch_expr =
                ast_parse_on_branch_expr(state, &branch.expr_node_index);
            state->allow_statement_boundary = saved_statement_boundary;
            if (!parsed_branch_expr) {
                return false;
            }
            array_push(branches, branch);

            if (branch.flags & AOBF_Else) {
                break;
            }
        }

        if (state->token.kind != TK_RBrace) {
            array_free(branches);
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_RBrace,
                state->token.kind);
        }
        if (!ast_expect_token(state, TK_RBrace)) {
            array_free(branches);
            return false;
        }

        u32 on_index     = (u32)array_count(state->ons);
        u32 first_branch = (u32)array_count(state->on_branches);
        u32 branch_count = (u32)array_count(branches);
        for (u32 i = 0; i < branch_count; ++i) {
            array_push(state->on_branches, branches[i]);
        }
        array_free(branches);
        array_push(state->ons,
                   (AstOnInfo){
                       .kind         = AOK_Condition,
                       .first_branch = first_branch,
                       .branch_count = branch_count,
                   });

        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_On,
                                 .token_index = on_token.token_index,
                                 .a           = U32_MAX,
                                 .b           = on_index,
                             },
                             out_node);
    }

    u32  condition_node                    = 0;
    bool previous_stop_before_block_lbrace = state->stop_before_block_lbrace;
    bool previous_stop_before_on_branch_head =
        state->stop_before_on_branch_head;
    state->stop_before_block_lbrace   = true;
    state->stop_before_on_branch_head = false;
    bool parsed_condition =
        ast_parse_expr_bp(state, AST_BP_HANDLER, &condition_node);
    state->stop_before_block_lbrace   = previous_stop_before_block_lbrace;
    state->stop_before_on_branch_head = previous_stop_before_on_branch_head;
    if (!parsed_condition) {
        return false;
    }

    ErrorSpan possible_extract_binder        = {0};
    bool      possible_missing_extract_arrow = false;
    if (condition_node < array_count(state->nodes)) {
        const AstNode* condition = &state->nodes[condition_node];
        if (condition->kind == AK_Index &&
            condition->a < array_count(state->nodes) &&
            condition->b < array_count(state->nodes) &&
            state->nodes[condition->a].kind == AK_Call &&
            state->nodes[condition->b].kind == AK_SymbolRef &&
            condition->token_index < array_count(state->lexer->tokens)) {
            const Token*   open = &state->lexer->tokens[condition->token_index];
            const AstNode* binder = &state->nodes[condition->b];
            const Token*   binder_token =
                &state->lexer->tokens[binder->token_index];
            possible_extract_binder = (ErrorSpan){
                .start = open->offset,
                .end   = lex_token_end_offset(state->lexer, binder_token),
            };
            possible_missing_extract_arrow = true;
        }
    }

    if (state->token.kind == TK_LBrace) {
        Array(AstOnBranch) branches = NULL;
        if (state->token.token_index == state->token_index &&
            !ast_next_token(state)) {
            return error_0201_missing_value(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_else);
        }
        if (!ast_peek_token(state)) {
            return error_0201_missing_value(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_else);
        }
        if (ast_on_expr_is_condition_shaped(state, condition_node) &&
            !ast_on_else_is_pattern_table(state)) {
            return error_0201_missing_value_ex(
                state->token.source,
                ast_token_span(state, &state->token),
                state->token.kind,
                NULL,
                "If you intended an if-like conditional, add `=>` before the "
                "block: `on condition => { ... }`");
        }

        while (state->token.kind != TK_RBrace) {
            if (state->token.kind == TK_EOF) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_RBrace,
                    state->token.kind);
            }

            if (state->token.token_index == state->token_index &&
                !ast_next_token(state)) {
                return error_0201_missing_value(
                    state->token.source,
                    ast_token_span(state, &state->token),
                    TK_RBrace);
            }

            AstOnBranch branch          = {0};
            branch.token_index          = state->token.token_index;
            branch.binder_symbol_handle = U32_MAX;
            branch.binder_token_index   = U32_MAX;
            branch.guard_node_index     = U32_MAX;
            branch.error_token_index    = U32_MAX;
            if (state->token.kind == TK_else) {
                branch.flags = AOBF_Else;
                if (!ast_next_token(state)) {
                    return error_0201_missing_value(
                        state->token.source,
                        ast_token_span(state, &state->token),
                        TK_RBrace);
                }
                if (state->token.kind == TK_as) {
                    if (state->token.token_index == state->token_index &&
                        !ast_next_token(state)) {
                        return error_0201_missing_value(
                            state->token.source,
                            ast_token_span(state, &state->token),
                            TK_Symbol);
                    }
                    if (!ast_next_token(state) ||
                        state->token.kind != TK_Symbol) {
                        return error_0203_expected_token(
                            state->lexer->source,
                            ast_token_span(state, &state->token),
                            TK_Symbol,
                            state->token.kind);
                    }
                    branch.binder_symbol_handle =
                        state->token.value.symbol_handle;
                    branch.binder_token_index = state->token.token_index;
                    if (!ast_next_token(state)) {
                        return error_0201_missing_value(
                            state->token.source,
                            ast_token_span(state, &state->token),
                            TK_FatArrow);
                    }
                }
                if (state->token.kind != TK_FatArrow) {
                    return error_0201_missing_value(
                        state->token.source,
                        ast_token_span(state, &state->token),
                        TK_RBrace);
                }
                if (state->token.token_index == state->token_index &&
                    !ast_next_token(state)) {
                    return error_0201_missing_value(
                        state->token.source,
                        ast_token_span(state, &state->token),
                        TK_RBrace);
                }
                if (!ast_next_token(state)) {
                    return error_0201_missing_value(
                        state->token.source,
                        ast_token_span(state, &state->token),
                        TK_RBrace);
                }
            } else {
                Array(u32) branch_patterns = NULL;
                for (;;) {
                    u32 pattern_root = 0;
                    if (ast_pattern_starts_braced_enum_variant(state)) {
                        if (!ast_parse_enum_variant_pattern(state,
                                                            &pattern_root)) {
                            array_free(branch_patterns);
                            return false;
                        }
                    } else if (!ast_parse_pattern(state, &pattern_root)) {
                        array_free(branch_patterns);
                        return false;
                    }
                    if (pattern_root < array_count(state->patterns) &&
                        state->patterns[pattern_root].kind == APK_Value &&
                        state->patterns[pattern_root].a <
                            array_count(state->nodes) &&
                        state->nodes[state->patterns[pattern_root].a].kind ==
                            AK_ErrorInject) {
                        branch.error_token_index =
                            state->nodes[state->patterns[pattern_root].a]
                                .token_index;
                        state->patterns[pattern_root].a =
                            state->nodes[state->patterns[pattern_root].a].a;
                        branch.flags |= AOBF_Error;
                    }
                    array_push(branch_patterns, pattern_root);
                    if (state->token.kind != TK_Comma &&
                        ast_peek_kind_at(state, 0) != TK_Comma) {
                        break;
                    }
                    if (state->token.kind != TK_Comma &&
                        !ast_next_token(state)) {
                        array_free(branch_patterns);
                        return error_0201_missing_value(
                            state->token.source,
                            ast_token_span(state, &state->token),
                            TK_FatArrow);
                    }
                    ASSERT(state->token.kind == TK_Comma,
                           "Expected current token to be comma");
                    while (state->token.kind == TK_Comma) {
                        if (!ast_next_token(state)) {
                            array_free(branch_patterns);
                            return error_0201_missing_value(
                                state->token.source,
                                ast_token_span(state, &state->token),
                                TK_FatArrow);
                        }
                    }
                    if (state->token.kind == TK_FatArrow) {
                        array_free(branch_patterns);
                        return error_0201_missing_value(
                            state->token.source,
                            ast_token_span(state, &state->token),
                            TK_Symbol);
                    }
                }
                branch.pattern_index = (u32)array_count(state->pattern_items);
                branch.pattern_count = (u32)array_count(branch_patterns);
                for (u32 pattern = 0; pattern < branch.pattern_count;
                     ++pattern) {
                    array_push(state->pattern_items, branch_patterns[pattern]);
                }
                array_free(branch_patterns);
                if (state->token.kind == TK_Bang) {
                    branch.flags |= AOBF_Error;
                    branch.error_token_index = state->token.token_index;
                    if (!ast_next_token(state)) {
                        return error_0201_missing_value(
                            state->token.source,
                            ast_token_span(state, &state->token),
                            TK_FatArrow);
                    }
                }
                if (state->token.kind == TK_as) {
                    if (state->token.token_index == state->token_index &&
                        !ast_next_token(state)) {
                        return error_0201_missing_value(
                            state->token.source,
                            ast_token_span(state, &state->token),
                            TK_Symbol);
                    }
                    if (!ast_next_token(state) ||
                        state->token.kind != TK_Symbol) {
                        return error_0203_expected_token(
                            state->lexer->source,
                            ast_token_span(state, &state->token),
                            TK_Symbol,
                            state->token.kind);
                    }
                    branch.binder_symbol_handle =
                        state->token.value.symbol_handle;
                    branch.binder_token_index = state->token.token_index;
                    if (!ast_next_token(state)) {
                        return error_0201_missing_value(
                            state->token.source,
                            ast_token_span(state, &state->token),
                            TK_FatArrow);
                    }
                }
                if (state->token.kind == TK_on) {
                    AstToken guard_token = state->token;
                    if (state->token.token_index == state->token_index &&
                        !ast_next_token(state)) {
                        return error_0201_missing_value(
                            state->token.source,
                            ast_token_span(state, &guard_token),
                            TK_FatArrow);
                    }
                    if (!ast_next_token(state)) {
                        return error_0201_missing_value(
                            state->token.source,
                            ast_token_span(state, &guard_token),
                            TK_FatArrow);
                    }
                    u32 guard_node = U32_MAX;
                    if (!ast_parse_expr_bp(state, 0, &guard_node)) {
                        return false;
                    }
                    branch.guard_node_index = guard_node;
                }
                if (state->token.kind != TK_FatArrow) {
                    if (possible_missing_extract_arrow &&
                        state->token.kind == TK_RBrace) {
                        return error_0212_missing_on_extract_arrow(
                            state->lexer->source,
                            possible_extract_binder,
                            ast_token_span(state, &state->token));
                    }
                    return error_0203_expected_token(
                        state->lexer->source,
                        ast_token_span(state, &state->token),
                        TK_FatArrow,
                        state->token.kind);
                }
                if (state->token.token_index == state->token_index &&
                    !ast_next_token(state)) {
                    return error_0201_missing_value(
                        state->token.source,
                        ast_token_span(state, &state->token),
                        TK_RBrace);
                }
                if (!ast_next_token(state)) {
                    return error_0201_missing_value(
                        state->token.source,
                        ast_token_span(state, &state->token),
                        TK_RBrace);
                }
            }

            bool saved_statement_boundary   = state->allow_statement_boundary;
            state->allow_statement_boundary = true;
            bool parsed_branch_expr =
                ast_parse_on_branch_expr(state, &branch.expr_node_index);
            state->allow_statement_boundary = saved_statement_boundary;
            if (!parsed_branch_expr) {
                array_free(branches);
                return false;
            }

            array_push(branches, branch);

            if (branch.flags & AOBF_Else) {
                break;
            }
        }

        if (state->token.kind != TK_RBrace) {
            return error_0203_expected_token(
                state->lexer->source,
                ast_token_span(state, &state->token),
                TK_RBrace,
                state->token.kind);
        }
        if (!ast_expect_token(state, TK_RBrace)) {
            array_free(branches);
            return false;
        }

        // An enclosing table's `else =>` / `else as name =>` is not
        // the braced error handler belonging to this nested value-on.
        if (ast_peek_kind_at(state, 0) == TK_else &&
            ast_peek_kind_at(state, 1) != TK_FatArrow &&
            ast_peek_kind_at(state, 1) != TK_as) {
            if (!ast_expect_token(state, TK_else)) {
                array_free(branches);
                return false;
            }
            AstToken else_token = state->token;
            if (!ast_expect_token(state, TK_LBrace)) {
                array_free(branches);
                return false;
            }
            if (ast_on_else_is_pattern_table(state)) {
                if (!ast_parse_on_error_pattern_table(state, &branches)) {
                    array_free(branches);
                    return false;
                }
            } else {
                AstOnBranch branch = {
                    .token_index          = else_token.token_index,
                    .pattern_index        = U32_MAX,
                    .pattern_count        = 0,
                    .guard_node_index     = U32_MAX,
                    .flags                = AOBF_Else,
                    .binder_symbol_handle = U32_MAX,
                    .binder_token_index   = U32_MAX,
                };
                if (!ast_parse_on_branch_expr(state, &branch.expr_node_index)) {
                    array_free(branches);
                    return false;
                }
                array_push(branches, branch);
            }
        }

        u32 on_index     = (u32)array_count(state->ons);
        u32 first_branch = (u32)array_count(state->on_branches);
        u32 branch_count = (u32)array_count(branches);
        for (u32 i = 0; i < branch_count; ++i) {
            array_push(state->on_branches, branches[i]);
        }
        array_free(branches);
        array_push(state->ons,
                   (AstOnInfo){
                       .kind         = AOK_Value,
                       .first_branch = first_branch,
                       .branch_count = branch_count,
                   });

        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_On,
                                 .token_index = on_token.token_index,
                                 .a           = condition_node,
                                 .b           = on_index,
                             },
                             out_node);
    }

    if (state->token.kind == TK_else) {
        return error_0204_unexpected_token_here(
            state->lexer->source,
            ast_token_span(state, &state->token),
            TK_else,
            "The omitted-success `on ... else` forms have been removed",
            "Use `expression else [error] { ... }`, or keep `on expression => "
            "[value] { ... } else [error] { ... }` for full extraction");
    }
    if (state->token.kind != TK_FatArrow) {
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_FatArrow,
                                         state->token.kind);
    }

    if (state->token.token_index == state->token_index &&
        !ast_next_token(state)) {
        return error_0201_missing_value(
            state->token.source, ast_token_span(state, &state->token), TK_else);
    }
    if (!ast_next_token(state)) {
        return error_0201_missing_value(
            state->token.source, ast_token_span(state, &state->token), TK_else);
    }

    u32 success_binder       = U32_MAX;
    u32 success_binder_token = U32_MAX;
    if (!ast_parse_on_extract_binder(
            state, &success_binder, &success_binder_token)) {
        return false;
    }
    bool success_binder_is_implicit = false;

    u32  true_expr_node             = 0;
    u32  true_expr_first_node       = (u32)array_count(state->nodes);
    bool saved_statement_boundary   = state->allow_statement_boundary;
    state->allow_statement_boundary = true;
    bool parsed_true_expr = ast_parse_on_branch_expr(state, &true_expr_node);
    state->allow_statement_boundary = saved_statement_boundary;
    if (!parsed_true_expr) {
        return false;
    }
    if (success_binder == U32_MAX &&
        state->nodes[condition_node].kind == AK_SymbolRef &&
        ast_on_branch_references_symbol(
            state, true_expr_first_node, state->nodes[condition_node].a)) {
        success_binder             = state->nodes[condition_node].a;
        success_binder_token       = state->nodes[condition_node].token_index;
        success_binder_is_implicit = true;
    }

    if (state->token.kind != TK_else) {
        if (state->allow_statement_boundary) {
            u32 true_node    = 0;
            u32 true_pattern = 0;
            if (!ast_emit_node(state,
                               (AstNode){
                                   .kind        = AK_BoolLiteral,
                                   .token_index = on_token.token_index,
                                   .a           = 1,
                               },
                               &true_node)) {
                return false;
            }
            true_pattern = (u32)array_count(state->patterns);
            array_push(state->patterns,
                       (AstPattern){
                           .kind        = APK_Value,
                           .token_index = on_token.token_index,
                           .a           = true_node,
                       });
            u32 first_pattern = (u32)array_count(state->pattern_items);
            array_push(state->pattern_items, true_pattern);
            u32 first_branch = (u32)array_count(state->on_branches);
            array_push(state->on_branches,
                       (AstOnBranch){
                           .token_index          = on_token.token_index,
                           .pattern_index        = first_pattern,
                           .expr_node_index      = true_expr_node,
                           .pattern_count        = 1,
                           .guard_node_index     = U32_MAX,
                           .flags                = success_binder_is_implicit
                                                       ? AOBF_ImplicitBinder
                                                       : AOBF_None,
                           .binder_symbol_handle = success_binder,
                           .binder_token_index   = success_binder_token,
                       });

            u32 on_index = (u32)array_count(state->ons);
            array_push(state->ons,
                       (AstOnInfo){
                           .kind         = success_binder != U32_MAX &&
                                                   !success_binder_is_implicit
                                               ? AOK_Extract
                                               : AOK_Bool,
                           .first_branch = first_branch,
                           .branch_count = 1,
                       });

            return ast_emit_node(state,
                                 (AstNode){
                                     .kind        = AK_On,
                                     .token_index = on_token.token_index,
                                     .a           = condition_node,
                                     .b           = on_index,
                                 },
                                 out_node);
        }
        return error_0203_expected_token(state->lexer->source,
                                         ast_token_span(state, &state->token),
                                         TK_else,
                                         state->token.kind);
    }

    if (state->token.token_index == state->token_index &&
        !ast_next_token(state)) {
        return error_0201_missing_value(
            state->token.source, ast_token_span(state, &state->token), TK_EOF);
    }
    if (!ast_next_token(state)) {
        return error_0201_missing_value(
            state->token.source, ast_token_span(state, &state->token), TK_EOF);
    }

    u32 error_binder       = U32_MAX;
    u32 error_binder_token = U32_MAX;
    if (!ast_parse_on_extract_binder(
            state, &error_binder, &error_binder_token)) {
        return false;
    }
    bool error_binder_is_implicit   = false;

    u32 false_expr_node             = 0;
    u32 false_expr_first_node       = (u32)array_count(state->nodes);
    saved_statement_boundary        = state->allow_statement_boundary;
    state->allow_statement_boundary = true;
    bool parsed_false_expr = ast_parse_on_branch_expr(state, &false_expr_node);
    state->allow_statement_boundary = saved_statement_boundary;
    if (!parsed_false_expr) {
        return false;
    }
    if (error_binder == U32_MAX &&
        state->nodes[condition_node].kind == AK_SymbolRef &&
        ast_on_branch_references_symbol(
            state, false_expr_first_node, state->nodes[condition_node].a)) {
        error_binder             = state->nodes[condition_node].a;
        error_binder_token       = state->nodes[condition_node].token_index;
        error_binder_is_implicit = true;
    }

    u32 true_node    = 0;
    u32 true_pattern = 0;
    if (!ast_emit_node(state,
                       (AstNode){
                           .kind        = AK_BoolLiteral,
                           .token_index = on_token.token_index,
                           .a           = 1,
                       },
                       &true_node)) {
        return false;
    }
    true_pattern = (u32)array_count(state->patterns);
    array_push(state->patterns,
               (AstPattern){
                   .kind        = APK_Value,
                   .token_index = on_token.token_index,
                   .a           = true_node,
               });
    u32 first_pattern = (u32)array_count(state->pattern_items);
    array_push(state->pattern_items, true_pattern);
    u32 first_branch = (u32)array_count(state->on_branches);
    array_push(state->on_branches,
               (AstOnBranch){
                   .token_index      = on_token.token_index,
                   .pattern_index    = first_pattern,
                   .expr_node_index  = true_expr_node,
                   .pattern_count    = 1,
                   .guard_node_index = U32_MAX,
                   .flags = success_binder_is_implicit ? AOBF_ImplicitBinder
                                                       : AOBF_None,
                   .binder_symbol_handle = success_binder,
                   .binder_token_index   = success_binder_token,
               });
    array_push(
        state->on_branches,
        (AstOnBranch){
            .token_index      = on_token.token_index,
            .expr_node_index  = false_expr_node,
            .guard_node_index = U32_MAX,
            .flags = AOBF_Else | (error_binder_is_implicit ? AOBF_ImplicitBinder
                                                           : AOBF_None),
            .binder_symbol_handle = error_binder,
            .binder_token_index   = error_binder_token,
        });

    u32 on_index = (u32)array_count(state->ons);
    array_push(
        state->ons,
        (AstOnInfo){
            .kind =
                (success_binder != U32_MAX && !success_binder_is_implicit) ||
                        (error_binder != U32_MAX && !error_binder_is_implicit)
                    ? AOK_Extract
                    : AOK_Bool,
            .first_branch = first_branch,
            .branch_count = 2,
        });

    return ast_emit_node(state,
                         (AstNode){
                             .kind        = AK_On,
                             .token_index = on_token.token_index,
                             .a           = condition_node,
                             .b           = on_index,
                         },
                         out_node);
}

// Pratt parsing terminology:
//
// - `nud` ("null denotation") parses a token that starts an expression, such
//   as an integer literal, a prefix unary operator, or a parenthesized group.
// - `led` ("left denotation") parses a token that continues an expression
//   after a left-hand side already exists, such as a binary operator.
//
// Example:
// - In `-2`, `-` is handled by `nud`.
// - In `1 - 2`, `-` is handled by `led`.

//------------------------------------------------------------------------------
// Parse the current token as the start of an expression fragment.

internal bool ast_parse_nud(AstParseState* state, AstToken token, u32* out_node)
{
    switch (token.kind) {
    case TK_Integer:
        {
            AstNode node = {
                .kind        = AK_IntegerLiteral,
                .token_index = token.token_index,
                .a           = token.value.integer_index,
            };
            return ast_emit_node(state, node, out_node);
        }
    case TK_Float:
        {
            AstNode node = {
                .kind        = AK_FloatLiteral,
                .token_index = token.token_index,
                .a           = token.value.float_index,
            };
            return ast_emit_node(state, node, out_node);
        }
    case TK_String:
    case TK_CString:
        {
            AstNode node = {
                .kind        = AK_StringLiteral,
                .token_index = token.token_index,
                .a           = token.value.string_index,
            };
            return ast_emit_node(state, node, out_node);
        }
    case TK_yes:
    case TK_no:
        {
            AstNode node = {
                .kind        = AK_BoolLiteral,
                .token_index = token.token_index,
                .a           = (token.kind == TK_yes) ? 1u : 0u,
            };
            return ast_emit_node(state, node, out_node);
        }
    case TK_nil:
        {
            AstNode node = {
                .kind        = AK_NilLiteral,
                .token_index = token.token_index,
            };
            return ast_emit_node(state, node, out_node);
        }
    case TK_InterpolatedStringStart:
        return ast_parse_interpolated_string(state, token, out_node);
    case TK_Symbol:
        {
            AstNode node = {
                .kind        = AK_SymbolRef,
                .token_index = token.token_index,
                .a           = token.value.symbol_handle,
            };
            return ast_emit_node(state, node, out_node);
        }
    case TK_Minus:
    case TK_Bang:
    case TK_Tilde:
    case TK_Caret:
        {
            u32 rhs;
            if (!ast_next_token(state)) {
                return error_0201_missing_value(
                    state->token.source,
                    ast_token_span(state, &state->token),
                    state->token.kind);
            }
            if (!ast_parse_expr_bp(state, AST_BP_PREFIX, &rhs)) {
                return false;
            }

            AstNode node = {
                .kind        = token.kind == TK_Bang    ? AK_LogicalNot
                               : token.kind == TK_Tilde ? AK_BitwiseNot
                               : token.kind == TK_Caret ? AK_AddressOf
                                                        : AK_IntegerNegate,
                .token_index = token.token_index,
                .a           = rhs,
            };
            return ast_emit_node(state, node, out_node);
        }
    case TK_LParen:
        {
            if (!ast_next_token(state)) {
                return error_0201_missing_value(
                    state->token.source,
                    ast_token_span(state, &state->token),
                    state->token.kind);
            }

            Array(u32) items = NULL;
            u32 item_count   = 0;
            u32 item         = 0;
            if (!ast_parse_expr_bp(state, 0, &item)) {
                array_free(items);
                return false;
            }
            array_push(items, item);
            item_count++;

            bool is_tuple = false;
            for (;;) {
                if (state->token.kind == TK_Comma) {
                    is_tuple           = true;
                    state->token_index = state->token.token_index + 1;
                    if (ast_expr_cursor_kind(state) == TK_RParen) {
                        if (!ast_next_token(state)) {
                            array_free(items);
                            return false;
                        }
                        break;
                    }
                    if (!ast_next_token(state)) {
                        array_free(items);
                        return false;
                    }
                } else if (ast_expr_cursor_kind(state) == TK_Comma) {
                    is_tuple = true;
                    if (!ast_expect_token(state, TK_Comma)) {
                        array_free(items);
                        return false;
                    }
                    if (!ast_next_token(state)) {
                        array_free(items);
                        return false;
                    }
                    if (state->token.kind == TK_RParen) {
                        break;
                    }
                } else {
                    break;
                }

                u32 next_item = 0;
                if (!ast_parse_expr_bp(state, 0, &next_item)) {
                    array_free(items);
                    return false;
                }
                array_push(items, next_item);
                item_count++;
            }

            if (!is_tuple) {
                array_free(items);
                *out_node = item;
                return ast_expect_token(state, TK_RParen);
            }
            if (state->token.kind == TK_RParen &&
                state->token_index == state->token.token_index) {
                if (!ast_next_token(state)) {
                    array_free(items);
                    return false;
                }
            } else if (state->token.kind != TK_RParen) {
                if (!ast_expect_token(state, TK_RParen)) {
                    array_free(items);
                    return false;
                }
            }
            u32 first_item = (u32)array_count(state->tuple_items);
            for (u32 i = 0; i < item_count; ++i) {
                array_push(state->tuple_items, items[i]);
            }
            array_free(items);
            return ast_emit_node(state,
                                 (AstNode){
                                     .kind        = AK_Tuple,
                                     .token_index = token.token_index,
                                     .a           = first_item,
                                     .b           = item_count,
                                 },
                                 out_node);
        }
    case TK_LBracket:
        {
            if (!ast_next_token(state)) {
                return error_0201_missing_value(
                    state->token.source,
                    ast_token_span(state, &state->token),
                    TK_RBracket);
            }

            Array(u32) items = NULL;
            if (state->token.kind != TK_RBracket) {
                for (;;) {
                    u32 item = 0;
                    if (!ast_parse_expr_bp(state, 0, &item)) {
                        array_free(items);
                        return false;
                    }
                    if (state->token.kind == TK_Range ||
                        state->token.kind == TK_RangeInclusive) {
                        if (array_count(items) > 0) {
                            break;
                        }
                        AstToken range_token = state->token;
                        if (!ast_next_token(state) || !ast_next_token(state)) {
                            array_free(items);
                            return error_0201_missing_value(
                                state->token.source,
                                ast_token_span(state, &range_token),
                                TK_Integer);
                        }
                        u32 end_node = 0;
                        if (!ast_parse_expr_bp(state, 0, &end_node)) {
                            array_free(items);
                            return false;
                        }
                        if (state->token.kind == TK_RBracket &&
                            state->token_index == state->token.token_index) {
                            if (!ast_next_token(state)) {
                                array_free(items);
                                return false;
                            }
                        } else if (state->token.kind != TK_RBracket) {
                            if (!ast_expect_token(state, TK_RBracket)) {
                                array_free(items);
                                return false;
                            }
                        }
                        array_free(items);
                        return ast_emit_node(
                            state,
                            (AstNode){
                                .kind        = range_token.kind == TK_Range
                                                   ? AK_RangeExclusive
                                                   : AK_RangeInclusive,
                                .token_index = range_token.token_index,
                                .a           = item,
                                .b           = end_node,
                            },
                            out_node);
                    }
                    array_push(items, item);

                    if (state->token.kind == TK_Comma) {
                        if (!ast_next_token(state)) {
                            array_free(items);
                            return false;
                        }
                        if (ast_peek_kind_at(state, 0) == TK_RBracket) {
                            if (!ast_expect_token(state, TK_RBracket)) {
                                array_free(items);
                                return false;
                            }
                            break;
                        }
                        if (!ast_next_token(state)) {
                            array_free(items);
                            return false;
                        }
                        continue;
                    }
                    if (ast_expr_cursor_kind(state) == TK_Comma) {
                        if (!ast_expect_token(state, TK_Comma)) {
                            array_free(items);
                            return false;
                        }
                        if (!ast_next_token(state)) {
                            array_free(items);
                            return false;
                        }
                        if (state->token.kind == TK_RBracket) {
                            break;
                        }
                        continue;
                    }
                    break;
                }
            }

            if (state->token.kind == TK_RBracket &&
                state->token_index == state->token.token_index) {
                if (!ast_next_token(state)) {
                    array_free(items);
                    return false;
                }
            } else if (state->token.kind != TK_RBracket) {
                if (!ast_expect_token(state, TK_RBracket)) {
                    array_free(items);
                    return false;
                }
            }

            u32 first_item = (u32)array_count(state->tuple_items);
            for (u32 i = 0; i < array_count(items); ++i) {
                array_push(state->tuple_items, items[i]);
            }
            u32 item_count = (u32)array_count(items);
            array_free(items);
            return ast_emit_node(state,
                                 (AstNode){
                                     .kind        = AK_Array,
                                     .token_index = token.token_index,
                                     .a           = first_item,
                                     .b           = item_count,
                                 },
                                 out_node);
        }
    case TK_LBrace:
        {
            u32 flags       = APLF_None;
            u32 first_field = 0;
            u32 field_count = 0;
            if (!ast_next_token(state)) {
                return error_0201_missing_value(state->token.source,
                                                ast_token_span(state, &token),
                                                TK_RBrace);
            }
            if (!ast_parse_plex_literal_fields(
                    state, &flags, &first_field, &field_count)) {
                return false;
            }

            u32 literal_index = (u32)array_count(state->plex_literals);
            array_push(state->plex_literals,
                       (AstPlexLiteralInfo){
                           .target_node_index = U32_MAX,
                           .first_field       = first_field,
                           .field_count       = field_count,
                           .flags             = flags,
                       });
            return ast_emit_node(state,
                                 (AstNode){
                                     .kind        = AK_Plex,
                                     .token_index = token.token_index,
                                     .a           = literal_index,
                                 },
                                 out_node);
        }
    case TK_fn:
        return ast_parse_declaration(state, out_node, false, ANF_None);
    case TK_on:
        return ast_parse_on_expr(state, token, out_node);
    case TK_for:
        return ast_parse_for(state, out_node);
    case TK_Dollar:
        {
            u32 label = U32_MAX;
            if (!ast_next_token(state)) {
                return error_0203_expected_token(state->lexer->source,
                                                 ast_token_span(state, &token),
                                                 TK_LBrace,
                                                 state->token.kind);
            }
            if (state->token.kind == TK_Symbol) {
                label = state->token.value.symbol_handle;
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
                                                 ast_token_span(state, &token),
                                                 TK_LBrace,
                                                 state->token.kind);
            }
            u32 block_node = 0;
            if (!ast_parse_nested_block(state, &block_node)) {
                return false;
            }
            return ast_emit_node(state,
                                 (AstNode){
                                     .kind        = AK_ExprBlock,
                                     .token_index = token.token_index,
                                     .a           = block_node,
                                     .b           = label,
                                 },
                                 out_node);
        }
    case TK_At:
        return ast_parse_builtin_macro(state, token, out_node);
    default:
        return error_0201_missing_value(
            token.source, ast_token_span(state, &token), token.kind);
    }
}

//------------------------------------------------------------------------------
// Parse the current token as an infix operator that extends an existing lhs.

internal bool ast_parse_led_impl(AstParseState* state,
                                 AstToken       op,
                                 u32            left_node,
                                 u32*           out_node)
{
    u8  left_bp    = 0;
    u8  right_bp   = 0;
    u32 right_node = 0;

    if (ast_token_is_assignment_operator(op.kind)) {
        *out_node = left_node;
        return ast_parse_assignment(state, out_node);
    }

    if (op.kind == TK_Caret) {
        AstNode node = {
            .kind        = AK_Deref,
            .token_index = op.token_index,
            .a           = left_node,
        };
        return ast_emit_node(state, node, out_node);
    }

    if (op.kind == TK_Bang || op.kind == TK_Question) {
        return ast_emit_node(
            state,
            (AstNode){
                .kind = op.kind == TK_Bang ? AK_ErrorInject : AK_Propagate,
                .token_index = op.token_index,
                .a           = left_node,
            },
            out_node);
    }

    if (!ast_infix_binding_power(op.kind, &left_bp, &right_bp)) {
        error_ice("Unhandled led token kind: %d", op.kind);
    }

    if (op.kind == TK_else) {
        return ast_parse_failure_handler(state, op, left_node, out_node);
    }

    if (op.kind == TK_LParen) {
        if (!ast_next_token(state)) {
            return error_0201_missing_value(
                state->token.source,
                ast_token_span(state, &state->token),
                state->token.kind);
        }

        bool empty_call      = state->token.kind == TK_RParen;
        Array(u32) arg_nodes = NULL;
        if (!empty_call) {
            for (;;) {
                right_node = 0;
                if (state->token.kind == TK_Symbol &&
                    ast_peek_kind_at(state, 0) == TK_Equal) {
                    AstToken name_token  = state->token;
                    u32      target_node = 0;
                    if (!ast_emit_node(
                            state,
                            (AstNode){
                                .kind        = AK_SymbolRef,
                                .token_index = name_token.token_index,
                                .a           = name_token.value.symbol_handle,
                            },
                            &target_node)) {
                        array_free(arg_nodes);
                        return false;
                    }
                    if (!ast_expect_token(state, TK_Equal) ||
                        !ast_next_token(state)) {
                        array_free(arg_nodes);
                        return error_0201_missing_value(
                            state->token.source,
                            ast_token_span(state, &state->token),
                            TK_RParen);
                    }

                    bool previous_boundary = state->allow_statement_boundary;
                    bool previous_param_separator =
                        state->stop_before_param_separator;
                    state->allow_statement_boundary    = true;
                    state->stop_before_param_separator = true;
                    bool parsed = ast_parse_expr_bp(state, 0, &right_node);
                    state->stop_before_param_separator =
                        previous_param_separator;
                    state->allow_statement_boundary = previous_boundary;
                    if (!parsed ||
                        !ast_emit_node(
                            state,
                            (AstNode){
                                .kind        = AK_Assign,
                                .token_index = name_token.token_index,
                                .a           = target_node,
                                .b           = right_node,
                            },
                            &right_node)) {
                        array_free(arg_nodes);
                        return false;
                    }
                } else {
                    bool previous_boundary = state->allow_statement_boundary;
                    bool previous_param_separator =
                        state->stop_before_param_separator;
                    state->allow_statement_boundary    = true;
                    state->stop_before_param_separator = true;
                    bool parsed = ast_parse_expr_bp(state, 0, &right_node);
                    state->stop_before_param_separator =
                        previous_param_separator;
                    state->allow_statement_boundary = previous_boundary;
                    if (!parsed) {
                        array_free(arg_nodes);
                        return false;
                    }
                }
                array_push(arg_nodes, right_node);
                if (state->token.kind == TK_Comma) {
                    if (!ast_next_token(state) || !ast_next_token(state)) {
                        array_free(arg_nodes);
                        return error_0201_missing_value(
                            state->token.source,
                            ast_token_span(state, &state->token),
                            TK_RParen);
                    }
                    continue;
                }
                if (!state->stop_before_param_separator &&
                    state->token.kind != TK_RParen &&
                    ast_peek_kind_at(state, 0) == TK_Comma) {
                    if (!ast_expect_token(state, TK_Comma) ||
                        !ast_next_token(state)) {
                        array_free(arg_nodes);
                        return error_0201_missing_value(
                            state->token.source,
                            ast_token_span(state, &state->token),
                            TK_RParen);
                    }
                    continue;
                }
                break;
            }
        }
        if (state->token.kind == TK_RParen) {
            state->token_index = state->token.token_index + 1;
        } else if (!ast_expect_token(state, TK_RParen)) {
            array_free(arg_nodes);
            return false;
        }

        u32 first_arg = (u32)array_count(state->call_args);
        for (u32 i = 0; i < array_count(arg_nodes); ++i) {
            array_push(state->call_args, arg_nodes[i]);
        }
        u32 arg_count = (u32)array_count(arg_nodes);
        array_free(arg_nodes);

        u32 call_index = (u32)array_count(state->calls);
        array_push(state->calls,
                   (AstCallInfo){
                       .first_arg = first_arg,
                       .arg_count = arg_count,
                   });

        AstNode node = {
            .kind        = AK_Call,
            .token_index = op.token_index,
            .a           = left_node,
            .b           = call_index,
        };
        return ast_emit_node(state, node, out_node);
    }

    if (op.kind == TK_LBracket) {
        if (!ast_next_token(state)) {
            return error_0201_missing_value(
                state->token.source, ast_token_span(state, &op), TK_RBracket);
        }
        u32  start_node = U32_MAX;
        u32  end_node   = U32_MAX;
        bool is_slice   = false;
        if (state->token.kind == TK_Range) {
            is_slice = true;
        } else {
            if (!ast_parse_expr_bp(state, 0, &start_node)) {
                return false;
            }
            if (state->token.kind == TK_Range) {
                is_slice = true;
            }
        }

        if (is_slice) {
            if (state->token.kind != TK_Range) {
                return error_0203_expected_token(state->lexer->source,
                                                 ast_token_span(state, &op),
                                                 TK_Range,
                                                 state->token.kind);
            }
            u32 range_token_index = state->token.token_index;
            do {
                if (!ast_next_token(state)) {
                    return error_0201_missing_value(state->token.source,
                                                    ast_token_span(state, &op),
                                                    TK_RBracket);
                }
            } while (state->token.token_index <= range_token_index);
            if (state->token.kind == TK_Less) {
                return error_0207_unexpected_operator(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    "`<`",
                    "after `..`",
                    "Exclusive end ranges and slices use `..`; inclusive "
                    "end forms use `..=`",
                    "Remove the `<` and keep `..` for an exclusive end "
                    "range or slice");
            }
            if (ast_token_starts_expression(state->token.kind)) {
                if (!ast_parse_expr_bp(state, 0, &end_node)) {
                    return false;
                }
            }
            bool bracket_already_consumed =
                state->token.kind == TK_RBracket &&
                state->token_index == state->token.token_index + 1;
            if (!bracket_already_consumed) {
                if (state->token.kind == TK_RBracket) {
                    if (!ast_next_token(state)) {
                        return error_0203_expected_token(
                            state->lexer->source,
                            ast_token_span(state, &state->token),
                            TK_RBracket,
                            TK_EOF);
                    }
                } else if (!ast_expect_token(state, TK_RBracket)) {
                    return false;
                }
            }
            u32 slice_index = (u32)array_count(state->slices);
            array_push(state->slices,
                       (AstSliceInfo){
                           .target_node_index = left_node,
                           .start_node_index  = start_node,
                           .end_node_index    = end_node,
                       });
            AstNode node = {
                .kind        = AK_Slice,
                .token_index = op.token_index,
                .a           = slice_index,
            };
            return ast_emit_node(state, node, out_node);
        }

        u32 close = op.token_index, depth = 0;
        for (; close < array_count(state->lexer->tokens); ++close) {
            TokenKind kind = state->lexer->tokens[close].kind;
            if (kind == TK_LBracket) {
                depth++;
            }
            if (kind == TK_RBracket && --depth == 0) {
                break;
            }
        }
        if ((state->token.kind == TK_Comma &&
             state->token.token_index < close) ||
            (ast_peek_kind_at(state, 0) == TK_Comma &&
             state->token_index < close)) {
            Array(u32) args = NULL;
            array_push(args, start_node);
            while ((state->token.kind == TK_Comma &&
                    state->token.token_index < close) ||
                   (ast_peek_kind_at(state, 0) == TK_Comma &&
                    state->token_index < close)) {
                // The expression cursor may already have consumed the comma.
                bool advanced;
                if (state->token.kind == TK_Comma) {
                    advanced = ast_next_token(state) && ast_next_token(state);
                } else {
                    while (state->token.kind != TK_Comma) {
                        if (!ast_next_token(state)) {
                            array_free(args);
                            return false;
                        }
                    }
                    advanced = ast_next_token(state);
                }
                if (!advanced) {
                    array_free(args);
                    return false;
                }
                u32 argument;
                if (!ast_parse_expr_bp(state, 0, &argument)) {
                    array_free(args);
                    return false;
                }
                array_push(args, argument);
            }
            u32 first = (u32)array_count(state->tuple_items);
            for (u32 i = 0; i < array_count(args); ++i) {
                array_push(state->tuple_items, args[i]);
            }
            u32 count = (u32)array_count(args);
            array_free(args);
            if (!ast_emit_node(state,
                               (AstNode){.kind        = AK_Tuple,
                                         .token_index = op.token_index,
                                         .a           = first,
                                         .b           = count},
                               &start_node)) {
                return false;
            }
        }
        if (!ast_expect_token(state, TK_RBracket)) {
            return false;
        }
        AstNode node = {
            .kind        = AK_Index,
            .token_index = op.token_index,
            .a           = left_node,
            .b           = start_node,
        };
        return ast_emit_node(state, node, out_node);
    }

    if (op.kind == TK_LBrace) {
        if (!ast_next_token(state)) {
            return error_0203_expected_token(state->lexer->source,
                                             ast_token_span(state, &op),
                                             TK_RBrace,
                                             TK_EOF);
        }
        u32 flags       = APLF_None;
        u32 first_field = 0;
        u32 field_count = 0;
        if (!ast_parse_plex_literal_fields(
                state, &flags, &first_field, &field_count)) {
            return false;
        }

        u32 literal_index = (u32)array_count(state->plex_literals);
        array_push(state->plex_literals,
                   (AstPlexLiteralInfo){
                       .target_node_index = left_node,
                       .first_field       = first_field,
                       .field_count       = field_count,
                       .flags             = flags,
                   });
        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_Plex,
                                 .token_index = op.token_index,
                                 .a           = literal_index,
                             },
                             out_node);
    }

    if (op.kind == TK_with) {
        if (!ast_next_token(state) || state->token.kind != TK_LBrace) {
            return error_0203_expected_token(state->lexer->source,
                                             ast_token_span(state, &op),
                                             TK_LBrace,
                                             state->token.kind);
        }
        if (!ast_next_token(state)) {
            return error_0203_expected_token(state->lexer->source,
                                             ast_token_span(state, &op),
                                             TK_RBrace,
                                             TK_EOF);
        }
        u32 flags       = APLF_None;
        u32 first_field = 0;
        u32 field_count = 0;
        if (!ast_parse_plex_literal_fields(
                state, &flags, &first_field, &field_count)) {
            return false;
        }

        u32 literal_index = (u32)array_count(state->plex_literals);
        array_push(state->plex_literals,
                   (AstPlexLiteralInfo){
                       .target_node_index = left_node,
                       .first_field       = first_field,
                       .field_count       = field_count,
                       .flags             = flags,
                   });
        return ast_emit_node(state,
                             (AstNode){
                                 .kind        = AK_PlexUpdate,
                                 .token_index = op.token_index,
                                 .a           = literal_index,
                             },
                             out_node);
    }

    if (op.kind == TK_Dot) {
        if (!ast_next_token(state)) {
            return error_0203_expected_token(state->lexer->source,
                                             ast_token_span(state, &op),
                                             TK_Symbol,
                                             TK_EOF);
        }
        if (state->token.kind == TK_Integer) {
            u64 field_index = ast_get_integer(
                state->lexer,
                &(AstNode){.kind        = AK_IntegerLiteral,
                           .token_index = state->token.token_index,
                           .a           = state->token.value.integer_index});
            if (field_index > UINT32_MAX) {
                return error_0203_expected_token(
                    state->lexer->source,
                    ast_token_span(state, &state->token),
                    TK_Integer,
                    TK_Integer);
            }
            AstNode node = {
                .kind        = AK_TupleField,
                .token_index = state->token.token_index,
                .a           = left_node,
                .b           = (u32)field_index,
            };
            return ast_emit_node(state, node, out_node);
        }
        if (state->token.kind == TK_as) {
            if (!ast_expect_token(state, TK_LParen) || !ast_next_token(state)) {
                return false;
            }

            u32 type_node  = U32_MAX;
            u32 extra_node = U32_MAX;
            if (state->token.kind != TK_RParen) {
                bool type_syntax = state->token.kind != TK_Symbol &&
                                   state->token.kind != TK_LParen &&
                                   ast_token_starts_type_syntax(
                                       state, state->token.token_index);
                if (type_syntax) {
                    if (!ast_parse_type(state, &type_node)) {
                        return false;
                    }
                } else if (!ast_parse_expr(state, &extra_node)) {
                    return false;
                }
                bool comma = state->token.kind == TK_Comma;
                if (!comma && ast_peek_token(state)) {
                    comma = state->token.kind == TK_Comma;
                }
                if (comma) {
                    if (type_node == U32_MAX) {
                        type_node = extra_node;
                    }
                    if (!ast_expect_token(state, TK_Comma) ||
                        !ast_next_token(state) ||
                        !ast_parse_expr(state, &extra_node)) {
                        return false;
                    }
                }
                if (!ast_expect_token(state, TK_RParen)) {
                    return false;
                }
            }

            u32 cast_index = (u32)array_count(state->casts);
            array_push(state->casts,
                       (AstCastInfo){
                           .type_node_index  = type_node,
                           .extra_node_index = extra_node,
                       });

            AstNode node = {
                .kind        = AK_Cast,
                .token_index = op.token_index,
                .a           = left_node,
                .b           = cast_index,
            };
            return ast_emit_node(state, node, out_node);
        }
        if (state->token.kind != TK_Symbol) {
            return error_0203_expected_token(
                state->token.source,
                ast_token_span(state, &state->token),
                TK_Symbol,
                state->token.kind);
        }

        AstNode node = {
            .kind        = AK_Field,
            .token_index = state->token.token_index,
            .a           = left_node,
            .b           = state->token.value.symbol_handle,
        };
        return ast_emit_node(state, node, out_node);
    }

    if (!ast_next_token(state)) {
        return error_0201_missing_value(state->token.source,
                                        ast_token_span(state, &state->token),
                                        state->token.kind);
    }
    if (!ast_parse_expr_bp(state, right_bp, &right_node)) {
        return false;
    }

    // Fallback is ordinary payload extraction with a lazy failure branch.
    // Keep the source spelling in the CST, but reuse on typing and lowering.
    if (op.kind == TK_Backslash) {
        char            name[64];
        InternAddResult ignored = {0};
        snprintf(name,
                 sizeof(name),
                 "$fallback_payload_%u",
                 (u32)array_count(state->nodes));
        u32 payload = lex_add_symbol(
            state->lexer, string_from((u8*)name, strlen(name)), &ignored);
        u32 success;
        if (!ast_emit_node(state,
                           (AstNode){.kind        = AK_SymbolRef,
                                     .token_index = op.token_index,
                                     .a           = payload},
                           &success)) {
            return false;
        }
        u32 first = (u32)array_count(state->on_branches);
        array_push(state->on_branches,
                   ((AstOnBranch){.token_index          = op.token_index,
                                  .expr_node_index      = success,
                                  .guard_node_index     = U32_MAX,
                                  .binder_symbol_handle = payload,
                                  .binder_token_index   = U32_MAX,
                                  .flags = AOBF_ImplicitBinder}));
        array_push(state->on_branches,
                   ((AstOnBranch){.token_index          = op.token_index,
                                  .expr_node_index      = right_node,
                                  .guard_node_index     = U32_MAX,
                                  .binder_symbol_handle = U32_MAX,
                                  .binder_token_index   = U32_MAX,
                                  .flags                = AOBF_Else}));
        u32 index = (u32)array_count(state->ons);
        array_push(state->ons,
                   ((AstOnInfo){.kind           = AOK_Extract,
                                .fallback       = true,
                                .wrapper_symbol = U32_MAX,
                                .first_branch   = first,
                                .branch_count   = 2}));
        return ast_emit_node(state,
                             (AstNode){.kind        = AK_On,
                                       .token_index = op.token_index,
                                       .a           = left_node,
                                       .b           = index},
                             out_node);
    }

    AstNode node = {
        .kind        = ast_binary_kind_from_token(op.kind),
        .token_index = op.token_index,
        .a           = left_node,
        .b           = right_node,
    };
    return ast_emit_node(state, node, out_node);
}

//------------------------------------------------------------------------------
// Delimited operands have their own else clauses, independent of an outer on.
internal bool
ast_parse_led(AstParseState* state, AstToken op, u32 left_node, u32* out_node)
{
    bool boundary     = state->stop_before_on_branch_head;
    bool for_boundary = state->stop_before_for_body;
    if (op.kind == TK_LParen || op.kind == TK_LBracket) {
        state->stop_before_on_branch_head = false;
        state->stop_before_for_body       = false;
    }
    bool parsed = ast_parse_led_impl(state, op, left_node, out_node);
    state->stop_before_on_branch_head = boundary;
    state->stop_before_for_body       = for_boundary;
    return parsed;
}

// Parse an expression starting at the current token and wrap it in
// AK_Expression.

bool ast_parse_expr(AstParseState* state, u32* out_expr_node)
{
    u32 root_node;
    if (!ast_parse_expr_bp(state, 0, &root_node)) {
        return false;
    }

    AstNode expr_node = {
        .kind        = AK_Expression,
        .token_index = state->start_token_index,
        .a           = root_node,
    };
    return ast_emit_node(state, expr_node, out_expr_node);
}

//------------------------------------------------------------------------------
// Parse an expression with the current token as the first token of the lhs.

bool ast_parse_expr_bp(AstParseState* state, u8 min_bp, u32* out_node)
{
    u32 left_node;

    bool boundary     = state->stop_before_on_branch_head;
    bool for_boundary = state->stop_before_for_body;
    if (state->token.kind == TK_LParen || state->token.kind == TK_LBracket ||
        state->token.kind == TK_LBrace || state->token.kind == TK_Dollar) {
        state->stop_before_on_branch_head = false;
        state->stop_before_for_body       = false;
    }
    bool parsed = ast_parse_nud(state, state->token, &left_node);
    state->stop_before_on_branch_head = boundary;
    state->stop_before_for_body       = for_boundary;
    if (!parsed) {
        return false;
    }

    for (;;) {
        AstToken next;
        u8       left_bp;
        u8       right_bp;

        if (!ast_peek_token(state)) {
            break;
        }
        next = state->token;

        if (state->stop_before_on_branch_head &&
            ast_next_token_starts_on_branch_head(state, next)) {
            break;
        }

        if (state->stop_before_call && next.kind == TK_LParen) {
            break;
        }

        if (state->stop_before_ffi_name && next.kind == TK_Symbol &&
            ast_peek_kind_at(state, 0) == TK_LParen) {
            break;
        }
        if (state->stop_before_ffi_name && next.kind == TK_LBrace) {
            break;
        }

        if (state->stop_before_for_body &&
            (next.kind == TK_LBrace || next.kind == TK_Dollar)) {
            break;
        }
        if (state->stop_before_block_lbrace && next.kind == TK_LBrace &&
            ast_lbrace_starts_on_value_branch_block(state)) {
            break;
        }
        bool starts_plex = false;
        if (next.kind == TK_LBrace) {
            starts_plex = (state->nodes[left_node].kind == AK_SymbolRef ||
                           state->nodes[left_node].kind == AK_Field ||
                           (state->nodes[left_node].kind == AK_Index &&
                            (state->nodes[state->nodes[left_node].a].kind ==
                                 AK_SymbolRef ||
                             state->nodes[state->nodes[left_node].a].kind ==
                                 AK_Field))) &&
                          (ast_peek_kind_at(state, 0) == TK_RBrace ||
                           ast_peek_kind_at(state, 0) == TK_Ellipsis ||
                           (ast_peek_kind_at(state, 0) == TK_Symbol &&
                            ((ast_peek_kind_at(state, 1) == TK_Colon &&
                              ast_peek_kind_at(state, 2) != TK_Equal) ||
                             ast_peek_kind_at(state, 1) == TK_Comma ||
                             ast_peek_kind_at(state, 1) == TK_RBrace ||
                             ast_peek_kind_at(state, 1) == TK_Ellipsis ||
                             ast_peek_kind_at(state, 1) == TK_Symbol)));
            if (!starts_plex) {
                break;
            }
        }
        if (state->stop_before_block_lbrace && next.kind == TK_LBrace &&
            !starts_plex) {
            break;
        }

        bool caret_is_postfix = next.kind == TK_Caret;
        bool detached_postfix =
            next.kind == TK_Bang &&
            !ast_token_is_adjacent_to_previous(state, next.token_index);
        if (!caret_is_postfix && detached_postfix) {
            if (state->allow_statement_boundary &&
                ast_token_starts_expression(next.kind)) {
                break;
            }
            return error_0202_missing_operator(
                next.source, ast_token_span(state, &next), next.kind);
        }
        if (!caret_is_postfix &&
            !ast_infix_binding_power(next.kind, &left_bp, &right_bp)) {
            if (ast_next_tokens_start_binding(state) ||
                ast_next_tokens_start_platform_block(state)) {
                break;
            }
            if (next.kind == TK_StringContinuationStart &&
                ast_node_is_stringish(state, left_node)) {
                u32 right_node = 0;
                if (!ast_next_token(state)) {
                    return error_0201_missing_value(
                        next.source, ast_token_span(state, &next), next.kind);
                }
                if (!ast_parse_interpolated_string(
                        state, state->token, &right_node)) {
                    return false;
                }

                if (state->nodes[left_node].kind == AK_InterpolatedString) {
                    if (!ast_emit_interpolated_string_continuation(
                            state, next, left_node, right_node, &left_node)) {
                        return false;
                    }
                    continue;
                }

                AstNode node = {
                    .kind        = AK_StringConcat,
                    .token_index = next.token_index,
                    .a           = left_node,
                    .b           = right_node,
                };
                if (!ast_emit_node(state, node, &left_node)) {
                    return false;
                }
                continue;
            }
            if (state->allow_statement_boundary && !starts_plex &&
                ast_token_starts_expression(next.kind)) {
                break;
            }
            if (ast_token_starts_expression(next.kind)) {
                return error_0202_missing_operator(
                    next.source, ast_token_span(state, &next), next.kind);
            }
            break;
        }

        if (caret_is_postfix) {
            left_bp  = AST_BP_POSTFIX;
            right_bp = AST_BP_POSTFIX;
        }

        if (state->allow_statement_boundary &&
            !ast_postfix_token_can_cross_statement_boundary(next.kind) &&
            left_bp >= AST_BP_POSTFIX &&
            ast_token_has_newline_before(state, next.token_index)) {
            break;
        }

        if (left_bp < min_bp) {
            break;
        }

        if (!ast_next_token(state)) {
            return error_0201_missing_value(
                state->token.source,
                ast_token_span(state, &state->token),
                state->token.kind);
        }
        if (!ast_parse_led(state, state->token, left_node, &left_node)) {
            return false;
        }
    }

    *out_node = left_node;
    return true;
}

//------------------------------------------------------------------------------
//------------------------------------------------------------------------------
