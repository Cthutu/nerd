//------------------------------------------------------------------------------
// Source formatting implementation
//
// Copyright (C)2026 Matt Davies, all rights reserved
//------------------------------------------------------------------------------

#include <compiler/cst/cst.h>
#include <compiler/error/error.h>
#include <compiler/format/format.h>
#include <compiler/internal.h>
#include <compiler/lexer/lexer.h>

#include <stdio.h>

#define FORMAT_WRAP_WIDTH 80
#define FORMAT_CONTROL_HEADER_WRAP_WIDTH 72

// Expensive parity check for trivia-table development. Keep off for normal
// debug formatting; it recomputes the old trailing-comment scan for every
// token.
#define FORMAT_VALIDATE_TRIVIA 0

typedef struct {
    Array(u16) newlines_before_token;
    Array(u32) first_comment_before_token;
    Array(u16) comment_count_before_token;
    Array(u32) trailing_comment_index_by_token;
    // Offsets where each source line starts, for line/column lookups that
    // would otherwise count from the file start on every call.
    Array(usize) line_starts;
    const u8* line_source;
    usize     line_source_count;
} FormatTrivia;

global_variable const FormatTrivia* g_format_trivia         = NULL;
global_variable      Array(bool) g_format_consumed_comments = NULL;
global_variable      Array(bool) g_format_emitted_comments  = NULL;
global_variable bool g_format_suppress_string_wrap          = false;

// Owner tables for format_node_is_owned_by_later_statement, built once per
// parsed CST. Each holds the lowest owner node index per owned node (U32_MAX
// when none); later_owner holds the lowest owner index above the owned node.
typedef struct {
    const Cst* cst;
    Array(u32) block_owner;
    Array(u32) for_item_owner;
    Array(u32) bind_owner;
    Array(u32) later_owner;
    // CK_Block indices whose statement range holds each node:
    // enclosing[enclosing_start[n] .. enclosing_start[n + 1]], ascending.
    Array(u32) enclosing_start;
    Array(u32) enclosing;
} FormatOwners;

global_variable const FormatOwners* g_format_owners = NULL;

internal void  format_emit_for_header_items(StringBuilder* sb,
                                            const Cst*     cst,
                                            const Lexer*   lexer,
                                            u32            first_item,
                                            u32            item_count);
internal void  format_emit_c_style_for_header(StringBuilder*    sb,
                                              const Cst*        cst,
                                              const Lexer*      lexer,
                                              const CstForInfo* for_info,
                                              u32               for_token_index,
                                              u32               indent_level);
internal void  format_emit_for_condition_header(StringBuilder* sb,
                                                const Cst*     cst,
                                                const Lexer*   lexer,
                                                u32 condition_node_index,
                                                u32 for_token_index,
                                                u32 body_token_index,
                                                u32 indent_level);
internal void  format_emit_spaces(StringBuilder* sb, usize count);
internal void  format_emit_indent(StringBuilder* sb, u32 indent_level);
internal usize format_sb_current_column(const StringBuilder* sb);
internal void  format_emit_top_on(StringBuilder* sb,
                                  const Cst*     cst,
                                  const Lexer*   lexer,
                                  u32            top_on_index,
                                  u32            indent_level);
internal void  format_emit_pragma(StringBuilder* sb,
                                  const Cst*     cst,
                                  const Lexer*   lexer,
                                  u32            pragma_index);
internal void  format_emit_impl(StringBuilder* sb,
                                const Cst*     cst,
                                const Lexer*   lexer,
                                u32            impl_index,
                                u32            indent_level);
internal void  format_emit_test(StringBuilder* sb,
                                const Cst*     cst,
                                const Lexer*   lexer,
                                u32            node_index,
                                u32            indent_level);
internal bool  format_node_is_block_form_on(const Cst* cst, u32 node_index);
internal bool  format_block_single_return_expr(const Cst*   cst,
                                               const Lexer* lexer,
                                               u32          block_node_index,
                                               u32*         out_expr_node_index);
internal u32   format_collapsible_expr_block_index(const Cst*   cst,
                                                   const Lexer* lexer,
                                                   u32          expr_node_index);
internal bool  format_fn_block_shorthand_expr(const Cst*   cst,
                                              const Lexer* lexer,
                                              u32          fn_node_index,
                                              u32*         out_expr_node_index);
internal bool  format_collect_guard_return(const Cst*   cst,
                                           const Lexer* lexer,
                                           Arena*       arena,
                                           u32          statement_node_index,
                                           string*      out_condition,
                                           string*      out_return_expr);
internal bool  format_node_renders_multiline_on_expr(const Cst* cst,
                                                     u32        node_index);
internal bool  format_plex_field_is_shorthand(const Cst*                 cst,
                                              const CstPlexLiteralField* field);
internal void  format_emit_on_block_multiline(StringBuilder* sb,
                                              const Cst*     cst,
                                              const Lexer*   lexer,
                                              u32            node_index,
                                              u32            indent_level);
internal bool  format_emit_bool_on_multiline_if_long(StringBuilder* sb,
                                                     const Cst*     cst,
                                                     const Lexer*   lexer,
                                                     u32            node_index,
                                                     u32 indent_level);
internal bool
format_emit_bool_on_multiline_if_long_with_prefix(StringBuilder* sb,
                                                  const Cst*     cst,
                                                  const Lexer*   lexer,
                                                  u32            node_index,
                                                  usize          prefix_width,
                                                  u32            indent_level);
internal usize  format_sb_current_column(const StringBuilder* sb);
internal void   format_emit_call_multiline_aligned(StringBuilder* sb,
                                                   const Cst*     cst,
                                                   const Lexer*   lexer,
                                                   u32            node_index,
                                                   usize call_start_column);
internal bool   format_emit_wrapped_method_chain_if_long(StringBuilder* sb,
                                                         string         single,
                                                         usize prefix_width);
internal bool   format_emit_wrapped_call_expr_if_long(StringBuilder* sb,
                                                      const Cst*     cst,
                                                      const Lexer*   lexer,
                                                      u32            node_index,
                                                      usize          prefix_width,
                                                      u32 indent_level);
internal usize  format_rendered_expr_width(const Cst*   cst,
                                           const Lexer* lexer,
                                           u32          node_index,
                                           u32          indent_level);
internal void   format_advance_delimiter_depth(const Lexer* lexer,
                                               u32*         io_token_index,
                                               usize        end_offset,
                                               i32*         io_depth);
internal bool   format_emit_block_comments_before_offset(StringBuilder* sb,
                                                         const Lexer*   lexer,
                                                         u32*   io_comment_index,
                                                         usize  end_offset,
                                                         u32    indent_level,
                                                         usize* out_last_end);
internal bool   format_emit_block_comments_before_token(StringBuilder* sb,
                                                        const Lexer*   lexer,
                                                        u32*   io_comment_index,
                                                        u32    token_index,
                                                        u32    indent_level,
                                                        usize* out_last_end);
internal bool   format_string_has_newline(string text);
internal bool   format_node_kind_is_type_syntax(CstKind kind);
internal string format_render_expr_to_string(Arena*       arena,
                                             const Cst*   cst,
                                             const Lexer* lexer,
                                             u32          node_index);
internal void
format_plan_trailing_comment_columns(const Lexer* lexer,
                                     u32          item_count,
                                     Array(usize) item_start_offsets,
                                     Array(usize) item_end_offsets,
                                     Array(usize) item_code_widths,
                                     Array(bool) item_has_comments,
                                     Array(u32) item_comment_indices,
                                     Array(usize) item_comment_columns);
internal void format_skip_block_comments_before_offset(const Lexer* lexer,
                                                       u32*  io_comment_index,
                                                       usize end_offset);
internal bool format_comment_index_is_consumed(u32 comment_index);
internal void format_mark_comment_index_emitted(u32 comment_index);
internal void format_mark_comment_range_emitted(u32 first_comment_index,
                                                u32 end_comment_index);
internal void format_mark_comment_index_consumed(u32 comment_index);
internal void format_mark_comment_range_consumed(u32 first_comment_index,
                                                 u32 end_comment_index);
internal bool format_comment_is_trailing_after_offset(NerdSource   source,
                                                      usize        end_offset,
                                                      LexerComment comment);
internal bool format_comments_have_blank_line_between(NerdSource   source,
                                                      LexerComment previous,
                                                      LexerComment current);
internal bool format_node_has_trailing_comment(const Cst*   cst,
                                               const Lexer* lexer,
                                               u32          node_index);
internal bool format_emit_trailing_comment_after_offset(StringBuilder* sb,
                                                        const Lexer*   lexer,
                                                        u32*  io_comment_index,
                                                        usize end_offset);
internal bool format_emit_trailing_comment_after_token(StringBuilder* sb,
                                                       const Lexer*   lexer,
                                                       u32* io_comment_index,
                                                       u32  token_index);
internal bool format_emit_trailing_comment_by_index(StringBuilder* sb,
                                                    const Lexer*   lexer,
                                                    u32* io_comment_index,
                                                    u32  comment_index);
internal bool
format_find_trailing_comment_index_after_offset(NerdSource   source,
                                                const Lexer* lexer,
                                                usize        end_offset,
                                                u32*         out_comment_index);
internal bool
format_find_trailing_comment_index_after_offset_scan(NerdSource   source,
                                                     const Lexer* lexer,
                                                     usize        end_offset,
                                                     u32* out_comment_index);
internal bool
format_find_attached_next_line_comment_after_offset(NerdSource   source,
                                                    const Lexer* lexer,
                                                    usize        end_offset,
                                                    usize        min_column,
                                                    u32* out_comment_index);
internal void format_emit_trailing_comment_text_aligned(StringBuilder* sb,
                                                        string comment_text,
                                                        usize  comment_column,
                                                        usize  current_column);
internal string
format_merged_trailing_comment_text(const Lexer* lexer,
                                    u32          first_comment_index,
                                    usize        comment_column,
                                    usize        before_offset,
                                    u32*         out_next_comment_index);
internal usize format_trailing_comment_group_end_offset(const Lexer* lexer,
                                                        u32 first_comment_index,
                                                        usize before_offset);
internal bool  format_emit_trailing_comment_for_node(StringBuilder* sb,
                                                     const Cst*     cst,
                                                     const Lexer*   lexer,
                                                     u32            node_index,
                                                     u32* io_comment_index);

//------------------------------------------------------------------------------
// Count newlines in a source range, saturating to the storage size used by
// formatter trivia.

internal u16 format_count_newlines_between(string source,
                                           usize  start,
                                           usize  end)
{
    if (end > source.count) {
        end = source.count;
    }
    if (start > end) {
        start = end;
    }

    u32 count = 0;
    for (usize i = start; i < end; ++i) {
        if (source.data[i] == '\n') {
            count++;
            if (count == U16_MAX) {
                break;
            }
        }
    }
    return (u16)count;
}

//------------------------------------------------------------------------------
// Build token-indexed trivia tables for a future token-stream formatter. The
// final slot is an EOF slot used for trivia after the last real token.

internal void format_trivia_build(const Lexer* lexer, FormatTrivia* out_trivia)
{
    *out_trivia     = (FormatTrivia){0};

    u32 token_count = (u32)array_count(lexer->tokens);
    u32 slot_count  = token_count + 1;
    array_requires_size(out_trivia->newlines_before_token, slot_count);
    array_requires_size(out_trivia->first_comment_before_token, slot_count);
    array_requires_size(out_trivia->comment_count_before_token, slot_count);
    array_requires_size(out_trivia->trailing_comment_index_by_token,
                        slot_count);

    for (u32 i = 0; i < slot_count; ++i) {
        out_trivia->newlines_before_token[i]           = 0;
        out_trivia->first_comment_before_token[i]      = U32_MAX;
        out_trivia->comment_count_before_token[i]      = 0;
        out_trivia->trailing_comment_index_by_token[i] = U32_MAX;
    }

    string source                 = lexer->source.source;
    out_trivia->line_source       = (const u8*)source.data;
    out_trivia->line_source_count = source.count;
    array_push(out_trivia->line_starts, 0);
    for (usize i = 0; i < source.count; ++i) {
        if (source.data[i] == '\n') {
            array_push(out_trivia->line_starts, i + 1);
        }
    }

    for (u32 i = 0; i < token_count; ++i) {
        usize previous_end =
            i == 0 ? 0 : lex_token_end_offset(lexer, &lexer->tokens[i - 1]);
        usize current_start = lexer->tokens[i].offset;
        out_trivia->newlines_before_token[i] =
            format_count_newlines_between(source, previous_end, current_start);
    }

    usize final_start =
        token_count == 0
            ? 0
            : lex_token_end_offset(lexer, &lexer->tokens[token_count - 1]);
    out_trivia->newlines_before_token[token_count] =
        format_count_newlines_between(source, final_start, source.count);

    for (u32 i = 0; i < array_count(lexer->comments); ++i) {
        const LexerComment* comment = &lexer->comments[i];
        u32                 slot    = comment->token_index;
        if (slot > token_count) {
            slot = token_count;
        }

        if (slot > 0) {
            usize previous_end =
                lex_token_end_offset(lexer, &lexer->tokens[slot - 1]);
            if (format_comment_is_trailing_after_offset(
                    lexer->source, previous_end, *comment)) {
                out_trivia->trailing_comment_index_by_token[slot - 1] = i;
                continue;
            }
        }

        if (out_trivia->first_comment_before_token[slot] == U32_MAX) {
            out_trivia->first_comment_before_token[slot] = i;
        }
        if (out_trivia->comment_count_before_token[slot] < U16_MAX) {
            out_trivia->comment_count_before_token[slot]++;
        }
    }
}

internal void format_trivia_done(FormatTrivia* trivia)
{
    array_free(trivia->newlines_before_token);
    array_free(trivia->first_comment_before_token);
    array_free(trivia->comment_count_before_token);
    array_free(trivia->trailing_comment_index_by_token);
    array_free(trivia->line_starts);
    *trivia = (FormatTrivia){0};
}

//------------------------------------------------------------------------------
// lex_offset_to_line_col using the active trivia's line table when it covers
// this source, so lookups cost a binary search rather than a file scan.

internal bool format_offset_to_line_col(NerdSource source,
                                        usize      offset,
                                        u32*       out_line,
                                        u32*       out_col)
{
    const FormatTrivia* trivia = g_format_trivia;
    if (trivia == NULL || array_count(trivia->line_starts) == 0 ||
        trivia->line_source != (const u8*)source.source.data ||
        trivia->line_source_count != source.source.count) {
        return lex_offset_to_line_col(source, offset, out_line, out_col);
    }
    if (offset > source.source.count) {
        return false;
    }

    // The last line starting at or before offset. A line starts after its
    // newline, so the newline byte itself still belongs to the earlier line.
    u32 low  = 0;
    u32 high = (u32)array_count(trivia->line_starts);
    while (high - low > 1) {
        u32 middle = low + (high - low) / 2;
        if (trivia->line_starts[middle] <= offset) {
            low = middle;
        } else {
            high = middle;
        }
    }
    *out_line = low;
    *out_col  = (u32)(offset - trivia->line_starts[low]);
    return true;
}

internal bool format_trivia_trailing_comment_after_token(
    const FormatTrivia* trivia, u32 token_index, u32* out_comment_index)
{
    if (trivia == NULL ||
        token_index >= array_count(trivia->trailing_comment_index_by_token)) {
        return false;
    }

    u32 comment_index = trivia->trailing_comment_index_by_token[token_index];
    if (comment_index == U32_MAX) {
        return false;
    }

    if (out_comment_index != NULL) {
        *out_comment_index = comment_index;
    }
    return true;
}

internal bool format_trivia_comments_before_token(const FormatTrivia* trivia,
                                                  u32  token_index,
                                                  u32* out_first_comment_index,
                                                  u32* out_comment_count)
{
    if (trivia == NULL ||
        token_index >= array_count(trivia->first_comment_before_token) ||
        token_index >= array_count(trivia->comment_count_before_token)) {
        return false;
    }

    u32 first_comment_index = trivia->first_comment_before_token[token_index];
    u32 comment_count       = trivia->comment_count_before_token[token_index];
    if (first_comment_index == U32_MAX || comment_count == 0) {
        return false;
    }

    if (out_first_comment_index != NULL) {
        *out_first_comment_index = first_comment_index;
    }
    if (out_comment_count != NULL) {
        *out_comment_count = comment_count;
    }
    return true;
}

internal bool
format_trivia_has_blank_line_between_tokens(const FormatTrivia* trivia,
                                            u32 previous_token_index,
                                            u32 current_token_index)
{
    if (trivia == NULL ||
        current_token_index >= array_count(trivia->newlines_before_token) ||
        previous_token_index >= current_token_index) {
        return false;
    }

    u32 newline_count = 0;
    for (u32 i = previous_token_index + 1; i <= current_token_index; ++i) {
        newline_count += trivia->newlines_before_token[i];
        if (newline_count > 1) {
            return true;
        }
    }
    return false;
}

internal void format_trivia_validate(const Lexer*        lexer,
                                     const FormatTrivia* trivia)
{
#if CONFIG_DEBUG && FORMAT_VALIDATE_TRIVIA
    for (u32 token_index = 0; token_index < array_count(lexer->tokens);
         ++token_index) {
        usize end_offset =
            lex_token_end_offset(lexer, &lexer->tokens[token_index]);
        u32  old_comment_index = U32_MAX;
        bool old_has_comment =
            format_find_trailing_comment_index_after_offset_scan(
                lexer->source, lexer, end_offset, &old_comment_index);

        u32  new_comment_index = U32_MAX;
        bool new_has_comment   = format_trivia_trailing_comment_after_token(
            trivia, token_index, &new_comment_index);

        ASSERT(old_has_comment == new_has_comment,
               "Format trivia trailing-comment classification mismatch");
        if (old_has_comment && new_has_comment) {
            ASSERT(old_comment_index == new_comment_index,
                   "Format trivia trailing-comment index mismatch");
        }
    }
#else
    UNUSED(lexer);
    UNUSED(trivia);
#endif
}

//------------------------------------------------------------------------------
// Trim leading and trailing ASCII whitespace from a string.

internal string format_trim_ascii(string text)
{
    usize start = 0;
    usize end   = text.count;

    while (start < end &&
           (text.data[start] == ' ' || text.data[start] == '\t' ||
            text.data[start] == '\r' || text.data[start] == '\n')) {
        start++;
    }

    while (end > start &&
           (text.data[end - 1] == ' ' || text.data[end - 1] == '\t' ||
            text.data[end - 1] == '\r' || text.data[end - 1] == '\n')) {
        end--;
    }

    return string_from(text.data + start, end - start);
}

//------------------------------------------------------------------------------
// Return whether a line is comment-only and expose its indent and body.

internal bool format_parse_comment_line(string  line,
                                        string* out_indent,
                                        string* out_comment_body)
{
    usize indent_end = 0;
    while (indent_end < line.count &&
           (line.data[indent_end] == ' ' || line.data[indent_end] == '\t')) {
        indent_end++;
    }

    if (indent_end + 1 >= line.count || line.data[indent_end] != '-' ||
        line.data[indent_end + 1] != '-') {
        return false;
    }

    *out_indent      = string_from(line.data, indent_end);

    usize body_start = indent_end + 2;
    if (body_start < line.count && line.data[body_start] == ' ') {
        body_start++;
    }
    *out_comment_body =
        string_from(line.data + body_start, line.count - body_start);
    return true;
}

internal bool format_comment_body_is_protected(string comment_body)
{
    return comment_body.count > 0 && comment_body.data[0] == '|';
}

internal bool format_comment_body_is_region_start(string comment_body)
{
    string body = format_trim_ascii(comment_body);
    return body.count == 1 && body.data[0] == '[';
}

internal bool format_comment_body_is_region_end(string comment_body)
{
    string body = format_trim_ascii(comment_body);
    return body.count == 1 && body.data[0] == ']';
}

//------------------------------------------------------------------------------
// Append one wrapped comment paragraph.

internal void format_emit_comment_paragraph(StringBuilder* sb,
                                            string         indent,
                                            string         paragraph,
                                            usize          wrap_width)
{
    string trimmed = format_trim_ascii(paragraph);
    if (trimmed.count == 0) {
        sb_append_string(sb, indent);
        sb_append_cstr(sb, "--");
        sb_append_char(sb, '\n');
        return;
    }

    usize prefix_width = indent.count + 3;
    usize line_width =
        wrap_width > prefix_width ? wrap_width - prefix_width : 1;
    usize cursor = 0;

    while (cursor < trimmed.count) {
        while (cursor < trimmed.count && trimmed.data[cursor] == ' ') {
            cursor++;
        }
        if (cursor >= trimmed.count) {
            break;
        }

        usize probe         = cursor;
        usize line_len      = 0;
        usize last_word_end = cursor;

        while (probe < trimmed.count) {
            while (probe < trimmed.count && trimmed.data[probe] == ' ') {
                probe++;
            }
            if (probe >= trimmed.count) {
                break;
            }

            usize word_end = probe;
            while (word_end < trimmed.count && trimmed.data[word_end] != ' ') {
                word_end++;
            }

            usize word_len = word_end - probe;
            usize needed   = line_len == 0 ? word_len : line_len + 1 + word_len;
            if (line_len != 0 && needed > line_width) {
                break;
            }

            line_len      = needed;
            last_word_end = word_end;
            probe         = word_end;
        }

        if (last_word_end == cursor) {
            while (last_word_end < trimmed.count &&
                   trimmed.data[last_word_end] != ' ') {
                last_word_end++;
            }
        }

        sb_append_string(sb, indent);
        sb_append_cstr(sb, "-- ");
        sb_append_string(
            sb, string_from(trimmed.data + cursor, last_word_end - cursor));
        sb_append_char(sb, '\n');
        cursor = last_word_end;
    }
}

// Return the precedence of an expression node for parenthesised formatting.

internal int format_expr_precedence(const CstNode* node)
{
    switch (node->kind) {
    case CK_Assign:
        return 1;
    case CK_On:
        return 5;
    case CK_LogicalOr:
        return 10;
    case CK_LogicalAnd:
        return 15;
    case CK_BitwiseOr:
        return 20;
    case CK_BitwiseXor:
        return 25;
    case CK_BitwiseAnd:
        return 30;
    case CK_Equal:
    case CK_NotEqual:
        return 35;
    case CK_Less:
    case CK_LessEqual:
    case CK_Greater:
    case CK_GreaterEqual:
    case CK_InRange:
        return 40;
    case CK_ShiftLeft:
    case CK_ShiftRight:
        return 45;
    case CK_IntegerPlus:
    case CK_IntegerMinus:
        return 50;
    case CK_IntegerMultiply:
    case CK_IntegerDivide:
    case CK_IntegerModulo:
        return 60;
    case CK_Fallback:
        return 65;
    case CK_LogicalNot:
    case CK_IntegerNegate:
    case CK_BitwiseNot:
    case CK_AddressOf:
        return 70;
    case CK_Call:
    case CK_Cast:
    case CK_Deref:
    case CK_ErrorInject:
    case CK_Propagate:
    case CK_TupleField:
    case CK_Index:
    case CK_Slice:
    case CK_Field:
    case CK_Plex:
    case CK_PlexUpdate:
        return 80;
    case CK_StringConcat:
        return 85;
    case CK_InterpolatedString:
        return 85;
    default:
        return 100;
    }
}

//------------------------------------------------------------------------------
// Format one expression node with the minimal required parentheses.

internal u32 g_format_expr_indent_level = 0;

// Keep source UTF-8 without changing the bytes represented by a literal.
// Consume complete valid scalars together; isolated bytes retain hex escapes.
internal bool
format_emit_string_utf8(StringBuilder* sb, string text, usize* index)
{
    usize i     = *index;
    u8    first = text.data[i];
    if (first < 0x80) {
        return false;
    }
    usize width = first >= 0xc2 && first <= 0xdf   ? 2
                  : first >= 0xe0 && first <= 0xef ? 3
                  : first >= 0xf0 && first <= 0xf4 ? 4
                                                   : 0;
    bool  valid = width != 0 && width <= text.count - i;
    for (usize j = 1; valid && j < width; ++j) {
        valid = (text.data[i + j] & 0xc0) == 0x80;
    }
    if (valid && width >= 3) {
        u8 second = text.data[i + 1];
        valid     = !(first == 0xe0 && second < 0xa0) &&
                    !(first == 0xed && second >= 0xa0) &&
                    !(first == 0xf0 && second < 0x90) &&
                    !(first == 0xf4 && second >= 0x90);
    }
    if (valid) {
        sb_append_string(sb, string_from(text.data + i, width));
        *index += width - 1;
    } else {
        sb_format(sb, "\\x%02x", (u32)first);
    }
    return true;
}

internal void format_emit_string_text(StringBuilder* sb, string text)
{
    for (usize i = 0; i < text.count; ++i) {
        if (format_emit_string_utf8(sb, text, &i)) {
            continue;
        }

        switch (text.data[i]) {
        case '\n':
            sb_append_cstr(sb, "\\n");
            break;
        case '\r':
            sb_append_cstr(sb, "\\r");
            break;
        case '\t':
            sb_append_cstr(sb, "\\t");
            break;
        case '\0':
            sb_append_cstr(sb, "\\0");
            break;
        case '\a':
            sb_append_cstr(sb, "\\a");
            break;
        case '\b':
            sb_append_cstr(sb, "\\b");
            break;
        case '\f':
            sb_append_cstr(sb, "\\f");
            break;
        case '\v':
            sb_append_cstr(sb, "\\v");
            break;
        case '\\':
            sb_append_cstr(sb, "\\\\");
            break;
        case '"':
            sb_append_cstr(sb, "\\\"");
            break;
        default:
            if (text.data[i] < 0x20 || text.data[i] == 0x7f) {
                sb_format(sb, "\\x%02x", text.data[i]);
            } else {
                sb_append_char(sb, (char)text.data[i]);
            }
            break;
        }
    }
}

internal void format_emit_interpolated_string_text(StringBuilder* sb,
                                                   string         text)
{
    for (usize i = 0; i < text.count; ++i) {
        if (format_emit_string_utf8(sb, text, &i)) {
            continue;
        }

        switch (text.data[i]) {
        case '{':
            sb_append_cstr(sb, "\\{");
            break;
        case '}':
            sb_append_cstr(sb, "\\}");
            break;
        default:
            format_emit_string_text(sb, string_from(text.data + i, 1));
            break;
        }
    }
}

internal void format_emit_triple_string_text(StringBuilder* sb, string text)
{
    for (usize i = 0; i < text.count; ++i) {
        if (format_emit_string_utf8(sb, text, &i)) {
            continue;
        }

        if (i + 2 < text.count && text.data[i] == '"' &&
            text.data[i + 1] == '"' && text.data[i + 2] == '"') {
            sb_append_cstr(sb, "\\\"");
            continue;
        }

        switch (text.data[i]) {
        case '\t':
            sb_append_cstr(sb, "\\t");
            break;
        case '\0':
            sb_append_cstr(sb, "\\0");
            break;
        case '\a':
            sb_append_cstr(sb, "\\a");
            break;
        case '\b':
            sb_append_cstr(sb, "\\b");
            break;
        case '\f':
            sb_append_cstr(sb, "\\f");
            break;
        case '\v':
            sb_append_cstr(sb, "\\v");
            break;
        case '\\':
            sb_append_cstr(sb, "\\\\");
            break;
        case '\r':
            sb_append_cstr(sb, "\\r");
            break;
        default:
            if (text.data[i] < 0x20 || text.data[i] == 0x7f) {
                sb_format(sb, "\\x%02x", text.data[i]);
            } else {
                sb_append_char(sb, (char)text.data[i]);
            }
            break;
        }
    }
}

internal void format_emit_triple_string_literal(StringBuilder* sb, string text)
{
    sb_append_cstr(sb, "\"\"\"\n");
    usize line_start = 0;
    while (line_start < text.count) {
        format_emit_indent(sb, g_format_expr_indent_level + 1);
        usize line_end = line_start;
        while (line_end < text.count && text.data[line_end] != '\n') {
            line_end++;
        }
        format_emit_triple_string_text(
            sb, string_from(text.data + line_start, line_end - line_start));
        sb_append_char(sb, '\n');
        line_start = line_end < text.count ? line_end + 1 : line_end;
    }
    format_emit_indent(sb, g_format_expr_indent_level + 1);
    sb_append_cstr(sb, "\"\"\"");
}

internal void format_emit_float_literal(StringBuilder* sb,
                                        const Lexer*   lexer,
                                        u32            token_index)
{
    ASSERT(token_index < array_count(lexer->tokens),
           "Float literal token index out of bounds");
    const Token* token = &lexer->tokens[token_index];
    ASSERT(token->kind == TK_Float, "Expected float token");

    usize start = token->offset;
    usize end   = lex_token_end_offset(lexer, token);
    if (end > lexer->source.source.count) {
        end = lexer->source.source.count;
    }

    sb_append_string(
        sb, string_from(lexer->source.source.data + start, end - start));
}

internal void format_emit_integer_literal(StringBuilder* sb,
                                          const Lexer*   lexer,
                                          u32            token_index)
{
    ASSERT(token_index < array_count(lexer->tokens),
           "Integer literal token index out of bounds");
    const Token* token = &lexer->tokens[token_index];
    ASSERT(token->kind == TK_Integer, "Expected integer token");

    usize start = token->offset;
    usize end   = lex_token_end_offset(lexer, token);
    if (end > lexer->source.source.count) {
        end = lexer->source.source.count;
    }

    sb_append_string(
        sb, string_from(lexer->source.source.data + start, end - start));
}

internal void format_emit_fn_signature(StringBuilder* sb,
                                       const Cst*     cst,
                                       const Lexer*   lexer,
                                       u32            signature_index,
                                       bool           include_return_type);
internal void format_emit_fn_signature_multiline(StringBuilder* sb,
                                                 const Cst*     cst,
                                                 const Lexer*   lexer,
                                                 u32            signature_index,
                                                 bool include_return_type);
internal void format_emit_ffi_def(StringBuilder* sb,
                                  const Cst*     cst,
                                  const Lexer*   lexer,
                                  u32            ffi_info_index,
                                  u32            flags);
internal void format_emit_ffi_block(StringBuilder* sb,
                                    const Cst*     cst,
                                    const Lexer*   lexer,
                                    u32            ffi_block_info_index,
                                    u32            indent_level);
internal void format_emit_pragma(StringBuilder* sb,
                                 const Cst*     cst,
                                 const Lexer*   lexer,
                                 u32            pragma_index);
internal void format_emit_mod_ref(StringBuilder* sb,
                                  const Cst*     cst,
                                  const Lexer*   lexer,
                                  u32            module_path_index);
internal void format_emit_module_path(StringBuilder* sb,
                                      const Cst*     cst,
                                      const Lexer*   lexer,
                                      u32            module_path_index);
internal void format_emit_value(StringBuilder* sb,
                                const Cst*     cst,
                                const Lexer*   lexer,
                                u32            node_index);
internal void format_emit_block_contents(StringBuilder* sb,
                                         const Cst*     cst,
                                         const Lexer*   lexer,
                                         u32            block_node_index,
                                         u32            indent_level);
internal void format_emit_indent(StringBuilder* sb, u32 indent_level);
internal void
format_trim_trailing_space_after_multiline_close(StringBuilder* sb, char close);
internal void   format_emit_type_plex_multiline(StringBuilder* sb,
                                                const Cst*     cst,
                                                const Lexer*   lexer,
                                                u32            node_index,
                                                u32            indent_level);
internal void   format_emit_type_enum_multiline(StringBuilder* sb,
                                                const Cst*     cst,
                                                const Lexer*   lexer,
                                                u32            node_index,
                                                u32            indent_level);
internal void   format_emit_trait_multiline(StringBuilder* sb,
                                            const Cst*     cst,
                                            const Lexer*   lexer,
                                            u32            node_index,
                                            u32            indent_level);
internal void   format_emit_expr(StringBuilder* sb,
                                 const Cst*     cst,
                                 const Lexer*   lexer,
                                 u32            node_index,
                                 int            parent_precedence);
internal string format_assignment_operator(const Lexer*   lexer,
                                           const CstNode* stmt);
internal bool   format_use_sort_key(StringBuilder* sb,
                                    const Cst*     cst,
                                    const Lexer*   lexer,
                                    u32            node_index);
internal bool   format_emit_sorted_use_run(StringBuilder* sb,
                                           const Cst*     cst,
                                           const Lexer*   lexer,
                                           Array(u32) use_nodes,
                                           u32 indent_level);
internal bool
format_node_is_single_line(const Cst* cst, const Lexer* lexer, u32 node_index);
internal u32  format_node_end_token_index(const Cst*   cst,
                                          const Lexer* lexer,
                                          u32          node_index);
internal bool format_has_blank_line_between_offsets(NerdSource source,
                                                    usize      previous_end,
                                                    usize      current_start);
internal bool format_node_has_inner_comment(const Cst*   cst,
                                            const Lexer* lexer,
                                            u32          node_index);
internal bool format_plex_literal_fits_single_line(const Cst*   cst,
                                                   const Lexer* lexer,
                                                   u32          node_index,
                                                   usize        start_column);
internal void format_emit_plex_literal_single_line(StringBuilder* sb,
                                                   const Cst*     cst,
                                                   const Lexer*   lexer,
                                                   u32            node_index);
internal void
format_emit_string_literal(StringBuilder* sb, string text, bool is_c_string);
internal bool format_collect_plain_string_concat(StringBuilder* sb,
                                                 const Cst*     cst,
                                                 const Lexer*   lexer,
                                                 u32            node_index);
internal bool format_string_concat_has_source_line_break(const Cst*   cst,
                                                         const Lexer* lexer,
                                                         u32 node_index);
internal void format_emit_source_multiline_string_concat(StringBuilder* sb,
                                                         const Cst*     cst,
                                                         const Lexer*   lexer,
                                                         u32 node_index);
internal bool format_node_is_string_continuation_operand(const Cst*   cst,
                                                         const Lexer* lexer,
                                                         u32 node_index);
internal bool format_node_is_plain_string_continuation_rhs(const Cst*   cst,
                                                           const Lexer* lexer,
                                                           u32 node_index);
internal void format_emit_plex_literal_multiline(StringBuilder* sb,
                                                 const Cst*     cst,
                                                 const Lexer*   lexer,
                                                 u32            node_index,
                                                 u32            indent_level);
internal void format_emit_array_multiline(StringBuilder* sb,
                                          const Cst*     cst,
                                          const Lexer*   lexer,
                                          const CstNode* node,
                                          u32            indent_level);
internal bool format_array_literal_has_protected_region(const Lexer*   lexer,
                                                        const CstNode* node);
internal bool format_emit_original_node_source(StringBuilder* sb,
                                               const Cst*     cst,
                                               const Lexer*   lexer,
                                               const CstNode* node);
internal void format_emit_value_with_indent(StringBuilder* sb,
                                            const Cst*     cst,
                                            const Lexer*   lexer,
                                            u32            node_index,
                                            u32            indent_level);
internal void format_emit_fn_expr_body(StringBuilder* sb,
                                       const Cst*     cst,
                                       const Lexer*   lexer,
                                       u32            node_index,
                                       u32            indent_level);
internal void format_emit_expr_with_indent(StringBuilder* sb,
                                           const Cst*     cst,
                                           const Lexer*   lexer,
                                           u32            node_index,
                                           int            parent_precedence,
                                           u32            indent_level);
internal bool
format_emit_block_form_on_single_line_if_fits(StringBuilder* sb,
                                              const Cst*     cst,
                                              const Lexer*   lexer,
                                              u32            node_index,
                                              int            parent_precedence,
                                              usize          prefix_width,
                                              u32            indent_level);

typedef struct {
    u32    node_index;
    string key;
    bool   is_public;
} FormatUseItem;

internal void format_emit_pattern(StringBuilder* sb,
                                  const Cst*     cst,
                                  const Lexer*   lexer,
                                  u32            pattern_index,
                                  bool           explicit_binds)
{
    const CstPattern* pattern = &cst->patterns[pattern_index];
    switch (pattern->kind) {
    case CPK_Value:
        format_emit_expr(sb, cst, lexer, pattern->a, 0);
        break;
    case CPK_ForValue:
        sb_append_cstr(sb, "for ");
        format_emit_expr(sb, cst, lexer, pattern->a, 0);
        break;
    case CPK_Equal:
    case CPK_NotEqual:
    case CPK_Less:
    case CPK_LessEqual:
    case CPK_Greater:
    case CPK_GreaterEqual:
        sb_append_cstr(sb,
                       pattern->kind == CPK_Equal       ? "== "
                       : pattern->kind == CPK_NotEqual  ? "!= "
                       : pattern->kind == CPK_Less      ? "< "
                       : pattern->kind == CPK_LessEqual ? "<= "
                       : pattern->kind == CPK_Greater   ? "> "
                                                        : ">= ");
        format_emit_expr(sb, cst, lexer, pattern->a, 0);
        break;
    case CPK_Ignore:
        sb_append_char(sb, '_');
        break;
    case CPK_Bind:
        if (pattern->b != U32_MAX) {
            format_emit_pattern(sb, cst, lexer, pattern->b, explicit_binds);
            sb_append_cstr(sb, " as ");
        }
        sb_append_string(sb, lex_symbol(lexer, pattern->a));
        break;
    case CPK_RangeExclusive:
    case CPK_RangeInclusive:
        format_emit_expr(sb, cst, lexer, pattern->a, 0);
        sb_append_cstr(sb, pattern->kind == CPK_RangeInclusive ? "..=" : "..");
        format_emit_expr(sb, cst, lexer, pattern->b, 0);
        break;
    case CPK_InRangeExclusive:
    case CPK_InRangeInclusive:
        sb_append_cstr(sb, "in [");
        format_emit_expr(sb, cst, lexer, pattern->a, 0);
        sb_append_cstr(
            sb, pattern->kind == CPK_InRangeInclusive ? " ..= " : " .. ");
        format_emit_expr(sb, cst, lexer, pattern->b, 0);
        sb_append_char(sb, ']');
        break;
    case CPK_Tuple:
        sb_append_char(sb, '(');
        for (u32 i = 0; i < pattern->b; ++i) {
            if (i > 0) {
                sb_append_cstr(sb, ", ");
            }
            format_emit_pattern(sb,
                                cst,
                                lexer,
                                cst->pattern_items[pattern->a + i],
                                explicit_binds);
        }
        if (pattern->b == 1) {
            sb_append_char(sb, ',');
        }
        sb_append_char(sb, ')');
        break;
    case CPK_Plex:
        if (pattern->c != 0) {
            format_emit_expr(sb, cst, lexer, pattern->c - 1, 0);
            sb_append_char(sb, ' ');
        }
        sb_append_cstr(sb, "{ ");
        for (u32 i = 0; i < pattern->b; ++i) {
            if (i > 0) {
                sb_append_cstr(sb, ", ");
            }
            const CstPlexPatternField* field =
                &cst->pattern_fields[pattern->a + i];
            sb_append_string(sb, lex_symbol(lexer, field->symbol_handle));
            const CstPattern* field_pattern =
                &cst->patterns[field->pattern_index];
            if (!(!explicit_binds && field_pattern->kind == CPK_Bind &&
                  field_pattern->b == U32_MAX &&
                  field_pattern->a == field->symbol_handle)) {
                sb_append_cstr(sb, ": ");
                format_emit_pattern(
                    sb, cst, lexer, field->pattern_index, explicit_binds);
            }
        }
        if (pattern->has_rest) {
            if (pattern->b > 0) {
                sb_append_cstr(sb, ", ");
            }
            sb_append_cstr(sb, "...");
        }
        sb_append_cstr(sb, " }");
        break;
    case CPK_EnumVariant:
        {
            const CstEnumPattern* enum_pattern =
                &cst->enum_patterns[pattern->a];
            if (enum_pattern->qualifier_node_index != U32_MAX) {
                format_emit_expr(
                    sb, cst, lexer, enum_pattern->qualifier_node_index, 0);
                sb_append_char(sb, '.');
            }
            sb_append_string(sb,
                             lex_symbol(lexer, enum_pattern->symbol_handle));
            if (enum_pattern->braced_payload &&
                enum_pattern->pattern_count == 1) {
                sb_append_char(sb, ' ');
                format_emit_pattern(
                    sb,
                    cst,
                    lexer,
                    cst->pattern_items[enum_pattern->first_pattern],
                    false);
                break;
            }
            if (enum_pattern->pattern_count == 0) {
                break;
            }
            sb_append_char(sb, '(');
            for (u32 i = 0; i < enum_pattern->pattern_count; ++i) {
                if (i > 0) {
                    sb_append_cstr(sb, ", ");
                }
                format_emit_pattern(
                    sb,
                    cst,
                    lexer,
                    cst->pattern_items[enum_pattern->first_pattern + i],
                    explicit_binds);
            }
            sb_append_char(sb, ')');
        }
        break;
    }
    if (pattern->error_postfix) {
        sb_append_char(sb, '!');
    }
}

internal void format_emit_expr(StringBuilder* sb,
                               const Cst*     cst,
                               const Lexer*   lexer,
                               u32            node_index,
                               int            parent_precedence)
{
    const CstNode* node            = &cst->nodes[node_index];
    int            node_precedence = format_expr_precedence(node);
    bool wrap = node->kind != CK_Group && node_precedence < parent_precedence;

    if (wrap) {
        sb_append_char(sb, '(');
    }

    switch (node->kind) {
    case CK_IntegerLiteral:
        format_emit_integer_literal(sb, lexer, node->token_index);
        break;
    case CK_FloatLiteral:
        format_emit_float_literal(sb, lexer, node->token_index);
        break;
    case CK_BoolLiteral:
        sb_append_cstr(sb, node->a != 0 ? "yes" : "no");
        break;
    case CK_NilLiteral:
        sb_append_cstr(sb, "nil");
        break;
    case CK_StringLiteral:
        format_emit_string_literal(sb,
                                   lexer->strings[node->a],
                                   lexer->tokens[node->token_index].kind ==
                                       TK_CString);
        break;
    case CK_StringConcat:
        {
            if (format_string_concat_has_source_line_break(
                    cst, lexer, node_index)) {
                format_emit_source_multiline_string_concat(
                    sb, cst, lexer, node_index);
            } else {
                StringBuilder concat = {0};
                sb_init(&concat, &temp_arena);
                if (format_collect_plain_string_concat(
                        &concat, cst, lexer, node_index)) {
                    format_emit_string_literal(
                        sb, sb_to_string(&concat), false);
                } else {
                    format_emit_expr(sb, cst, lexer, node->a, node_precedence);
                    sb_append_char(sb, ' ');
                    format_emit_expr(sb, cst, lexer, node->b, node_precedence);
                }
            }
        }
        break;
    case CK_InterpolatedString:
        sb_append_cstr(sb,
                       lexer->tokens[node->token_index].kind ==
                               TK_StringContinuationStart
                           ? "+\""
                           : "$\"");
        for (u32 i = node->a; i < node->b; ++i) {
            const CstNode* part = &cst->nodes[i];
            if (part->kind == CK_StringLiteral) {
                format_emit_interpolated_string_text(sb,
                                                     lexer->strings[part->a]);
                continue;
            }
            if (part->kind == CK_InterpPartExpr) {
                if (format_node_is_block_form_on(cst, part->a)) {
                    sb_append_cstr(sb, "{\n");
                    u32 indent_level = g_format_expr_indent_level + 1;
                    format_emit_indent(sb, indent_level);
                    format_emit_on_block_multiline(
                        sb, cst, lexer, part->a, indent_level);
                    sb_append_char(sb, '\n');
                    format_emit_indent(sb, g_format_expr_indent_level);
                } else {
                    sb_append_char(sb, '{');
                    format_emit_expr(sb, cst, lexer, part->a, 0);
                }
                if (part->b) {
                    sb_append_char(sb, ':');
                    if (part->b & (1u << 19)) {
                        sb_append_char(sb, '0');
                    }
                    u32 width = (part->b >> 8) & 2047;
                    if (width) {
                        sb_format(sb, "%u", width);
                    }
                    sb_append_char(sb, part->b & 255);
                }
                sb_append_char(sb, '}');
                continue;
            }
            error_ice("Unhandled interpolated string part kind: %u",
                      part->kind);
        }
        sb_append_char(sb, '"');
        break;
    case CK_SymbolRef:
        sb_append_string(sb, lex_symbol(lexer, cst_get_symbol(node)));
        break;
    case CK_MacroRef:
        sb_append_char(sb, '@');
        sb_append_string(sb, lex_symbol(lexer, cst_get_symbol(node)));
        break;
    case CK_Group:
        sb_append_char(sb, '(');
        format_emit_expr(sb, cst, lexer, node->a, 0);
        sb_append_char(sb, ')');
        break;
    case CK_Tuple:
        sb_append_char(sb, '(');
        for (u32 i = 0; i < node->b; ++i) {
            if (i > 0) {
                sb_append_cstr(sb, ", ");
            }
            format_emit_expr(sb, cst, lexer, cst->tuple_items[node->a + i], 0);
        }
        if (node->b == 1) {
            sb_append_char(sb, ',');
        }
        sb_append_char(sb, ')');
        break;
    case CK_Array:
        if (format_array_literal_has_protected_region(lexer, node) &&
            format_emit_original_node_source(sb, cst, lexer, node)) {
            break;
        }
        if (!format_node_is_single_line(cst, lexer, node_index)) {
            format_emit_array_multiline(
                sb, cst, lexer, node, g_format_expr_indent_level);
            break;
        }
        sb_append_char(sb, '[');
        for (u32 i = 0; i < node->b; ++i) {
            if (i > 0) {
                sb_append_cstr(sb, ", ");
            }
            format_emit_expr(sb, cst, lexer, cst->tuple_items[node->a + i], 0);
        }
        sb_append_char(sb, ']');
        break;
    case CK_Plex:
    case CK_PlexUpdate:
        {
            const CstPlexLiteralInfo* plex = &cst->plex_literals[node->a];
            if (!format_node_is_single_line(cst, lexer, node_index) &&
                !format_plex_literal_fits_single_line(
                    cst, lexer, node_index, format_sb_current_column(sb))) {
                format_emit_plex_literal_multiline(
                    sb, cst, lexer, node_index, g_format_expr_indent_level);
                u32 end = format_node_end_token_index(cst, lexer, node_index);
                if (end < array_count(lexer->tokens) &&
                    (lexer->tokens[end].kind == TK_Bang ||
                     lexer->tokens[end].kind == TK_Question)) {
                    format_trim_trailing_space_after_multiline_close(sb, '}');
                    sb_append_char(
                        sb, lexer->tokens[end].kind == TK_Bang ? '!' : '?');
                }
                break;
            }

            if (plex->target_node_index != U32_MAX) {
                format_emit_expr(sb, cst, lexer, plex->target_node_index, 0);
            }
            if (node->kind == CK_PlexUpdate) {
                sb_append_cstr(sb, " with");
            }

            sb_append_cstr(sb,
                           (plex->target_node_index != U32_MAX ||
                            node->kind == CK_PlexUpdate)
                               ? " { "
                               : "{ ");
            for (u32 i = 0; i < plex->field_count; ++i) {
                if (i > 0) {
                    sb_append_char(sb, ' ');
                }
                const CstPlexLiteralField* field =
                    &cst->plex_literal_fields[plex->first_field + i];
                string field_name = lex_symbol(lexer, field->symbol_handle);
                sb_append_string(sb, field_name);
                if (format_plex_field_is_shorthand(cst, field)) {
                    continue;
                }
                sb_append_cstr(sb, ": ");
                format_emit_expr(sb, cst, lexer, field->value_node_index, 0);
            }
            if (plex->flags & CPLF_DefaultMissing) {
                if (plex->field_count > 0) {
                    sb_append_char(sb, ' ');
                }
                sb_append_cstr(sb, "...");
            }
            sb_append_cstr(sb, " }");
            u32 end = format_node_end_token_index(cst, lexer, node_index);
            if (end < array_count(lexer->tokens) &&
                (lexer->tokens[end].kind == TK_Bang ||
                 lexer->tokens[end].kind == TK_Question)) {
                sb_append_char(sb,
                               lexer->tokens[end].kind == TK_Bang ? '!' : '?');
            }
        }
        break;
    case CK_Assign:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_char(sb, ' ');
        sb_append_string(sb, format_assignment_operator(lexer, node));
        sb_append_char(sb, ' ');
        format_emit_wrapped_call_expr_if_long(sb,
                                              cst,
                                              lexer,
                                              node->b,
                                              format_sb_current_column(sb),
                                              g_format_expr_indent_level);
        break;
    case CK_IntegerNegate:
        sb_append_char(sb, '-');
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        break;
    case CK_LogicalNot:
        sb_append_char(sb, '!');
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        break;
    case CK_BitwiseNot:
        sb_append_char(sb, '~');
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        break;
    case CK_AddressOf:
        sb_append_char(sb, '^');
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        break;
    case CK_Deref:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_char(sb, '^');
        break;
    case CK_ErrorInject:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        if (format_node_end_token_index(cst, lexer, node->a) !=
            node->token_index) {
            sb_append_char(sb, '!');
        }
        break;
    case CK_Propagate:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        if (format_node_end_token_index(cst, lexer, node->a) !=
            node->token_index) {
            sb_append_char(sb, '?');
        }
        break;
    case CK_ReturnExpr:
        sb_append_cstr(sb, "return");
        if (node->a != U32_MAX) {
            sb_append_char(sb, ' ');
            if (format_node_is_block_form_on(cst, node->a)) {
                format_emit_on_block_multiline(
                    sb, cst, lexer, node->a, g_format_expr_indent_level);
            } else {
                format_emit_expr(sb, cst, lexer, node->a, 0);
            }
        }
        break;
    case CK_BreakExpr:
        sb_append_cstr(sb, "break");
        if (node->b != U32_MAX) {
            sb_append_cstr(sb, " $");
            sb_append_string(sb, lex_symbol(lexer, node->b));
        }
        if (node->a != U32_MAX) {
            sb_append_char(sb, ' ');
            format_emit_expr(sb, cst, lexer, node->a, 0);
        }
        break;
    case CK_BreakOn:
        {
            const CstNode* break_node = &cst->nodes[node->b];
            ASSERT(break_node->kind == CK_BreakExpr,
                   "Expected break expression");
            sb_append_cstr(sb, "break");
            if (break_node->b != U32_MAX) {
                sb_append_cstr(sb, " $");
                sb_append_string(sb, lex_symbol(lexer, break_node->b));
            }
            sb_append_cstr(sb, " on ");
            format_emit_expr(sb, cst, lexer, node->a, 0);
            sb_append_cstr(sb, " => ");
            format_emit_expr(sb, cst, lexer, break_node->a, 0);
        }
        break;
    case CK_ContinueExpr:
        sb_append_cstr(sb, "again");
        if (node->b != U32_MAX) {
            sb_append_cstr(sb, " $");
            sb_append_string(sb, lex_symbol(lexer, node->b));
        }
        break;
    case CK_ExprBlock:
        if (lexer->tokens[node->token_index].kind != TK_LBrace) {
            sb_append_cstr(sb, "$");
        }
        if (node->b != U32_MAX) {
            sb_append_string(sb, lex_symbol(lexer, node->b));
            sb_append_char(sb, ' ');
        }
        sb_append_cstr(sb, "{\n");
        format_emit_block_contents(
            sb, cst, lexer, node->a, g_format_expr_indent_level + 1);
        format_emit_indent(sb, g_format_expr_indent_level);
        sb_append_char(sb, '}');
        break;
    case CK_For:
        {
            const CstForInfo* for_info = &cst->fors[node->a];
            sb_append_cstr(sb, "for");
            if (for_info->iterable_node_index != U32_MAX) {
                sb_append_char(sb, ' ');
                if (for_info->index_symbol != U32_MAX) {
                    sb_append_string(sb,
                                     lex_symbol(lexer, for_info->index_symbol));
                    sb_append_cstr(sb, ", ");
                }
                sb_append_string(sb, lex_symbol(lexer, for_info->item_symbol));
                sb_append_cstr(sb, " in ");
                format_emit_expr(
                    sb, cst, lexer, for_info->iterable_node_index, 0);
            } else if (for_info->mode == CFM_CStyle) {
                format_emit_c_style_for_header(sb,
                                               cst,
                                               lexer,
                                               for_info,
                                               node->token_index,
                                               g_format_expr_indent_level);
            } else if (for_info->condition_node_index != U32_MAX) {
                format_emit_for_condition_header(
                    sb,
                    cst,
                    lexer,
                    for_info->condition_node_index,
                    node->token_index,
                    cst->nodes[node->b].token_index,
                    g_format_expr_indent_level);
            }
            if (for_info->label_symbol != U32_MAX) {
                sb_append_cstr(sb, " $");
                sb_append_string(sb, lex_symbol(lexer, for_info->label_symbol));
            }
            u32 indent_level = g_format_expr_indent_level;
            sb_append_cstr(sb, " {\n");
            format_emit_block_contents(
                sb, cst, lexer, node->b, indent_level + 1);
            format_emit_indent(sb, indent_level);
            sb_append_char(sb, '}');
            if (for_info->else_block_index != U32_MAX) {
                sb_append_cstr(sb, " else {\n");
                format_emit_block_contents(sb,
                                           cst,
                                           lexer,
                                           for_info->else_block_index,
                                           indent_level + 1);
                format_emit_indent(sb, indent_level);
                sb_append_char(sb, '}');
            }
        }
        break;
    case CK_IntegerPlus:
        if (lexer->tokens[node->token_index].kind == TK_Plus &&
            format_node_is_string_continuation_operand(cst, lexer, node->a) &&
            format_node_is_plain_string_continuation_rhs(cst, lexer, node->b)) {
            format_emit_expr(sb, cst, lexer, node->a, node_precedence);
            sb_append_cstr(sb, " +");
            format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
            break;
        }
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " + ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_IntegerMinus:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " - ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_IntegerMultiply:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " * ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_IntegerDivide:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " / ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_IntegerModulo:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " % ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_BitwiseAnd:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " & ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_BitwiseXor:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " ~ ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_BitwiseOr:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " | ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_ShiftLeft:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " << ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_ShiftRight:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " >> ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_Equal:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " == ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_NotEqual:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " != ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_Less:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " < ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_LessEqual:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " <= ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_Greater:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " > ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_GreaterEqual:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " >= ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_InRange:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " in [");
        format_emit_expr(sb, cst, lexer, node->b, 0);
        sb_append_char(sb, ']');
        break;
    case CK_LogicalAnd:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " && ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_LogicalOr:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, " || ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence + 1);
        break;
    case CK_Fallback:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence + 1);
        sb_append_cstr(sb, " \\ ");
        format_emit_expr(sb, cst, lexer, node->b, node_precedence);
        break;
    case CK_Call:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_char(sb, '(');
        {
            const CstCallInfo* call = &cst->calls[node->b];
            for (u32 i = 0; i < call->arg_count; ++i) {
                if (i > 0) {
                    sb_append_cstr(sb, ", ");
                }
                format_emit_expr(
                    sb, cst, lexer, cst->call_args[call->first_arg + i], 0);
            }
            if (call->arg_count > 0) {
                format_trim_trailing_space_after_multiline_close(sb, '}');
            }
        }
        sb_append_char(sb, ')');
        break;
    case CK_Cast:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_cstr(sb, ".as(");
        {
            const CstCastInfo* cast = &cst->casts[node->b];
            if (cast->type_node_index != U32_MAX) {
                format_emit_expr(sb, cst, lexer, cast->type_node_index, 0);
            }
            if (cast->extra_node_index != U32_MAX) {
                if (cast->type_node_index != U32_MAX) {
                    sb_append_cstr(sb, ", ");
                }
                format_emit_expr(sb, cst, lexer, cast->extra_node_index, 0);
            }
        }
        sb_append_char(sb, ')');
        break;
    case CK_TupleField:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_format(sb, ".%u", node->b);
        break;
    case CK_Field:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_char(sb, '.');
        sb_append_string(sb, lex_symbol(lexer, node->b));
        break;
    case CK_EnumVariant:
        sb_append_char(sb, '.');
        sb_append_string(sb, lex_symbol(lexer, node->a));
        break;
    case CK_Index:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_char(sb, '[');
        if (cst->nodes[node->b].kind == CK_Tuple &&
            (cst->nodes[node->b].flags & CNF_TypeArguments)) {
            const CstNode* args = &cst->nodes[node->b];
            for (u32 i = 0; i < args->b; ++i) {
                if (i) {
                    sb_append_cstr(sb, ", ");
                }
                format_emit_expr(
                    sb, cst, lexer, cst->tuple_items[args->a + i], 0);
            }
        } else {
            format_emit_expr(sb, cst, lexer, node->b, 0);
        }
        sb_append_char(sb, ']');
        break;
    case CK_Slice:
        {
            const CstSliceInfo* slice = &cst->slices[node->a];
            format_emit_expr(
                sb, cst, lexer, slice->target_node_index, node_precedence);
            sb_append_char(sb, '[');
            if (slice->start_node_index != U32_MAX) {
                format_emit_expr(sb, cst, lexer, slice->start_node_index, 0);
            }
            sb_append_cstr(sb, "..");
            if (slice->end_node_index != U32_MAX) {
                format_emit_expr(sb, cst, lexer, slice->end_node_index, 0);
            }
            sb_append_char(sb, ']');
        }
        break;
    case CK_RangeExclusive:
    case CK_RangeInclusive:
        format_emit_expr(sb, cst, lexer, node->a, 0);
        sb_append_cstr(sb, node->kind == CK_RangeExclusive ? " .. " : " ..= ");
        format_emit_expr(sb, cst, lexer, node->b, 0);
        break;
    case CK_On:
        {
            const CstOnInfo* on = &cst->ons[node->b];
            if (!on->shorthand) {
                sb_append_cstr(sb, "on");
            }
            if (on->kind != COK_Condition) {
                if (!on->shorthand) {
                    sb_append_char(sb, ' ');
                }
                if (on->shorthand && cst->nodes[node->a].kind == CK_Call) {
                    Arena temporary = {0};
                    arena_init(&temporary);
                    string flat = format_render_expr_to_string(
                        &temporary, cst, lexer, node->a);
                    const CstOnBranch* handler =
                        &cst->on_branches[on->first_branch + 1];
                    usize suffix =
                        9 +
                        (handler->binder_symbol_handle != U32_MAX
                             ? lex_symbol(lexer, handler->binder_symbol_handle)
                                       .count +
                                   3
                             : 0);
                    usize column = format_sb_current_column(sb);
                    if (column + flat.count + suffix > FORMAT_WRAP_WIDTH) {
                        format_emit_call_multiline_aligned(
                            sb, cst, lexer, node->a, column);
                    } else {
                        format_emit_expr(
                            sb, cst, lexer, node->a, node_precedence);
                    }
                    arena_done(&temporary);
                } else {
                    format_emit_expr(sb, cst, lexer, node->a, node_precedence);
                }
            }
            if (on->shorthand) {
                const CstOnBranch* branch =
                    &cst->on_branches[on->first_branch + 1];
                sb_append_cstr(sb, " else ");
                if (branch->binder_symbol_handle != U32_MAX) {
                    sb_append_char(sb, '[');
                    sb_append_string(
                        sb, lex_symbol(lexer, branch->binder_symbol_handle));
                    sb_append_cstr(sb, "] ");
                }
                format_emit_expr(sb, cst, lexer, branch->expr_node_index, 0);
                break;
            }
            if (on->kind == COK_Bool) {
                const CstOnBranch* true_branch =
                    &cst->on_branches[on->first_branch];
                sb_append_cstr(sb, " => ");
                if (true_branch->binder_symbol_handle != U32_MAX) {
                    sb_append_char(sb, '[');
                    sb_append_string(
                        sb,
                        lex_symbol(lexer, true_branch->binder_symbol_handle));
                    sb_append_cstr(sb, "] ");
                }
                format_emit_expr(
                    sb, cst, lexer, true_branch->expr_node_index, 0);
                if (on->branch_count == 1) {
                    break;
                }
                const CstOnBranch* else_branch =
                    &cst->on_branches[on->first_branch + 1];
                sb_append_cstr(sb, " else ");
                if (else_branch->binder_symbol_handle != U32_MAX) {
                    sb_append_char(sb, '[');
                    sb_append_string(
                        sb,
                        lex_symbol(lexer, else_branch->binder_symbol_handle));
                    sb_append_cstr(sb, "] ");
                }
                format_emit_expr(
                    sb, cst, lexer, else_branch->expr_node_index, 0);
                break;
            }

            sb_append_cstr(sb, " { ");
            for (u32 i = 0; i < on->branch_count; ++i) {
                if (i > 0) {
                    sb_append_char(sb, ' ');
                }
                const CstOnBranch* branch =
                    &cst->on_branches[on->first_branch + i];
                if (branch->flags & COBF_Else) {
                    sb_append_cstr(sb, "else");
                } else if (on->kind == COK_Condition) {
                    format_emit_expr(
                        sb, cst, lexer, branch->guard_node_index, 0);
                } else {
                    for (u32 pattern = 0; pattern < branch->pattern_count;
                         ++pattern) {
                        if (pattern > 0) {
                            sb_append_cstr(sb, ", ");
                        }
                        format_emit_pattern(
                            sb,
                            cst,
                            lexer,
                            cst->pattern_items[branch->pattern_index + pattern],
                            true);
                    }
                }
                if (branch->binder_symbol_handle != U32_MAX &&
                    !(branch->flags & AOBF_ImplicitBinder)) {
                    sb_append_cstr(sb, " as ");
                    sb_append_string(
                        sb, lex_symbol(lexer, branch->binder_symbol_handle));
                }
                if (branch->guard_node_index != U32_MAX &&
                    on->kind != COK_Condition) {
                    sb_append_cstr(sb, " on ");
                    format_emit_expr(
                        sb, cst, lexer, branch->guard_node_index, 0);
                }
                sb_append_cstr(sb, " => ");
                format_emit_expr(sb, cst, lexer, branch->expr_node_index, 0);
            }
            sb_append_cstr(sb, " }");
        }
        break;
    case CK_TypeEnum:
        format_emit_type_enum_multiline(sb, cst, lexer, node_index, 0);
        break;
    case CK_Trait:
        format_emit_trait_multiline(sb, cst, lexer, node_index, 0);
        break;
    case CK_TypeFn:
        format_emit_fn_signature(sb, cst, lexer, node->a, true);
        break;
    case CK_TypeNever:
        sb_append_char(sb, '!');
        break;
    case CK_TypeApply:
        {
            const CstTypeApplyInfo* apply = &cst->type_applications[node->a];
            format_emit_expr(sb, cst, lexer, apply->target_node_index, 0);
            sb_append_char(sb, '[');
            for (u32 i = 0; i < apply->arg_count; ++i) {
                if (i > 0) {
                    sb_append_cstr(sb, ", ");
                }
                format_emit_expr(
                    sb, cst, lexer, cst->tuple_items[apply->first_arg + i], 0);
            }
            sb_append_char(sb, ']');
        }
        break;
    case CK_TypeTuple:
        sb_append_char(sb, '(');
        for (u32 i = 0; i < node->b; ++i) {
            if (i > 0) {
                sb_append_cstr(sb, ", ");
            }
            format_emit_expr(sb, cst, lexer, cst->tuple_items[node->a + i], 0);
        }
        if (node->b == 1) {
            sb_append_char(sb, ',');
        }
        sb_append_char(sb, ')');
        break;
    case CK_TypeArray:
        sb_append_char(sb, '[');
        format_emit_expr(sb, cst, lexer, node->a, 0);
        sb_append_char(sb, ']');
        format_emit_expr(sb, cst, lexer, node->b, 0);
        break;
    case CK_TypeSlice:
        sb_append_cstr(sb, "[]");
        format_emit_expr(sb, cst, lexer, node->a, 0);
        break;
    case CK_TypeDynamicArray:
        sb_append_char(sb, '[');
        if (node->a != UINT32_MAX) {
            format_emit_expr(sb, cst, lexer, node->a, 0);
        }
        sb_append_cstr(sb, "..]");
        format_emit_expr(sb, cst, lexer, node->b, 0);
        break;
    case CK_TypePointer:
        sb_append_char(sb, '^');
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        break;
    case CK_TypeOptional:
        sb_append_char(sb, '?');
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        break;
    case CK_TypeResult:
        format_emit_expr(sb, cst, lexer, node->a, node_precedence);
        sb_append_char(sb, '\\');
        format_emit_expr(sb, cst, lexer, node->b, node_precedence);
        break;
    case CK_TypePlex:
        {
            const CstPlexTypeInfo* plex     = &cst->plex_types[node->a];
            bool                   is_union = (plex->flags & CPTF_Union) != 0;
            sb_append_cstr(sb, is_union ? "union" : "plex");
            if (plex->generic_params_index != U32_MAX) {
                const CstGenericParams* generic =
                    &cst->generic_params[plex->generic_params_index];
                sb_append_cstr(sb, " [");
                for (u32 i = 0; i < generic->symbol_count; ++i) {
                    if (i > 0) {
                        sb_append_cstr(sb, ", ");
                    }
                    sb_append_string(
                        sb,
                        lex_symbol(
                            lexer,
                            cst->generic_param_symbols[generic->first_symbol +
                                                       i]));
                }
                sb_append_char(sb, ']');
            }
            if (!is_union && (plex->flags & CPTF_Packed)) {
                sb_append_cstr(sb, " #packed");
            } else if (!is_union && (plex->flags & CPTF_C)) {
                sb_append_cstr(sb, " #c");
            }
            sb_append_cstr(sb, " {");
            for (u32 i = 0; i < plex->field_count; ++i) {
                const CstPlexField* field =
                    &cst->plex_fields[plex->first_field + i];
                sb_append_char(sb, ' ');
                if (field->bit_field_group) {
                    format_emit_expr(sb, cst, lexer, field->type_node_index, 0);
                    sb_append_cstr(sb, " {");
                    for (u32 bit = 0; bit < field->bit_field_count; ++bit) {
                        const CstPlexBitField* bit_field =
                            &cst->plex_bit_fields[field->first_bit_field + bit];
                        sb_append_char(sb, ' ');
                        sb_append_string(
                            sb, lex_symbol(lexer, bit_field->symbol_handle));
                        if (bit_field->type_node_index != U32_MAX) {
                            sb_append_char(sb, ' ');
                            format_emit_expr(
                                sb, cst, lexer, bit_field->type_node_index, 0);
                        }
                        sb_append_cstr(sb, " : ");
                        format_emit_expr(
                            sb, cst, lexer, bit_field->width_node_index, 0);
                    }
                    sb_append_cstr(sb, " }");
                } else if (field->embedded) {
                    if (lexer->tokens[field->token_index].kind == TK_use) {
                        sb_append_cstr(sb, "use ");
                    }
                } else {
                    sb_append_string(sb,
                                     lex_symbol(lexer, field->symbol_handle));
                    sb_append_char(sb, ' ');
                }
                format_emit_expr(sb, cst, lexer, field->type_node_index, 0);
            }
            sb_append_cstr(sb, " }");
        }
        break;
    case CK_FnExpr:
        format_emit_fn_signature(sb, cst, lexer, node->a, false);
        sb_append_cstr(sb, " => ");
        format_emit_fn_expr_body(
            sb, cst, lexer, node->b, g_format_expr_indent_level);
        break;
    case CK_FnBlock:
        {
            u32 return_expr = U32_MAX;
            if (format_fn_block_shorthand_expr(
                    cst, lexer, node_index, &return_expr)) {
                format_emit_fn_signature(sb, cst, lexer, node->a, false);
                sb_append_cstr(sb, " => ");
                format_emit_fn_expr_body(
                    sb, cst, lexer, return_expr, g_format_expr_indent_level);
            } else {
                format_emit_fn_signature(sb, cst, lexer, node->a, true);
                sb_append_cstr(sb, " {\n");
                format_emit_block_contents(
                    sb, cst, lexer, node->b, g_format_expr_indent_level + 1);
                format_emit_indent(sb, g_format_expr_indent_level);
                sb_append_cstr(sb, "}");
            }
        }
        break;
    case CK_CompoundFn:
        sb_append_cstr(sb, "fn {\n");
        format_emit_block_contents(
            sb, cst, lexer, node->a, g_format_expr_indent_level + 1);
        format_emit_indent(sb, g_format_expr_indent_level);
        sb_append_cstr(sb, "}");
        break;
    case CK_FfiDef:
        format_emit_ffi_def(sb, cst, lexer, node->a, node->flags);
        break;
    case CK_FfiBlock:
        format_emit_ffi_block(sb, cst, lexer, node->a, 0);
        break;
    case CK_ModRef:
        format_emit_mod_ref(sb, cst, lexer, node->a);
        break;
    case CK_Use:
        if (node->flags & CNF_Public) {
            sb_append_cstr(sb, "pub ");
        }
        sb_append_cstr(sb, "use ");
        if (cst->nodes[node->a].kind == CK_ModRef) {
            format_emit_module_path(sb, cst, lexer, cst->nodes[node->a].a);
        } else {
            format_emit_expr(sb, cst, lexer, node->a, 0);
        }
        break;
    default:
        error_ice("Unhandled CST node kind in formatter expression rendering: "
                  "%u",
                  node->kind);
        break;
    }

    if (wrap) {
        sb_append_char(sb, ')');
    }
}

internal bool
format_emit_block_form_on_single_line_if_fits(StringBuilder* sb,
                                              const Cst*     cst,
                                              const Lexer*   lexer,
                                              u32            node_index,
                                              int            parent_precedence,
                                              usize          prefix_width,
                                              u32            indent_level)
{
    if (!format_node_is_block_form_on(cst, node_index)) {
        return false;
    }

    const CstNode*   node = &cst->nodes[node_index];
    const CstOnInfo* on   = &cst->ons[node->b];
    if (on->branch_count > 2) {
        return false;
    }
    // A single line cannot keep arm comments; the multiline form places them.
    if (format_node_has_inner_comment(cst, lexer, node_index)) {
        return false;
    }

    Arena temp_arena = {0};
    arena_init(&temp_arena);

    StringBuilder single_line = {0};
    sb_init(&single_line, &temp_arena);

    u32 saved_indent           = g_format_expr_indent_level;
    g_format_expr_indent_level = indent_level;
    format_emit_expr(&single_line, cst, lexer, node_index, parent_precedence);
    g_format_expr_indent_level = saved_indent;

    string rendered            = sb_to_string(&single_line);
    if (!format_string_has_newline(rendered) &&
        prefix_width + rendered.count <= FORMAT_WRAP_WIDTH) {
        sb_append_string(sb, rendered);
        arena_done(&temp_arena);
        return true;
    }

    arena_done(&temp_arena);
    return false;
}

internal void format_emit_expr_with_indent(StringBuilder* sb,
                                           const Cst*     cst,
                                           const Lexer*   lexer,
                                           u32            node_index,
                                           int            parent_precedence,
                                           u32            indent_level)
{
    u32 saved_indent           = g_format_expr_indent_level;
    g_format_expr_indent_level = indent_level;
    if (format_node_is_block_form_on(cst, node_index)) {
        if (!format_emit_block_form_on_single_line_if_fits(
                sb,
                cst,
                lexer,
                node_index,
                parent_precedence,
                format_sb_current_column(sb),
                indent_level)) {
            format_emit_on_block_multiline(
                sb, cst, lexer, node_index, indent_level);
        }
    } else {
        format_emit_expr(sb, cst, lexer, node_index, parent_precedence);
    }
    g_format_expr_indent_level = saved_indent;
}

internal bool format_expr_has_multiline_plex(const Cst*   cst,
                                             const Lexer* lexer,
                                             u32          node_index)
{
    if (node_index >= array_count(cst->nodes)) {
        return false;
    }
    const CstNode* node = &cst->nodes[node_index];
    switch (node->kind) {
    case CK_Plex:
    case CK_PlexUpdate:
        return !format_node_is_single_line(cst, lexer, node_index);
    case CK_Call:
        {
            const CstCallInfo* call = &cst->calls[node->b];
            for (u32 i = 0; i < call->arg_count; ++i) {
                if (format_expr_has_multiline_plex(
                        cst, lexer, cst->call_args[call->first_arg + i])) {
                    return true;
                }
            }
            return format_expr_has_multiline_plex(cst, lexer, node->a);
        }
    case CK_Assign:
        return format_expr_has_multiline_plex(cst, lexer, node->b);
    case CK_Return:
    case CK_ReturnExpr:
    case CK_ErrorInject:
    case CK_Propagate:
    case CK_AddressOf:
    case CK_Deref:
    case CK_Cast:
        return format_expr_has_multiline_plex(cst, lexer, node->a);
    default:
        return false;
    }
}

internal void format_emit_call_multiline_aligned(StringBuilder* sb,
                                                 const Cst*     cst,
                                                 const Lexer*   lexer,
                                                 u32            node_index,
                                                 usize call_start_column)
{
    const CstNode* node = &cst->nodes[node_index];
    ASSERT(node->kind == CK_Call, "Expected call expression");

    Arena arena = {0};
    arena_init(&arena);

    string callee = format_render_expr_to_string(&arena, cst, lexer, node->a);
    sb_append_string(sb, callee);
    sb_append_char(sb, '(');

    const CstCallInfo* call = &cst->calls[node->b];
    if (call->arg_count == 0) {
        sb_append_char(sb, ')');
        arena_done(&arena);
        return;
    }

    Array(string) arg_texts             = NULL;
    Array(usize) arg_start_offsets      = NULL;
    Array(usize) arg_end_offsets        = NULL;
    Array(usize) arg_code_widths        = NULL;
    Array(bool) arg_has_comments        = NULL;
    Array(u32) arg_comment_indices      = NULL;
    Array(usize) arg_comment_columns    = NULL;
    Array(usize) arg_before_offsets     = NULL;
    Array(bool) arg_comment_after_close = NULL;

    usize arg_column                    = call_start_column + callee.count + 1;
    u32   close_token = format_node_end_token_index(cst, lexer, node_index);
    for (u32 i = 0; i < call->arg_count; ++i) {
        u32           arg_index = cst->call_args[call->first_arg + i];
        StringBuilder arg_sb    = {0};
        sb_init(&arg_sb, &arena);
        format_emit_spaces(&arg_sb, arg_column);
        bool saved_suppress_wrap      = g_format_suppress_string_wrap;
        g_format_suppress_string_wrap = true;
        format_emit_expr(&arg_sb, cst, lexer, arg_index, 0);
        g_format_suppress_string_wrap = saved_suppress_wrap;
        string arg_text =
            string_from(arg_sb.data + arg_column, arg_sb.size - arg_column);
        u32 line_end_token = format_node_end_token_index(cst, lexer, arg_index);
        bool comment_after_close = false;
        if (i + 1 < call->arg_count) {
            u32 next_arg_index = cst->call_args[call->first_arg + i + 1];
            u32 next_arg_token = cst->nodes[next_arg_index].token_index;
            for (u32 token = line_end_token + 1;
                 token < next_arg_token && token < array_count(lexer->tokens);
                 ++token) {
                if (lexer->tokens[token].kind == TK_Comma) {
                    line_end_token = token;
                    break;
                }
            }
        } else {
            line_end_token      = close_token;
            comment_after_close = true;
        }

        usize line_end_offset =
            lex_token_end_offset(lexer, &lexer->tokens[line_end_token]);
        u32  comment_index = U32_MAX;
        bool has_comment   = format_trivia_trailing_comment_after_token(
            g_format_trivia, line_end_token, &comment_index);
        if (g_format_trivia == NULL) {
            has_comment = format_find_trailing_comment_index_after_offset(
                lexer->source, lexer, line_end_offset, &comment_index);
        }

        usize before_offset = lexer->source.source.count;
        if (i + 1 < call->arg_count) {
            u32 next_arg_index = cst->call_args[call->first_arg + i + 1];
            before_offset =
                lexer->tokens[cst->nodes[next_arg_index].token_index].offset;
        }

        usize code_width = arg_column + arg_text.count;
        if (i + 1 < call->arg_count) {
            code_width++;
        } else if (comment_after_close) {
            code_width++;
        }

        array_push(arg_texts, arg_text);
        array_push(arg_start_offsets,
                   lexer->tokens[cst->nodes[arg_index].token_index].offset);
        array_push(arg_end_offsets, line_end_offset);
        array_push(arg_code_widths, code_width);
        array_push(arg_has_comments, has_comment);
        array_push(arg_comment_indices, comment_index);
        array_push(arg_comment_columns, 0);
        array_push(arg_before_offsets, before_offset);
        array_push(arg_comment_after_close, comment_after_close);
    }

    format_plan_trailing_comment_columns(lexer,
                                         call->arg_count,
                                         arg_start_offsets,
                                         arg_end_offsets,
                                         arg_code_widths,
                                         arg_has_comments,
                                         arg_comment_indices,
                                         arg_comment_columns);

    u32  comment_index = 0;
    bool close_emitted = false;
    for (u32 i = 0; i < call->arg_count; ++i) {
        if (i > 0) {
            if (sb->size == 0 || sb->data[sb->size - 1] != '\n') {
                sb_append_char(sb, '\n');
            }
            format_emit_spaces(sb, arg_column);
        }
        sb_append_string(sb, arg_texts[i]);
        if (i + 1 < call->arg_count) {
            sb_append_char(sb, ',');
        } else if (arg_comment_after_close[i] && arg_has_comments[i]) {
            sb_append_char(sb, ')');
            close_emitted = true;
        }
        if (arg_has_comments[i]) {
            u32    first_comment_index = arg_comment_indices[i];
            string comment_text =
                format_merged_trailing_comment_text(lexer,
                                                    first_comment_index,
                                                    arg_comment_columns[i],
                                                    arg_before_offsets[i],
                                                    &comment_index);
            format_emit_trailing_comment_text_aligned(
                sb, comment_text, arg_comment_columns[i], arg_code_widths[i]);
            format_mark_comment_range_consumed(first_comment_index,
                                               comment_index);
        }
    }
    if (!close_emitted) {
        sb_append_char(sb, ')');
    }

    array_free(arg_texts);
    array_free(arg_start_offsets);
    array_free(arg_end_offsets);
    array_free(arg_code_widths);
    array_free(arg_has_comments);
    array_free(arg_comment_indices);
    array_free(arg_comment_columns);
    array_free(arg_before_offsets);
    array_free(arg_comment_after_close);

    arena_done(&arena);
}

internal bool format_chain_identifier_start(u8 ch)
{
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
}

internal bool format_chain_identifier_continue(u8 ch)
{
    return format_chain_identifier_start(ch) || (ch >= '0' && ch <= '9');
}

internal bool format_chain_dot_starts_call(string text, usize dot_index)
{
    usize i = dot_index + 1;
    if (i >= text.count || !format_chain_identifier_start(text.data[i])) {
        return false;
    }
    ++i;
    while (i < text.count && format_chain_identifier_continue(text.data[i])) {
        ++i;
    }
    return i < text.count && text.data[i] == '(';
}

internal string format_flatten_method_chain_continuations(Arena* arena,
                                                          string text,
                                                          bool*  out_changed)
{
    StringBuilder sb = {0};
    sb_init(&sb, arena);
    bool changed = false;
    for (usize i = 0; i < text.count; ++i) {
        if (text.data[i] == '\n') {
            usize next = i + 1;
            while (next < text.count &&
                   (text.data[next] == ' ' || text.data[next] == '\t')) {
                ++next;
            }
            if (next < text.count && text.data[next] == '.') {
                changed = true;
                i       = next - 1;
                continue;
            }
        }
        sb_append_char(&sb, text.data[i]);
    }

    *out_changed = changed;
    return changed ? sb_to_string(&sb) : text;
}

internal bool format_emit_wrapped_method_chain_if_long(StringBuilder* sb,
                                                       string         single,
                                                       usize prefix_width)
{
    Arena arena     = {0};
    bool  has_arena = false;
    if (format_string_has_newline(single)) {
        arena_init(&arena);
        has_arena      = true;
        bool flattened = false;
        single         = format_flatten_method_chain_continuations(
            &arena, single, &flattened);
        if (!flattened || format_string_has_newline(single)) {
            arena_done(&arena);
            return false;
        }
    }

    if (prefix_width + single.count <= FORMAT_WRAP_WIDTH) {
        if (has_arena) {
            arena_done(&arena);
        }
        return false;
    }
    Array(usize) dots  = NULL;
    i32  paren_depth   = 0;
    i32  bracket_depth = 0;
    i32  brace_depth   = 0;
    bool in_string     = false;
    bool escaped       = false;
    for (usize i = 0; i < single.count; ++i) {
        u8 ch = single.data[i];
        if (in_string) {
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                in_string = false;
            }
            continue;
        }

        if (ch == '"') {
            in_string = true;
            continue;
        }

        switch (ch) {
        case '(':
            ++paren_depth;
            break;
        case ')':
            --paren_depth;
            break;
        case '[':
            ++bracket_depth;
            break;
        case ']':
            --bracket_depth;
            break;
        case '{':
            ++brace_depth;
            break;
        case '}':
            --brace_depth;
            break;
        case '.':
            if (paren_depth == 0 && bracket_depth == 0 && brace_depth == 0 &&
                format_chain_dot_starts_call(single, i)) {
                array_push(dots, i);
            }
            break;
        }
    }

    if (array_count(dots) < 2) {
        array_free(dots);
        if (has_arena) {
            arena_done(&arena);
        }
        return false;
    }

    usize first_count = dots[1];
    if (prefix_width + first_count > FORMAT_WRAP_WIDTH) {
        array_free(dots);
        if (has_arena) {
            arena_done(&arena);
        }
        return false;
    }

    usize continuation_prefix_width = prefix_width + dots[0];
    for (u32 i = 1; i < array_count(dots); ++i) {
        usize start = dots[i];
        usize end   = i + 1 < array_count(dots) ? dots[i + 1] : single.count;
        if (continuation_prefix_width + (end - start) > FORMAT_WRAP_WIDTH) {
            array_free(dots);
            if (has_arena) {
                arena_done(&arena);
            }
            return false;
        }
    }

    sb_append_string(sb, string_from(single.data, first_count));
    for (u32 i = 1; i < array_count(dots); ++i) {
        usize start = dots[i];
        usize end   = i + 1 < array_count(dots) ? dots[i + 1] : single.count;
        sb_append_char(sb, '\n');
        format_emit_spaces(sb, continuation_prefix_width);
        sb_append_string(sb, string_from(single.data + start, end - start));
    }

    array_free(dots);
    if (has_arena) {
        arena_done(&arena);
    }
    return true;
}

internal bool format_emit_wrapped_call_expr_if_long(StringBuilder* sb,
                                                    const Cst*     cst,
                                                    const Lexer*   lexer,
                                                    u32            node_index,
                                                    usize          prefix_width,
                                                    u32            indent_level)
{
    const CstNode* node = &cst->nodes[node_index];
    if (format_node_is_block_form_on(cst, node_index)) {
        format_emit_on_block_multiline(
            sb, cst, lexer, node_index, indent_level);
        return false;
    }
    if (format_emit_bool_on_multiline_if_long_with_prefix(
            sb, cst, lexer, node_index, prefix_width, indent_level)) {
        return true;
    }

    Arena arena = {0};
    arena_init(&arena);
    StringBuilder single_sb = {0};
    sb_init(&single_sb, &arena);
    // Render at the real destination column so nested plex literals account
    // for the declaration and call prefix before choosing a compact layout.
    format_emit_spaces(&single_sb, prefix_width);
    bool saved_suppress_string_wrap = g_format_suppress_string_wrap;
    g_format_suppress_string_wrap   = true;
    format_emit_expr_with_indent(
        &single_sb, cst, lexer, node_index, 0, indent_level);
    g_format_suppress_string_wrap = saved_suppress_string_wrap;
    string single                 = string_from(single_sb.data + prefix_width,
                                                single_sb.size - prefix_width);

    if (node->kind != CK_Call) {
        sb_append_string(sb, single);
        arena_done(&arena);
        return false;
    }

    if (format_emit_wrapped_method_chain_if_long(sb, single, prefix_width)) {
        arena_done(&arena);
        return true;
    }

    bool call_parts_are_single_line = true;
    if (format_string_has_newline(
            format_render_expr_to_string(&arena, cst, lexer, node->a))) {
        call_parts_are_single_line = false;
    }

    const CstCallInfo* call = &cst->calls[node->b];
    for (u32 i = 0; i < call->arg_count && call_parts_are_single_line; ++i) {
        u32    arg_index = cst->call_args[call->first_arg + i];
        string arg_text =
            format_render_expr_to_string(&arena, cst, lexer, arg_index);
        if (format_string_has_newline(arg_text)) {
            call_parts_are_single_line = false;
        }
    }

    if (!call_parts_are_single_line ||
        (!format_string_has_newline(single) &&
         prefix_width + single.count <= FORMAT_WRAP_WIDTH)) {
        sb_append_string(sb, single);
        arena_done(&arena);
        return false;
    }

    u32 saved_indent           = g_format_expr_indent_level;
    g_format_expr_indent_level = indent_level;
    format_emit_call_multiline_aligned(
        sb, cst, lexer, node_index, prefix_width);
    g_format_expr_indent_level = saved_indent;
    arena_done(&arena);
    return true;
}

internal u32 g_format_value_indent_level = 0;

internal void format_emit_value_with_indent(StringBuilder* sb,
                                            const Cst*     cst,
                                            const Lexer*   lexer,
                                            u32            node_index,
                                            u32            indent_level)
{
    u32 saved_indent            = g_format_value_indent_level;
    g_format_value_indent_level = indent_level;
    format_emit_value(sb, cst, lexer, node_index);
    g_format_value_indent_level = saved_indent;
}

internal string format_render_on_branch_head(Arena*             arena,
                                             const Cst*         cst,
                                             const Lexer*       lexer,
                                             const CstOnBranch* branch,
                                             u32                indent_level)
{
    StringBuilder sb = {0};
    sb_init(&sb, arena);

    bool split_patterns = false;
    if (branch->pattern_count > 1) {
        for (u32 i = 0; i < branch->pattern_count; ++i) {
            const CstPattern* pattern =
                &cst->patterns[cst->pattern_items[branch->pattern_index + i]];
            if (pattern->kind == CPK_EnumVariant &&
                cst->enum_patterns[pattern->a].braced_payload) {
                split_patterns = true;
            }
        }
    }

    if (branch->flags & COBF_Else) {
        sb_append_cstr(&sb, "else");
    } else {
        for (u32 pattern = 0; pattern < branch->pattern_count; ++pattern) {
            if (pattern > 0) {
                if (split_patterns) {
                    sb_append_cstr(&sb, ",\n");
                    format_emit_indent(&sb, indent_level);
                } else {
                    sb_append_cstr(&sb, ", ");
                }
            }
            format_emit_pattern(
                &sb,
                cst,
                lexer,
                cst->pattern_items[branch->pattern_index + pattern],
                true);
        }
    }
    if (branch->binder_symbol_handle != U32_MAX &&
        !(branch->flags & AOBF_ImplicitBinder)) {
        sb_append_cstr(&sb, " as ");
        sb_append_string(&sb, lex_symbol(lexer, branch->binder_symbol_handle));
    }
    if (branch->guard_node_index != U32_MAX) {
        sb_append_cstr(&sb, " on ");
        format_emit_expr(&sb, cst, lexer, branch->guard_node_index, 0);
    }

    return sb_to_string(&sb);
}

// Return the offset of the first token starting at or after offset.
internal usize format_first_token_offset_at_or_after(const Lexer* lexer,
                                                     usize        offset)
{
    u32 low  = 0;
    u32 high = (u32)array_count(lexer->tokens);
    while (low < high) {
        u32 middle = low + (high - low) / 2;
        if (lexer->tokens[middle].offset < offset) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low < array_count(lexer->tokens) ? lexer->tokens[low].offset
                                            : lexer->source.source.count;
}

internal void format_emit_on_branch(StringBuilder*     sb,
                                    const Cst*         cst,
                                    const Lexer*       lexer,
                                    const CstOnBranch* branch,
                                    string             head,
                                    usize              align_width,
                                    u32                return_expr,
                                    u32                indent_level)
{
    format_emit_indent(sb, indent_level + 1);
    sb_append_string(sb, head);
    for (usize pad = head.count; pad < align_width; ++pad) {
        sb_append_char(sb, ' ');
    }
    sb_append_cstr(sb, " => ");
    if (return_expr != U32_MAX) {
        sb_append_cstr(sb, "return ");
        format_emit_expr(sb, cst, lexer, return_expr, 0);
    } else if (!format_emit_bool_on_multiline_if_long_with_prefix(
                   sb,
                   cst,
                   lexer,
                   branch->expr_node_index,
                   format_sb_current_column(sb),
                   indent_level + 1)) {
        format_emit_expr_with_indent(
            sb, cst, lexer, branch->expr_node_index, 0, indent_level + 1);
    }
}

internal bool format_on_branch_wraps(const Cst*         cst,
                                     const Lexer*       lexer,
                                     const CstOnBranch* branch,
                                     string             head,
                                     usize              align_width,
                                     u32                return_expr,
                                     u32                indent_level)
{
    Arena arena = {0};
    arena_init(&arena);
    StringBuilder trial = {0};
    sb_init(&trial, &arena);
    format_emit_on_branch(&trial,
                          cst,
                          lexer,
                          branch,
                          head,
                          align_width,
                          return_expr,
                          indent_level);
    bool wraps = format_string_has_newline(sb_to_string(&trial));
    arena_done(&arena);
    return wraps;
}

// Consecutive alignable branches without a blank line between them share the
// widest head; a lone branch keeps its own width.
internal void format_on_branch_align_widths(const Lexer* lexer,
                                            u32          branch_count,
                                            Array(string) heads,
                                            Array(bool) alignable,
                                            Array(usize) expr_starts,
                                            Array(usize) expr_ends,
                                            Array(usize) widths)
{
    for (u32 i = 0; i < branch_count; ++i) {
        widths[i] = heads[i].count;
    }
    for (u32 i = 0; i < branch_count;) {
        if (!alignable[i]) {
            ++i;
            continue;
        }

        u32   run_start = i;
        u32   run_end   = i + 1;
        usize run_width = heads[i].count;
        while (run_end < branch_count && alignable[run_end] &&
               !format_has_blank_line_between_offsets(lexer->source,
                                                      expr_ends[run_end - 1],
                                                      expr_starts[run_end])) {
            if (heads[run_end].count > run_width) {
                run_width = heads[run_end].count;
            }
            ++run_end;
        }
        if (run_end - run_start > 1) {
            for (u32 branch_index = run_start; branch_index < run_end;
                 ++branch_index) {
                widths[branch_index] = run_width + 1;
            }
        }
        i = run_end;
    }
}

internal void format_emit_on_block_multiline(StringBuilder* sb,
                                             const Cst*     cst,
                                             const Lexer*   lexer,
                                             u32            node_index,
                                             u32            indent_level)
{
    const CstNode*   node = &cst->nodes[node_index];
    const CstOnInfo* on   = &cst->ons[node->b];
    ASSERT(node->kind == CK_On &&
               (on->kind == COK_Value || on->kind == COK_Condition),
           "Expected block-form on expression");

    Arena branch_arena = {0};
    arena_init(&branch_arena);
    Array(string) heads              = NULL;
    Array(bool) branch_alignable     = NULL;
    Array(u32) branch_return_exprs   = NULL;
    Array(usize) branch_align_widths = NULL;
    Array(usize) branch_expr_starts  = NULL;
    Array(usize) branch_expr_ends    = NULL;
    for (u32 i = 0; i < on->branch_count; ++i) {
        const CstOnBranch* branch = &cst->on_branches[on->first_branch + i];
        string             head   = {0};
        if (on->kind == COK_Condition && !(branch->flags & COBF_Else)) {
            head = format_render_expr_to_string(
                &branch_arena, cst, lexer, branch->guard_node_index);
        } else {
            head = format_render_on_branch_head(
                &branch_arena, cst, lexer, branch, indent_level + 1);
        }
        array_push(heads, head);
        array_push(branch_align_widths, head.count);
        const CstNode* expr_node    = &cst->nodes[branch->expr_node_index];
        u32            return_expr  = U32_MAX;
        u32            return_block = format_collapsible_expr_block_index(
            cst, lexer, branch->expr_node_index);
        bool collapsed_return = return_block != U32_MAX &&
                                format_block_single_return_expr(
                                    cst, lexer, return_block, &return_expr);
        array_push(branch_return_exprs, return_expr);
        string rendered_branch = format_render_expr_to_string(
            &branch_arena,
            cst,
            lexer,
            collapsed_return ? return_expr : branch->expr_node_index);
        u32 layout_expr =
            collapsed_return ? return_expr : branch->expr_node_index;
        bool alignable =
            (format_node_is_single_line(cst, lexer, layout_expr) ||
             (format_expr_has_multiline_plex(cst, lexer, layout_expr) &&
              !format_string_has_newline(rendered_branch))) &&
            (expr_node->kind != CK_Block || collapsed_return) &&
            expr_node->kind != CK_For &&
            (expr_node->kind != CK_ExprBlock || collapsed_return) &&
            expr_node->kind != CK_FnBlock && expr_node->kind != CK_FfiBlock &&
            !(expr_node->kind == CK_On &&
              cst->ons[expr_node->b].kind == COK_Bool) &&
            !format_node_renders_multiline_on_expr(cst,
                                                   branch->expr_node_index);
        for (usize j = 0; j < head.count; ++j) {
            if (head.data[j] == '\n') {
                alignable = false;
                break;
            }
        }
        array_push(branch_alignable, alignable);

        array_push(branch_expr_starts,
                   lexer->tokens[expr_node->token_index].offset);

        u32 expr_end_token =
            format_node_end_token_index(cst, lexer, branch->expr_node_index);
        array_push(branch_expr_ends,
                   lex_token_end_offset(lexer, &lexer->tokens[expr_end_token]));
    }
    // A branch that wraps where it is emitted is multiline on the next pass,
    // which never aligns it. Settle that now so formatting is idempotent.
    for (bool settled = false; !settled;) {
        settled = true;
        format_on_branch_align_widths(lexer,
                                      on->branch_count,
                                      heads,
                                      branch_alignable,
                                      branch_expr_starts,
                                      branch_expr_ends,
                                      branch_align_widths);
        for (u32 i = 0; i < on->branch_count; ++i) {
            if (branch_alignable[i] &&
                format_on_branch_wraps(cst,
                                       lexer,
                                       &cst->on_branches[on->first_branch + i],
                                       heads[i],
                                       branch_align_widths[i],
                                       branch_return_exprs[i],
                                       indent_level)) {
                branch_alignable[i] = false;
                settled             = false;
            }
        }
    }

    sb_append_cstr(sb, "on");
    if (on->kind == COK_Value) {
        sb_append_char(sb, ' ');
        format_emit_expr(sb, cst, lexer, node->a, 0);
    }
    sb_append_cstr(sb, " {\n");

    // Comments may precede any branch, follow a branch on its line or precede
    // the closing brace. Comments inside a branch belong to its expression.
    u32 open_token = node->token_index;
    if (on->kind == COK_Value) {
        open_token = format_node_end_token_index(cst, lexer, node->a) + 1;
    }
    while (open_token < array_count(lexer->tokens) &&
           lexer->tokens[open_token].kind != TK_LBrace) {
        ++open_token;
    }
    usize scan_offset =
        open_token < array_count(lexer->tokens)
            ? lex_token_end_offset(lexer, &lexer->tokens[open_token])
            : branch_expr_starts[0];
    u32 comment_index = 0;
    for (u32 i = 0; i < on->branch_count; ++i) {
        if (i > 0 && on->kind == COK_Value &&
            (!branch_alignable[i - 1] || !branch_alignable[i] ||
             format_has_blank_line_between_offsets(lexer->source,
                                                   branch_expr_ends[i - 1],
                                                   branch_expr_starts[i]))) {
            sb_append_char(sb, '\n');
        }
        format_skip_block_comments_before_offset(
            lexer, &comment_index, scan_offset);
        format_emit_block_comments_before_offset(
            sb,
            lexer,
            &comment_index,
            format_first_token_offset_at_or_after(lexer, scan_offset),
            indent_level + 1,
            NULL);
        const CstOnBranch* branch = &cst->on_branches[on->first_branch + i];
        format_emit_on_branch(sb,
                              cst,
                              lexer,
                              branch,
                              heads[i],
                              branch_align_widths[i],
                              branch_return_exprs[i],
                              indent_level);
        format_skip_block_comments_before_offset(
            lexer, &comment_index, branch_expr_ends[i]);
        if (!format_emit_trailing_comment_after_offset(
                sb, lexer, &comment_index, branch_expr_ends[i])) {
            sb_append_char(sb, '\n');
        }
        scan_offset = branch_expr_ends[i];
    }
    u32 close_token = format_node_end_token_index(cst, lexer, node_index);
    if (close_token < array_count(lexer->tokens) &&
        lexer->tokens[close_token].kind == TK_RBrace) {
        format_skip_block_comments_before_offset(
            lexer, &comment_index, scan_offset);
        format_emit_block_comments_before_offset(
            sb,
            lexer,
            &comment_index,
            lexer->tokens[close_token].offset,
            indent_level + 1,
            NULL);
    }
    format_emit_indent(sb, indent_level);
    sb_append_char(sb, '}');

    array_free(heads);
    array_free(branch_alignable);
    array_free(branch_return_exprs);
    array_free(branch_align_widths);
    array_free(branch_expr_starts);
    array_free(branch_expr_ends);
    arena_done(&branch_arena);
}

internal bool format_logical_chain_kind(CstKind kind)
{
    return kind == CK_LogicalAnd || kind == CK_LogicalOr;
}

internal string format_logical_chain_operator(CstKind kind)
{
    return kind == CK_LogicalAnd ? s("&&") : s("||");
}

internal void format_collect_logical_chain(const Cst* cst,
                                           u32        node_index,
                                           CstKind    kind,
                                           Array(u32) * out_parts)
{
    const CstNode* node = &cst->nodes[node_index];
    if (node->kind == kind) {
        format_collect_logical_chain(cst, node->a, kind, out_parts);
        format_collect_logical_chain(cst, node->b, kind, out_parts);
        return;
    }

    array_push(*out_parts, node_index);
}

internal bool format_logical_expr_can_wrap(const Cst* cst, u32 node_index)
{
    const CstNode* node = &cst->nodes[node_index];
    if (format_logical_chain_kind(node->kind)) {
        return true;
    }
    return node->kind == CK_Group && format_logical_expr_can_wrap(cst, node->a);
}

internal void format_emit_logical_expr_multiline(StringBuilder* sb,
                                                 const Cst*     cst,
                                                 const Lexer*   lexer,
                                                 u32            node_index,
                                                 u32 continuation_indent)
{
    const CstNode* node = &cst->nodes[node_index];
    if (node->kind == CK_Group && format_logical_expr_can_wrap(cst, node->a)) {
        sb_append_char(sb, '(');
        format_emit_logical_expr_multiline(
            sb, cst, lexer, node->a, continuation_indent + 1);
        sb_append_char(sb, ')');
        return;
    }
    if (!format_logical_chain_kind(node->kind)) {
        format_emit_expr(sb, cst, lexer, node_index, 0);
        return;
    }

    CstKind chain_kind = node->kind;
    Array(u32) parts   = NULL;
    format_collect_logical_chain(cst, node_index, chain_kind, &parts);

    string op = format_logical_chain_operator(chain_kind);
    for (u32 i = 0; i < array_count(parts); ++i) {
        if (i > 0) {
            format_emit_indent(sb, continuation_indent);
        }
        u32            part_index = parts[i];
        const CstNode* part       = &cst->nodes[part_index];
        if (format_logical_expr_can_wrap(cst, part_index)) {
            u32 nested_indent = continuation_indent;
            if (part->kind != CK_Group && part->kind != chain_kind) {
                nested_indent++;
            }
            format_emit_logical_expr_multiline(
                sb, cst, lexer, part_index, nested_indent);
        } else {
            format_emit_expr(sb, cst, lexer, part_index, 0);
        }
        if (i + 1 < array_count(parts)) {
            sb_append_char(sb, ' ');
            sb_append_string(sb, op);
            sb_append_char(sb, '\n');
        }
    }

    array_free(parts);
}

internal bool format_for_condition_header_has_newline(const Lexer* lexer,
                                                      u32 for_token_index,
                                                      u32 body_token_index)
{
    if (for_token_index >= array_count(lexer->tokens) ||
        body_token_index >= array_count(lexer->tokens)) {
        return false;
    }
    return format_count_newlines_between(
               lexer->source.source,
               lexer->tokens[for_token_index].offset,
               lexer->tokens[body_token_index].offset) > 0;
}

internal void format_emit_for_condition_header(StringBuilder* sb,
                                               const Cst*     cst,
                                               const Lexer*   lexer,
                                               u32 condition_node_index,
                                               u32 for_token_index,
                                               u32 body_token_index,
                                               u32 indent_level)
{
    Arena arena = {0};
    arena_init(&arena);
    StringBuilder flat = {0};
    sb_init(&flat, &arena);
    format_emit_expr(&flat, cst, lexer, condition_node_index, 0);

    bool wrap = format_logical_expr_can_wrap(cst, condition_node_index) &&
                (format_for_condition_header_has_newline(
                     lexer, for_token_index, body_token_index) ||
                 format_sb_current_column(sb) + 1 + flat.size + 2 >
                     FORMAT_CONTROL_HEADER_WRAP_WIDTH);
    sb_append_char(sb, ' ');
    if (wrap) {
        format_emit_logical_expr_multiline(
            sb, cst, lexer, condition_node_index, indent_level + 1);
    } else {
        sb_append_string(sb, sb_to_string(&flat));
    }
    arena_done(&arena);
}

internal void format_emit_bool_on_condition_multiline(StringBuilder* sb,
                                                      const Cst*     cst,
                                                      const Lexer*   lexer,
                                                      u32 condition_node_index,
                                                      u32 indent_level)
{
    const CstNode* condition = &cst->nodes[condition_node_index];
    if (!format_logical_chain_kind(condition->kind)) {
        format_emit_expr_with_indent(
            sb, cst, lexer, condition_node_index, 0, indent_level);
        return;
    }

    CstKind chain_kind = condition->kind;
    Array(u32) parts   = NULL;
    format_collect_logical_chain(cst, condition_node_index, chain_kind, &parts);

    string op = format_logical_chain_operator(chain_kind);
    for (u32 i = 0; i < array_count(parts); ++i) {
        if (i > 0) {
            format_emit_indent(sb, indent_level + 1);
        }
        format_emit_expr_with_indent(
            sb, cst, lexer, parts[i], 0, indent_level + (i > 0 ? 1 : 0));
        if (i + 1 < array_count(parts)) {
            sb_append_char(sb, ' ');
            sb_append_string(sb, op);
            sb_append_char(sb, '\n');
        }
    }
    array_free(parts);
}

internal void format_emit_bool_on_multiline_prefixed(StringBuilder* sb,
                                                     const Cst*     cst,
                                                     const Lexer*   lexer,
                                                     u32            node_index,
                                                     u32  indent_level,
                                                     bool is_else,
                                                     bool split_branches)
{
    const CstNode*   node = &cst->nodes[node_index];
    const CstOnInfo* on   = &cst->ons[node->b];
    ASSERT(node->kind == CK_On && on->kind == COK_Bool,
           "Expected bool on expression");
    if (on->shorthand) {
        if (is_else) {
            sb_append_cstr(sb, "else ");
        }
        format_emit_expr_with_indent(
            sb, cst, lexer, node_index, 0, indent_level);
        return;
    }

    if (is_else) {
        sb_append_cstr(sb, "else ");
    }
    sb_append_cstr(sb, "on ");
    format_emit_bool_on_condition_multiline(
        sb, cst, lexer, node->a, indent_level);

    const CstOnBranch* true_branch = &cst->on_branches[on->first_branch];
    if (split_branches) {
        sb_append_char(sb, '\n');
        format_emit_indent(sb, indent_level + 1);
        sb_append_cstr(sb, "=>   ");
    } else {
        sb_append_cstr(sb, " => ");
    }
    if (true_branch->binder_symbol_handle != U32_MAX) {
        sb_append_char(sb, '[');
        sb_append_string(sb,
                         lex_symbol(lexer, true_branch->binder_symbol_handle));
        sb_append_cstr(sb, "] ");
    }
    u32 true_block = format_collapsible_expr_block_index(
        cst, lexer, true_branch->expr_node_index);
    u32 true_return_expr = U32_MAX;
    if (true_block != U32_MAX &&
        format_block_single_return_expr(
            cst, lexer, true_block, &true_return_expr)) {
        sb_append_cstr(sb, "return ");
        format_emit_expr(sb, cst, lexer, true_return_expr, 0);
    } else if (cst->nodes[true_branch->expr_node_index].kind == CK_Block) {
        sb_append_cstr(sb, "{\n");
        format_emit_block_contents(sb,
                                   cst,
                                   lexer,
                                   true_branch->expr_node_index,
                                   indent_level + (split_branches ? 2 : 1));
        format_emit_indent(sb, indent_level + (split_branches ? 1 : 0));
        sb_append_char(sb, '}');
    } else {
        format_emit_expr_with_indent(sb,
                                     cst,
                                     lexer,
                                     true_branch->expr_node_index,
                                     0,
                                     indent_level + (split_branches ? 1 : 0));
    }

    if (on->branch_count > 1) {
        const CstOnBranch* else_branch =
            &cst->on_branches[on->first_branch + 1];
        bool else_is_bool_on =
            cst->nodes[else_branch->expr_node_index].kind == CK_On &&
            cst->ons[cst->nodes[else_branch->expr_node_index].b].kind ==
                COK_Bool;
        if (split_branches || else_is_bool_on) {
            sb_append_char(sb, '\n');
            format_emit_indent(sb, indent_level + 1);
        } else if (cst->nodes[true_branch->expr_node_index].kind == CK_Block ||
                   cst->nodes[true_branch->expr_node_index].kind ==
                       CK_ExprBlock) {
            sb_append_char(sb, ' ');
        } else {
            sb_append_char(sb, '\n');
            format_emit_indent(sb, indent_level + 1);
        }
        if (else_is_bool_on) {
            format_emit_bool_on_multiline_prefixed(sb,
                                                   cst,
                                                   lexer,
                                                   else_branch->expr_node_index,
                                                   indent_level,
                                                   true,
                                                   split_branches);
        } else {
            sb_append_cstr(sb, "else ");
            if (else_branch->binder_symbol_handle != U32_MAX) {
                sb_append_char(sb, '[');
                sb_append_string(
                    sb, lex_symbol(lexer, else_branch->binder_symbol_handle));
                sb_append_cstr(sb, "] ");
            }
            u32 else_block = format_collapsible_expr_block_index(
                cst, lexer, else_branch->expr_node_index);
            u32 else_return_expr = U32_MAX;
            if (else_block != U32_MAX &&
                format_block_single_return_expr(
                    cst, lexer, else_block, &else_return_expr)) {
                sb_append_cstr(sb, "return ");
                format_emit_expr(sb, cst, lexer, else_return_expr, 0);
            } else if (cst->nodes[else_branch->expr_node_index].kind ==
                       CK_Block) {
                sb_append_cstr(sb, "{\n");
                format_emit_block_contents(sb,
                                           cst,
                                           lexer,
                                           else_branch->expr_node_index,
                                           indent_level +
                                               (split_branches ? 2 : 1));
                format_emit_indent(sb, indent_level + (split_branches ? 1 : 0));
                sb_append_char(sb, '}');
            } else {
                format_emit_expr_with_indent(sb,
                                             cst,
                                             lexer,
                                             else_branch->expr_node_index,
                                             0,
                                             indent_level +
                                                 (split_branches ? 1 : 0));
            }
        }
    }
}

internal void format_emit_bool_on_multiline(StringBuilder* sb,
                                            const Cst*     cst,
                                            const Lexer*   lexer,
                                            u32            node_index,
                                            u32            indent_level)
{
    format_emit_bool_on_multiline_prefixed(
        sb, cst, lexer, node_index, indent_level, false, false);
}

internal bool
format_emit_bool_on_multiline_if_long_with_prefix(StringBuilder* sb,
                                                  const Cst*     cst,
                                                  const Lexer*   lexer,
                                                  u32            node_index,
                                                  usize          prefix_width,
                                                  u32            indent_level)
{
    const CstNode* node = &cst->nodes[node_index];
    if (node->kind != CK_On || cst->ons[node->b].kind != COK_Bool) {
        return false;
    }

    Arena arena = {0};
    arena_init(&arena);
    string single =
        format_render_expr_to_string(&arena, cst, lexer, node_index);
    bool has_newline = format_string_has_newline(single);
    bool wrap = has_newline || prefix_width + single.count > FORMAT_WRAP_WIDTH;
    arena_done(&arena);

    if (!wrap) {
        return false;
    }

    const CstOnInfo* on = &cst->ons[node->b];
    if (has_newline || on->branch_count < 2) {
        format_emit_bool_on_multiline(sb, cst, lexer, node_index, indent_level);
    } else {
        format_emit_bool_on_multiline_prefixed(
            sb, cst, lexer, node_index, indent_level, false, true);
    }
    return true;
}

internal bool format_emit_bool_on_multiline_if_long(StringBuilder* sb,
                                                    const Cst*     cst,
                                                    const Lexer*   lexer,
                                                    u32            node_index,
                                                    u32            indent_level)
{
    return format_emit_bool_on_multiline_if_long_with_prefix(
        sb, cst, lexer, node_index, (usize)indent_level * 4, indent_level);
}

internal void format_emit_variable_payload(StringBuilder* sb,
                                           const Cst*     cst,
                                           const Lexer*   lexer,
                                           u32            node_index,
                                           u32            indent_level);
internal void format_emit_fn_signature(StringBuilder* sb,
                                       const Cst*     cst,
                                       const Lexer*   lexer,
                                       u32            signature_index,
                                       bool           include_return_type);
internal void format_emit_block_contents(StringBuilder* sb,
                                         const Cst*     cst,
                                         const Lexer*   lexer,
                                         u32            block_node_index,
                                         u32            indent_level);
internal void format_emit_block_statement(StringBuilder* sb,
                                          const Cst*     cst,
                                          const Lexer*   lexer,
                                          u32            node_index,
                                          u32            indent_level);
internal u32  format_node_end_token_index(const Cst*   cst,
                                          const Lexer* lexer,
                                          u32          node_index);
internal bool format_has_blank_line_between_offsets(NerdSource source,
                                                    usize      previous_end,
                                                    usize      current_start);

typedef struct {
    const Cst*   cst;
    const Lexer* lexer;
} FormatSyntaxContext;

internal void format_emit_indent(StringBuilder* sb, u32 indent_level)
{
    for (u32 i = 0; i < indent_level; ++i) {
        sb_append_cstr(sb, "    ");
    }
}

internal void format_emit_line_comment(StringBuilder* sb,
                                       u32            indent_level,
                                       string         comment_text)
{
    format_emit_indent(sb, indent_level);
    sb_append_cstr(sb, "--");
    sb_append_string(sb, comment_text);
    sb_append_char(sb, '\n');
}

internal void format_emit_spaces(StringBuilder* sb, usize count)
{
    for (usize i = 0; i < count; ++i) {
        sb_append_char(sb, ' ');
    }
}

internal usize format_sb_current_column(const StringBuilder* sb)
{
    usize column = 0;
    for (usize i = sb->size; i > 0; --i) {
        if (sb->data[i - 1] == '\n') {
            break;
        }
        ++column;
    }
    return column;
}

internal usize format_sb_current_line_indent(const StringBuilder* sb)
{
    usize line_start = 0;
    for (usize i = sb->size; i > 0; --i) {
        if (sb->data[i - 1] == '\n') {
            line_start = i;
            break;
        }
    }

    usize indent = 0;
    for (usize i = line_start; i < sb->size; ++i) {
        if (sb->data[i] != ' ') {
            break;
        }
        ++indent;
    }
    return indent;
}

internal void
format_trim_trailing_space_after_multiline_close(StringBuilder* sb, char close)
{
    usize cursor = sb->size;
    while (cursor > 0 &&
           (sb->data[cursor - 1] == ' ' || sb->data[cursor - 1] == '\n')) {
        cursor--;
    }
    if (cursor < sb->size && cursor > 0 && sb->data[cursor - 1] == close) {
        sb->size           = cursor;
        sb->data[sb->size] = '\0';
    }
}

internal bool format_string_has_newline(string text)
{
    for (usize i = 0; i < text.count; ++i) {
        if (text.data[i] == '\n' || text.data[i] == '\r') {
            return true;
        }
    }
    return false;
}

internal bool format_node_kind_is_type_syntax(CstKind kind)
{
    switch (kind) {
    case CK_TypeNever:
    case CK_TypeFn:
    case CK_TypeApply:
    case CK_TypeTuple:
    case CK_TypeArray:
    case CK_TypeSlice:
    case CK_TypeDynamicArray:
    case CK_TypePointer:
    case CK_TypePlex:
    case CK_TypeEnum:
        return true;
    default:
        return false;
    }
}

internal bool format_string_should_use_triple_literal(string text)
{
    // The physical newline before a closing delimiter is part of the value.
    // Converting an unterminated last line would silently append a byte.
    if (text.count == 0 || text.data[text.count - 1] != '\n') {
        return false;
    }
    bool has_newline = false;
    bool has_content = false;
    for (usize i = 0; i < text.count; ++i) {
        // Physical triple-quoted lines normalise CRLF. Keep carriage returns
        // escaped in ordinary literals so formatting preserves terminal bytes.
        if (text.data[i] == '\r') {
            return false;
        }
        if (text.data[i] == '\n') {
            has_newline = true;
        } else {
            has_content = true;
        }
    }
    return has_newline && has_content;
}

internal int format_string_compare(string a, string b)
{
    usize count = a.count < b.count ? a.count : b.count;
    int   cmp   = memcmp(a.data, b.data, count);
    if (cmp != 0) {
        return cmp;
    }
    if (a.count < b.count) {
        return -1;
    }
    if (a.count > b.count) {
        return 1;
    }
    return 0;
}

internal usize format_find_string_split(string text, usize start, usize max_end)
{
    usize best = U32_MAX;
    for (usize i = start; i < max_end && i < text.count; ++i) {
        if (text.data[i] == ' ') {
            best = i + 1;
        }
    }
    if (best != U32_MAX && best > start) {
        return best;
    }
    usize end = max_end < text.count ? max_end : text.count;
    // Widths are measured in bytes. Keep every UTF-8 sequence in one literal
    // rather than inserting quotes between its leading and continuation bytes.
    while (end > start && end < text.count &&
           ((u8)text.data[end] & 0xc0) == 0x80) {
        --end;
    }
    // A narrow remaining column must still emit a complete character and make
    // progress, even when that character exceeds the available byte width.
    if (end == start && end < text.count) {
        ++end;
        while (end < text.count && ((u8)text.data[end] & 0xc0) == 0x80) {
            ++end;
        }
    }
    return end;
}

internal void
format_emit_string_literal(StringBuilder* sb, string text, bool is_c_string)
{
    if (!is_c_string && format_string_should_use_triple_literal(text)) {
        format_emit_triple_string_literal(sb, text);
        return;
    }

    usize column          = format_sb_current_column(sb);
    usize available_width = column < FORMAT_WRAP_WIDTH
                                ? FORMAT_WRAP_WIDTH - column
                                : FORMAT_WRAP_WIDTH;
    if (text.count == 0 || g_format_suppress_string_wrap || is_c_string ||
        text.count + 2 <= available_width || format_string_has_newline(text)) {
        if (is_c_string) {
            sb_append_char(sb, 'c');
        }
        sb_append_char(sb, '"');
        format_emit_string_text(sb, text);
        sb_append_char(sb, '"');
        return;
    }

    usize start = 0;
    while (start < text.count) {
        column          = format_sb_current_column(sb);
        available_width = column < FORMAT_WRAP_WIDTH
                              ? FORMAT_WRAP_WIDTH - column
                              : FORMAT_WRAP_WIDTH;
        usize segment_size =
            available_width > 2 ? available_width - 2 : FORMAT_WRAP_WIDTH - 2;
        usize end = start + segment_size;
        if (end > text.count) {
            end = text.count;
        } else {
            end = format_find_string_split(text, start, end);
        }

        if (start > 0) {
            sb_append_char(sb, '+');
        }
        sb_append_char(sb, '"');
        string fragment = string_from(text.data + start, end - start);
        // +"..." continues using interpolation syntax, even after a plain
        // literal. Keep literal braces from becoming expressions when wrapped.
        if (start > 0) {
            format_emit_interpolated_string_text(sb, fragment);
        } else {
            format_emit_string_text(sb, fragment);
        }
        sb_append_char(sb, '"');

        start = end;
        if (start < text.count) {
            sb_append_char(sb, '\n');
            format_emit_indent(sb, g_format_expr_indent_level + 1);
        }
    }
}

internal bool format_collect_plain_string_concat(StringBuilder* sb,
                                                 const Cst*     cst,
                                                 const Lexer*   lexer,
                                                 u32            node_index)
{
    const CstNode* node = &cst->nodes[node_index];
    if (node->kind == CK_StringLiteral) {
        if (lexer->tokens[node->token_index].kind == TK_CString) {
            return false;
        }
        sb_append_string(sb, lexer->strings[node->a]);
        return true;
    }
    if (node->kind == CK_InterpolatedString) {
        for (u32 i = node->a; i < node->b; ++i) {
            const CstNode* part = &cst->nodes[i];
            if (part->kind != CK_StringLiteral) {
                return false;
            }
            sb_append_string(sb, lexer->strings[part->a]);
        }
        return true;
    }
    if (node->kind != CK_StringConcat) {
        return false;
    }
    return format_collect_plain_string_concat(sb, cst, lexer, node->a) &&
           format_collect_plain_string_concat(sb, cst, lexer, node->b);
}

internal bool format_string_concat_token_starts_on_new_line(const Lexer* lexer,
                                                            u32 token_index)
{
    if (lexer == NULL || token_index == 0 ||
        token_index >= array_count(lexer->tokens)) {
        return false;
    }
    usize previous_end =
        lex_token_end_offset(lexer, &lexer->tokens[token_index - 1]);
    usize current_start = lexer->tokens[token_index].offset;
    return format_count_newlines_between(
               lexer->source.source, previous_end, current_start) > 0;
}

internal bool format_string_concat_has_source_line_break(const Cst*   cst,
                                                         const Lexer* lexer,
                                                         u32 node_index)
{
    const CstNode* node = &cst->nodes[node_index];
    if (node->kind != CK_StringConcat) {
        return false;
    }
    return format_string_concat_token_starts_on_new_line(lexer,
                                                         node->token_index) ||
           format_string_concat_has_source_line_break(cst, lexer, node->a) ||
           format_string_concat_has_source_line_break(cst, lexer, node->b);
}

internal void format_emit_source_multiline_string_concat(StringBuilder* sb,
                                                         const Cst*     cst,
                                                         const Lexer*   lexer,
                                                         u32 node_index)
{
    const CstNode* node = &cst->nodes[node_index];
    if (node->kind != CK_StringConcat) {
        format_emit_expr(
            sb, cst, lexer, node_index, format_expr_precedence(node));
        return;
    }

    format_emit_source_multiline_string_concat(sb, cst, lexer, node->a);
    if (format_string_concat_token_starts_on_new_line(lexer,
                                                      node->token_index)) {
        sb_append_char(sb, '\n');
        format_emit_indent(sb, g_format_expr_indent_level + 1);
    } else {
        sb_append_char(sb, ' ');
    }
    format_emit_source_multiline_string_concat(sb, cst, lexer, node->b);
}

internal bool format_node_is_string_continuation_operand(const Cst*   cst,
                                                         const Lexer* lexer,
                                                         u32 node_index)
{
    const CstNode* node = &cst->nodes[node_index];
    switch (node->kind) {
    case CK_StringLiteral:
        return lexer->tokens[node->token_index].kind != TK_CString;
    case CK_StringConcat:
        return format_node_is_string_continuation_operand(
                   cst, lexer, node->a) &&
               format_node_is_string_continuation_operand(cst, lexer, node->b);
    case CK_InterpolatedString:
        return lexer->tokens[node->token_index].kind !=
               TK_StringContinuationStart;
    default:
        return false;
    }
}

internal bool format_node_is_plain_string_continuation_rhs(const Cst*   cst,
                                                           const Lexer* lexer,
                                                           u32 node_index)
{
    const CstNode* node = &cst->nodes[node_index];
    if (node->kind == CK_StringLiteral) {
        return lexer->tokens[node->token_index].kind != TK_CString;
    }
    return node->kind == CK_StringConcat &&
           format_node_is_plain_string_continuation_rhs(cst, lexer, node->a) &&
           format_node_is_plain_string_continuation_rhs(cst, lexer, node->b);
}

internal bool format_node_is_block_form_on(const Cst* cst, u32 node_index)
{
    const CstNode* node = &cst->nodes[node_index];
    return node->kind == CK_On && cst->ons[node->b].kind != COK_Bool;
}

internal bool format_node_renders_multiline_on_expr(const Cst* cst,
                                                    u32        node_index)
{
    const CstNode* node = &cst->nodes[node_index];
    if (format_node_is_block_form_on(cst, node_index)) {
        return true;
    }
    return node->kind == CK_ReturnExpr && node->a != U32_MAX &&
           format_node_is_block_form_on(cst, node->a);
}

typedef struct {
    u32    node_index;
    u32    value_node_index;
    string symbol;
    string type;
    string op;
    string value;
    bool   is_bind;
    bool   is_assignment;
    bool   has_value;
    bool   is_public;
    bool   uses_standard_single_line;
} FormatAlignedStatement;

internal bool format_node_is_function_value(const Cst* cst, u32 node_index)
{
    const CstNode* node = &cst->nodes[node_index];
    if (node->kind == CK_AnnotatedValue) {
        node = &cst->nodes[node->b];
    }
    return node->kind == CK_FnExpr || node->kind == CK_FnBlock;
}

internal bool format_node_is_value_constant_payload(const CstNode* node)
{
    return node->kind != CK_FnExpr && node->kind != CK_FnBlock &&
           node->kind != CK_FfiDef && node->kind != CK_FfiBlock &&
           node->kind != CK_ModRef && node->kind != CK_For &&
           node->kind != CK_ExprBlock && node->kind != CK_TypePlex &&
           node->kind != CK_TypeEnum && node->kind != CK_Trait;
}

internal string format_assignment_operator(const Lexer*   lexer,
                                           const CstNode* stmt)
{
    u32 op_index = stmt->token_index;
    if (op_index >= array_count(lexer->tokens)) {
        return s("=");
    }

    TokenKind kind = lexer->tokens[op_index].kind;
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
        break;
    default:
        op_index = stmt->token_index + 1;
        if (op_index >= array_count(lexer->tokens)) {
            return s("=");
        }
        kind = lexer->tokens[op_index].kind;
        break;
    }

    switch (kind) {
    case TK_PlusEqual:
        return s("+=");
    case TK_MinusEqual:
        return s("-=");
    case TK_StarEqual:
        return s("*=");
    case TK_SlashEqual:
        return s("/=");
    case TK_PercentEqual:
        return s("%=");
    case TK_AmpEqual:
        return s("&=");
    case TK_TildeEqual:
        return s("~=");
    case TK_PipeEqual:
        return s("|=");
    case TK_ShiftLeftEqual:
        return s("<<=");
    case TK_ShiftRightEqual:
        return s(">>=");
    case TK_AmpAmpEqual:
        return s("&&=");
    case TK_PipePipeEqual:
        return s("||=");
    default:
        return s("=");
    }
}

internal bool format_statement_is_function_binding(const Cst* cst,
                                                   u32        node_index)
{
    const CstNode* node = &cst->nodes[node_index];
    return node->kind == CK_Bind && format_node_is_function_value(cst, node->b);
}

internal u32 format_find_matching_close_token_index(const Lexer* lexer,
                                                    u32          open_index,
                                                    TokenKind    open_kind,
                                                    TokenKind    close_kind)
{
    u32 depth = 0;
    for (u32 i = open_index; i < array_count(lexer->tokens); ++i) {
        TokenKind kind = lexer->tokens[i].kind;
        if (kind == open_kind) {
            depth++;
        } else if (kind == close_kind) {
            if (depth == 0) {
                return i;
            }
            depth--;
            if (depth == 0) {
                return i;
            }
        }
    }

    return open_index;
}

internal bool format_array_literal_has_protected_region(const Lexer*   lexer,
                                                        const CstNode* node)
{
    if (node->kind != CK_Array ||
        node->token_index >= array_count(lexer->tokens)) {
        return false;
    }

    u32 close_index = format_find_matching_close_token_index(
        lexer, node->token_index, TK_LBracket, TK_RBracket);
    if (close_index == node->token_index ||
        close_index >= array_count(lexer->tokens)) {
        return false;
    }

    const Token* open_token  = &lexer->tokens[node->token_index];
    const Token* close_token = &lexer->tokens[close_index];
    bool         saw_start   = false;
    for (u32 i = 0; i < array_count(lexer->comments); ++i) {
        LexerComment comment = lexer->comments[i];
        if (comment.offset <= open_token->offset ||
            comment.offset >= close_token->offset) {
            continue;
        }

        if (format_comment_body_is_region_start(comment.text)) {
            saw_start = true;
            continue;
        }
        if (saw_start && format_comment_body_is_region_end(comment.text)) {
            return true;
        }
    }

    return false;
}

internal u32 format_fn_signature_end_token_index(const Cst*   cst,
                                                 const Lexer* lexer,
                                                 u32          fn_token_index,
                                                 u32          signature_index)
{
    const CstFnSignature* signature   = &cst->fn_signatures[signature_index];
    u32                   paren_index = U32_MAX;

    for (u32 i = fn_token_index; i < array_count(lexer->tokens); ++i) {
        if (lexer->tokens[i].kind == TK_LParen) {
            paren_index = i;
            break;
        }
    }

    if (paren_index == U32_MAX) {
        return 0;
    }

    u32 close_index = format_find_matching_close_token_index(
        lexer, paren_index, TK_LParen, TK_RParen);
    if (signature->constraint_count > 0) {
        const CstWhereConstraint* constraint =
            &cst->where_constraints[signature->first_constraint +
                                    signature->constraint_count - 1];
        return format_node_end_token_index(
            cst, lexer, constraint->trait_type_node_index);
    }

    if (signature->return_type_node_index == U32_MAX) {
        return close_index;
    }

    return format_node_end_token_index(
        cst, lexer, signature->return_type_node_index);
}

internal u32 format_find_interpolated_string_end_token_index(const Lexer* lexer,
                                                             u32 token_index)
{
    for (u32 i = token_index + 1; i < array_count(lexer->tokens); ++i) {
        if (lexer->tokens[i].kind == TK_InterpolatedStringEnd) {
            return i;
        }
    }

    return token_index;
}

internal u32 format_find_matching_close_after_token(const Lexer* lexer,
                                                    u32          token_index,
                                                    TokenKind    open_kind,
                                                    TokenKind    close_kind)
{
    for (u32 i = token_index; i < array_count(lexer->tokens); ++i) {
        if (lexer->tokens[i].kind == open_kind) {
            return format_find_matching_close_token_index(
                lexer, i, open_kind, close_kind);
        }
    }
    return token_index;
}

internal u32 format_node_end_token_index(const Cst*   cst,
                                         const Lexer* lexer,
                                         u32          node_index)
{
    const CstNode* node = &cst->nodes[node_index];
    if (node->kind == CK_Build) {
        return node->b - 1;
    }

    switch (node->kind) {
    case CK_IntegerLiteral:
    case CK_FloatLiteral:
    case CK_StringLiteral:
    case CK_BoolLiteral:
    case CK_NilLiteral:
    case CK_SymbolRef:
    case CK_TypeNever:
        return node->token_index;
    case CK_MacroRef:
        return node->token_index + 1;
    case CK_InterpolatedString:
        return format_find_interpolated_string_end_token_index(
            lexer, node->token_index);
    case CK_Group:
    case CK_Tuple:
    case CK_TypeTuple:
        return format_find_matching_close_token_index(
            lexer, node->token_index, TK_LParen, TK_RParen);
    case CK_Plex:
    case CK_PlexUpdate:
    case CK_TypePlex:
    case CK_TypeEnum:
    case CK_Trait:
        {
            u32 close = format_find_matching_close_after_token(
                lexer, node->token_index, TK_LBrace, TK_RBrace);
            if (close + 1 < array_count(lexer->tokens) &&
                (lexer->tokens[close + 1].kind == TK_Bang ||
                 lexer->tokens[close + 1].kind == TK_Question)) {
                return close + 1;
            }
            return close;
        }
    case CK_TypeApply:
        return format_find_matching_close_token_index(
            lexer, node->token_index, TK_LBracket, TK_RBracket);
    case CK_ErrorInject:
    case CK_Propagate:
        return node->token_index;
    case CK_TupleField:
    case CK_Field:
        return node->token_index;
    case CK_IntegerNegate:
    case CK_LogicalNot:
    case CK_BitwiseNot:
    case CK_AddressOf:
    case CK_Deref:
    case CK_TypePointer:
    case CK_TypeSlice:
    case CK_Statement:
    case CK_Use:
        return format_node_end_token_index(cst, lexer, node->a);
    case CK_TypeArray:
        return format_node_end_token_index(cst, lexer, node->b);
    case CK_TypeDynamicArray:
        return node->b == U32_MAX
                   ? node->token_index
                   : format_node_end_token_index(cst, lexer, node->b);
    case CK_Defer:
    case CK_Assert:
        if (node->kind == CK_Defer) {
            return format_node_end_token_index(cst, lexer, node->a);
        }
        return node->b == U32_MAX
                   ? format_node_end_token_index(cst, lexer, node->a)
                   : format_node_end_token_index(cst, lexer, node->b);
    case CK_Return:
    case CK_ReturnExpr:
        return node->a == U32_MAX
                   ? node->token_index
                   : format_node_end_token_index(cst, lexer, node->a);
    case CK_Break:
    case CK_BreakExpr:
        if (node->a != U32_MAX) {
            return format_node_end_token_index(cst, lexer, node->a);
        }
        return node->b == U32_MAX ? node->token_index : node->token_index + 2;
    case CK_BreakOn:
        return format_node_end_token_index(cst, lexer, cst->nodes[node->b].a);
    case CK_Continue:
    case CK_ContinueExpr:
        return node->b == U32_MAX ? node->token_index : node->token_index + 2;
    case CK_For:
        return format_node_end_token_index(cst, lexer, node->b);
    case CK_IntegerPlus:
    case CK_IntegerMinus:
    case CK_IntegerMultiply:
    case CK_IntegerDivide:
    case CK_IntegerModulo:
    case CK_BitwiseAnd:
    case CK_BitwiseXor:
    case CK_BitwiseOr:
    case CK_ShiftLeft:
    case CK_ShiftRight:
    case CK_StringConcat:
    case CK_RangeExclusive:
    case CK_RangeInclusive:
    case CK_InRange:
    case CK_AnnotatedValue:
    case CK_Fallback:
    case CK_Bind:
    case CK_Variable:
    case CK_DestructureBind:
    case CK_DestructureVariable:
    case CK_DestructureAssign:
    case CK_Assign:
        return format_node_end_token_index(cst, lexer, node->b);
    case CK_Call:
    case CK_Array:
    case CK_Slice:
    case CK_Index:
        return format_find_matching_close_token_index(
            lexer,
            node->token_index,
            node->kind == CK_Call ? TK_LParen : TK_LBracket,
            node->kind == CK_Call ? TK_RParen : TK_RBracket);
    case CK_Cast:
        for (u32 i = node->token_index + 1; i < array_count(lexer->tokens);
             ++i) {
            if (lexer->tokens[i].kind == TK_LParen) {
                return format_find_matching_close_token_index(
                    lexer, i, TK_LParen, TK_RParen);
            }
        }
        return node->token_index;
    case CK_On:
        {
            const CstOnInfo* on = &cst->ons[node->b];
            if (on->kind == COK_Bool) {
                u32                branch_offset = on->branch_count > 1 ? 1 : 0;
                const CstOnBranch* last_branch =
                    &cst->on_branches[on->first_branch + branch_offset];
                return format_node_end_token_index(
                    cst, lexer, last_branch->expr_node_index);
            }

            if (on->kind == COK_Condition) {
                for (u32 i = node->token_index + 1;
                     i < array_count(lexer->tokens);
                     ++i) {
                    if (lexer->tokens[i].kind == TK_LBrace) {
                        return format_find_matching_close_token_index(
                            lexer, i, TK_LBrace, TK_RBrace);
                    }
                }
                const CstOnBranch* last_branch =
                    &cst->on_branches[on->first_branch + on->branch_count - 1];
                return format_node_end_token_index(
                    cst, lexer, last_branch->expr_node_index);
            }

            u32 scrutinee_end =
                format_node_end_token_index(cst, lexer, node->a);
            for (u32 i = scrutinee_end + 1; i < array_count(lexer->tokens);
                 ++i) {
                if (lexer->tokens[i].kind == TK_LBrace) {
                    return format_find_matching_close_token_index(
                        lexer, i, TK_LBrace, TK_RBrace);
                }
            }

            const CstOnBranch* last_branch =
                &cst->on_branches[on->first_branch + on->branch_count - 1];
            return format_node_end_token_index(
                cst, lexer, last_branch->expr_node_index);
        }
    case CK_TypeFn:
        return format_fn_signature_end_token_index(
            cst, lexer, node->token_index, node->a);
    case CK_FnExpr:
        return format_node_end_token_index(cst, lexer, node->b);
    case CK_FnBlock:
        return format_node_end_token_index(cst, lexer, node->b);
    case CK_FfiDef:
        return format_fn_signature_end_token_index(
            cst,
            lexer,
            node->token_index,
            cst->ffi_infos[node->a].signature_index);
    case CK_FfiBlock:
        return format_find_matching_close_token_index(
            lexer, node->token_index, TK_LBrace, TK_RBrace);
    case CK_ModRef:
        {
            const CstModulePath* path = &cst->module_paths[node->a];
            u32                  keyword_width =
                lexer->tokens[node->token_index].kind == TK_use ? 1 : 0;
            return node->token_index + keyword_width + path->symbol_count * 2 -
                   2;
        }
    case CK_ExprBlock:
        return format_node_end_token_index(cst, lexer, node->a);
    case CK_Impl:
        {
            const CstImplInfo* impl = &cst->impls[node->a];
            return format_node_end_token_index(
                cst, lexer, impl->body_node_index);
        }
    case CK_TopOn:
        {
            const CstTopOnInfo* top_on = &cst->top_ons[node->a];
            return top_on->is_assert ? node->token_index + 2
                                     : format_node_end_token_index(
                                           cst, lexer, top_on->body_node_index);
        }
    case CK_Test:
        return format_node_end_token_index(cst, lexer, node->b);
    case CK_Block:
        return format_find_matching_close_token_index(
            lexer, node->token_index, TK_LBrace, TK_RBrace);
    case CK_ZeroInit:
        return format_node_end_token_index(cst, lexer, node->a);
    case CK_Undefined:
        return node->token_index;
    default:
        return node->token_index;
    }
}

internal FormatSyntaxContext format_syntax_context(const Cst*   cst,
                                                   const Lexer* lexer)
{
    return (FormatSyntaxContext){
        .cst   = cst,
        .lexer = lexer,
    };
}

internal u32 format_syntax_node_start_token(const FormatSyntaxContext* context,
                                            u32 node_index)
{
    return context->cst->nodes[node_index].token_index;
}

internal bool format_emit_original_node_source(StringBuilder* sb,
                                               const Cst*     cst,
                                               const Lexer*   lexer,
                                               const CstNode* node)
{
    u32 node_index      = (u32)(node - cst->nodes);
    u32 end_token_index = format_node_end_token_index(cst, lexer, node_index);
    if (node->token_index >= array_count(lexer->tokens) ||
        end_token_index >= array_count(lexer->tokens)) {
        return false;
    }

    usize start = lexer->tokens[node->token_index].offset;
    usize end   = lex_token_end_offset(lexer, &lexer->tokens[end_token_index]);
    if (start > lexer->source.source.count) {
        return false;
    }
    if (end > lexer->source.source.count) {
        end = lexer->source.source.count;
    }
    if (end < start) {
        return false;
    }

    sb_append_string(
        sb, string_from(lexer->source.source.data + start, end - start));
    for (u32 i = 0; i < array_count(lexer->comments); ++i) {
        LexerComment comment = lexer->comments[i];
        if (comment.offset >= start && comment.end_offset <= end) {
            format_mark_comment_index_emitted(i);
        }
    }
    return true;
}

internal u32 format_syntax_node_end_token(const FormatSyntaxContext* context,
                                          u32                        node_index)
{
    return format_node_end_token_index(
        context->cst, context->lexer, node_index);
}

internal usize format_syntax_node_start_offset(
    const FormatSyntaxContext* context, u32 node_index)
{
    u32 token_index = format_syntax_node_start_token(context, node_index);
    return context->lexer->tokens[token_index].offset;
}

internal usize format_syntax_node_end_offset(const FormatSyntaxContext* context,
                                             u32 node_index)
{
    u32 token_index = format_syntax_node_end_token(context, node_index);
    return lex_token_end_offset(context->lexer,
                                &context->lexer->tokens[token_index]);
}

internal bool
format_syntax_has_blank_line_between_nodes(const FormatSyntaxContext* context,
                                           u32 previous_node_index,
                                           u32 current_node_index)
{
    u32 previous_end_token =
        format_syntax_node_end_token(context, previous_node_index);
    u32 current_start_token =
        format_syntax_node_start_token(context, current_node_index);
    if (format_trivia_has_blank_line_between_tokens(
            g_format_trivia, previous_end_token, current_start_token)) {
        return true;
    }

    return format_has_blank_line_between_offsets(
        context->lexer->source,
        lex_token_end_offset(context->lexer,
                             &context->lexer->tokens[previous_end_token]),
        context->lexer->tokens[current_start_token].offset);
}

internal bool format_has_comment_between_offsets(const Lexer* lexer,
                                                 usize        previous_end,
                                                 usize        current_start)
{
    if (previous_end >= current_start) {
        return false;
    }

    for (u32 i = 0; i < array_count(lexer->comments); ++i) {
        usize offset = lexer->comments[i].offset;
        if (offset >= current_start) {
            return false;
        }
        if (offset >= previous_end) {
            return true;
        }
    }
    return false;
}

internal usize format_first_comment_or_offset_between(const Lexer* lexer,
                                                      usize        previous_end,
                                                      usize current_start)
{
    if (previous_end >= current_start) {
        return current_start;
    }

    for (u32 i = 0; i < array_count(lexer->comments); ++i) {
        usize offset = lexer->comments[i].offset;
        if (offset >= current_start) {
            return current_start;
        }
        if (offset >= previous_end) {
            return offset;
        }
    }
    return current_start;
}

internal bool
format_syntax_has_comment_between_nodes(const FormatSyntaxContext* context,
                                        u32 previous_node_index,
                                        u32 current_node_index)
{
    return format_has_comment_between_offsets(
        context->lexer,
        format_syntax_node_end_offset(context, previous_node_index),
        format_syntax_node_start_offset(context, current_node_index));
}

internal bool format_has_blank_line_between_offsets(NerdSource source,
                                                    usize      previous_end,
                                                    usize      current_start)
{
    if (previous_end >= current_start || current_start > source.source.count) {
        return false;
    }

    u32   previous_end_line  = 0;
    u32   previous_end_col   = 0;
    u32   current_start_line = 0;
    u32   current_start_col  = 0;
    usize previous_offset = previous_end > 0 ? previous_end - 1 : previous_end;

    if (!format_offset_to_line_col(
            source, previous_offset, &previous_end_line, &previous_end_col)) {
        return false;
    }

    if (!format_offset_to_line_col(
            source, current_start, &current_start_line, &current_start_col)) {
        return false;
    }

    UNUSED(previous_end_col);
    UNUSED(current_start_col);
    return current_start_line > previous_end_line + 1;
}

internal bool format_statement_is_single_line(const Cst*   cst,
                                              const Lexer* lexer,
                                              u32          node_index)
{
    const CstNode* node       = &cst->nodes[node_index];
    u32            start_line = 0;
    u32            start_col  = 0;
    u32            end_line   = 0;
    u32            end_col    = 0;
    u32   end_token_index = format_node_end_token_index(cst, lexer, node_index);
    usize end_offset =
        lex_token_end_offset(lexer, &lexer->tokens[end_token_index]);
    if (end_offset > 0) {
        end_offset--;
    }

    if (!format_offset_to_line_col(lexer->source,
                                   lexer->tokens[node->token_index].offset,
                                   &start_line,
                                   &start_col)) {
        return false;
    }

    if (!format_offset_to_line_col(
            lexer->source, end_offset, &end_line, &end_col)) {
        return false;
    }

    UNUSED(start_col);
    UNUSED(end_col);
    return start_line == end_line;
}

internal bool
format_node_is_single_line(const Cst* cst, const Lexer* lexer, u32 node_index)
{
    return format_statement_is_single_line(cst, lexer, node_index);
}

internal bool format_node_has_inner_comment(const Cst*   cst,
                                            const Lexer* lexer,
                                            u32          node_index)
{
    const CstNode* node   = &cst->nodes[node_index];
    u32   end_token_index = format_node_end_token_index(cst, lexer, node_index);
    usize start_offset    = lexer->tokens[node->token_index].offset;
    usize end_offset =
        lex_token_end_offset(lexer, &lexer->tokens[end_token_index]);
    return format_has_comment_between_offsets(lexer, start_offset, end_offset);
}

// A candidate measures its nested literals in the same flat layout, avoiding
// recursive width measurement at every level of a nested record.
internal bool g_format_measuring_flat_plex;

internal bool format_plex_literal_fits_single_line(const Cst*   cst,
                                                   const Lexer* lexer,
                                                   u32          node_index,
                                                   usize        start_column)
{
    const CstNode* node = &cst->nodes[node_index];
    if ((node->kind != CK_Plex && node->kind != CK_PlexUpdate) ||
        format_node_has_inner_comment(cst, lexer, node_index)) {
        return false;
    }

    const CstPlexLiteralInfo* plex = &cst->plex_literals[node->a];
    for (u32 i = 1; i < plex->field_count; ++i) {
        const CstPlexLiteralField* previous =
            &cst->plex_literal_fields[plex->first_field + i - 1];
        const CstPlexLiteralField* current =
            &cst->plex_literal_fields[plex->first_field + i];
        u32 end =
            format_node_end_token_index(cst, lexer, previous->value_node_index);
        if (format_has_blank_line_between_offsets(
                lexer->source,
                lex_token_end_offset(lexer, &lexer->tokens[end]),
                lexer->tokens[current->token_index].offset)) {
            return false;
        }
    }
    if (g_format_measuring_flat_plex) {
        return true;
    }
    if (start_column >= FORMAT_WRAP_WIDTH) {
        return false;
    }
    Arena scratch = {0};
    arena_init(&scratch, 0, ARENA_DEFAULT_NUM_PAGES_GROW);
    StringBuilder candidate = {0};
    sb_init(&candidate, &scratch);
    for (usize i = 0; i < start_column; ++i) {
        sb_append_char(&candidate, ' ');
    }
    g_format_measuring_flat_plex = true;
    format_emit_plex_literal_single_line(&candidate, cst, lexer, node_index);
    g_format_measuring_flat_plex = false;
    u32 end = format_node_end_token_index(cst, lexer, node_index);
    if (lexer->tokens[end].kind == TK_Bang ||
        lexer->tokens[end].kind == TK_Question) {
        sb_append_char(&candidate, '!');
    }
    bool fits = candidate.size <= FORMAT_WRAP_WIDTH &&
                memchr(candidate.data, '\n', candidate.size) == NULL;
    arena_done(&scratch);
    return fits;
}

internal void format_emit_plex_literal_single_line(StringBuilder* sb,
                                                   const Cst*     cst,
                                                   const Lexer*   lexer,
                                                   u32            node_index)
{
    const CstNode*            node = &cst->nodes[node_index];
    const CstPlexLiteralInfo* plex = &cst->plex_literals[node->a];

    if (plex->target_node_index != U32_MAX) {
        format_emit_expr(sb, cst, lexer, plex->target_node_index, 0);
    }
    if (node->kind == CK_PlexUpdate) {
        sb_append_cstr(sb, " with");
    }
    sb_append_cstr(
        sb,
        (plex->target_node_index != U32_MAX || node->kind == CK_PlexUpdate)
            ? " { "
            : "{ ");
    for (u32 i = 0; i < plex->field_count; ++i) {
        if (i > 0) {
            sb_append_char(sb, ' ');
        }
        const CstPlexLiteralField* field =
            &cst->plex_literal_fields[plex->first_field + i];
        sb_append_string(sb, lex_symbol(lexer, field->symbol_handle));
        if (!format_plex_field_is_shorthand(cst, field)) {
            sb_append_cstr(sb, ": ");
            format_emit_expr(sb, cst, lexer, field->value_node_index, 0);
        }
    }
    if (plex->flags & CPLF_DefaultMissing) {
        if (plex->field_count > 0) {
            sb_append_char(sb, ' ');
        }
        sb_append_cstr(sb, "...");
    }
    sb_append_cstr(sb, " }");
}

internal string format_render_expr_to_string(Arena*       arena,
                                             const Cst*   cst,
                                             const Lexer* lexer,
                                             u32          node_index)
{
    StringBuilder sb = {0};
    sb_init(&sb, arena);
    format_emit_expr(&sb, cst, lexer, node_index, 0);
    return sb_to_string(&sb);
}

internal string format_render_value_to_string(Arena*       arena,
                                              const Cst*   cst,
                                              const Lexer* lexer,
                                              u32          node_index)
{
    StringBuilder sb = {0};
    sb_init(&sb, arena);
    format_emit_value(&sb, cst, lexer, node_index);
    return sb_to_string(&sb);
}

internal bool format_plex_field_is_shorthand(const Cst*                 cst,
                                             const CstPlexLiteralField* field)
{
    const CstNode* value = &cst->nodes[field->value_node_index];
    return value->kind == CK_SymbolRef && value->a == field->symbol_handle;
}

internal void
format_plan_trailing_comment_columns(const Lexer* lexer,
                                     u32          item_count,
                                     Array(usize) item_start_offsets,
                                     Array(usize) item_end_offsets,
                                     Array(usize) item_code_widths,
                                     Array(bool) item_has_comments,
                                     Array(u32) item_comment_indices,
                                     Array(usize) item_comment_columns)
{
    for (u32 i = 0; i < item_count;) {
        u32   start          = i;
        usize comment_column = 0;
        usize previous_end   = 0;
        bool  have_previous  = false;
        while (i < item_count) {
            usize item_start  = item_start_offsets[i];
            usize group_start = format_first_comment_or_offset_between(
                lexer, previous_end, item_start);
            if (have_previous &&
                format_has_blank_line_between_offsets(
                    lexer->source, previous_end, group_start)) {
                break;
            }
            if (item_has_comments[i] &&
                item_code_widths[i] + 2 > comment_column) {
                comment_column = item_code_widths[i] + 2;
            }
            previous_end = item_end_offsets[i];
            if (item_has_comments[i]) {
                previous_end =
                    lexer->comments[item_comment_indices[i]].end_offset;
            }
            have_previous = true;
            i++;
        }
        if (comment_column > 0) {
            for (u32 item_index = start; item_index < i; ++item_index) {
                item_comment_columns[item_index] = comment_column;
            }
        }
    }
}

internal void format_emit_plex_literal_multiline(StringBuilder* sb,
                                                 const Cst*     cst,
                                                 const Lexer*   lexer,
                                                 u32            node_index,
                                                 u32            indent_level)
{
    const CstNode*            node       = &cst->nodes[node_index];
    const CstPlexLiteralInfo* plex       = &cst->plex_literals[node->a];
    Array(usize) field_start_offsets     = NULL;
    Array(usize) field_name_widths       = NULL;
    Array(usize) field_value_widths      = NULL;
    Array(usize) field_align_widths      = NULL;
    Array(usize) field_code_widths       = NULL;
    Array(usize) field_end_offsets       = NULL;
    Array(usize) field_group_end_offsets = NULL;
    Array(bool) field_explicit           = NULL;
    Array(bool) field_alignable          = NULL;
    Array(bool) field_has_comments       = NULL;
    Array(u32) field_comment_indices     = NULL;
    Array(usize) field_comment_columns   = NULL;
    usize field_indent_width             = (usize)(indent_level + 1) * 4;
    Arena value_arena                    = {0};
    arena_init(&value_arena);
    for (u32 i = 0; i < plex->field_count; ++i) {
        const CstPlexLiteralField* field =
            &cst->plex_literal_fields[plex->first_field + i];
        string        field_name = lex_symbol(lexer, field->symbol_handle);
        bool          shorthand  = format_plex_field_is_shorthand(cst, field);
        StringBuilder value_text = {0};
        sb_init(&value_text, &value_arena);
        if (!shorthand) {
            format_emit_expr_with_indent(&value_text,
                                         cst,
                                         lexer,
                                         field->value_node_index,
                                         0,
                                         indent_level + 1);
        }
        usize value_width = value_text.size;
        bool  alignable =
            !shorthand && !format_string_has_newline(sb_to_string(&value_text));
        u32 value_end_token =
            format_node_end_token_index(cst, lexer, field->value_node_index);
        usize value_end_offset =
            lex_token_end_offset(lexer, &lexer->tokens[value_end_token]);
        u32  comment_index = U32_MAX;
        bool has_comment   = format_trivia_trailing_comment_after_token(
            g_format_trivia, value_end_token, &comment_index);
        if (g_format_trivia == NULL) {
            has_comment = format_find_trailing_comment_index_after_offset(
                lexer->source, lexer, value_end_offset, &comment_index);
        }
        if (!has_comment) {
            has_comment = format_find_attached_next_line_comment_after_offset(
                lexer->source,
                lexer,
                value_end_offset,
                field_indent_width + 1,
                &comment_index);
        }
        u32   first_trailing_comment_index = comment_index;
        usize group_end_offset             = value_end_offset;
        if (has_comment && comment_index < array_count(lexer->comments)) {
            group_end_offset = lexer->comments[comment_index].end_offset;
            u32 previous_comment_line = 0;
            u32 previous_comment_col  = 0;
            format_offset_to_line_col(lexer->source,
                                      lexer->comments[comment_index].offset,
                                      &previous_comment_line,
                                      &previous_comment_col);
            while (comment_index + 1 < array_count(lexer->comments)) {
                u32 next_comment_line = 0;
                u32 next_comment_col  = 0;
                if (!format_offset_to_line_col(
                        lexer->source,
                        lexer->comments[comment_index + 1].offset,
                        &next_comment_line,
                        &next_comment_col) ||
                    next_comment_line != previous_comment_line + 1) {
                    break;
                }
                ++comment_index;
                group_end_offset = lexer->comments[comment_index].end_offset;
                previous_comment_line = next_comment_line;
                previous_comment_col  = next_comment_col;
            }
            UNUSED(previous_comment_col);
        }
        array_push(field_start_offsets,
                   lexer->tokens[field->token_index].offset);
        array_push(field_name_widths, field_name.count);
        array_push(field_value_widths, value_width);
        array_push(field_align_widths, field_name.count);
        array_push(field_explicit, !shorthand);
        array_push(field_alignable, alignable);
        array_push(field_end_offsets, value_end_offset);
        array_push(field_group_end_offsets, group_end_offset);
        array_push(field_has_comments, has_comment);
        array_push(field_comment_indices, first_trailing_comment_index);
        array_push(field_comment_columns, 0);
    }
    for (u32 i = 0; i < plex->field_count;) {
        if (!field_alignable[i]) {
            ++i;
            continue;
        }

        u32   run_start = i;
        u32   run_end   = i + 1;
        usize run_width = field_name_widths[i];
        while (run_end < plex->field_count && field_alignable[run_end] &&
               !format_has_blank_line_between_offsets(
                   lexer->source,
                   field_group_end_offsets[run_end - 1],
                   field_start_offsets[run_end])) {
            if (field_name_widths[run_end] > run_width) {
                run_width = field_name_widths[run_end];
            }
            ++run_end;
        }
        if (run_end - run_start > 1) {
            for (u32 field_index = run_start; field_index < run_end;
                 ++field_index) {
                field_align_widths[field_index] = run_width + 1;
            }
        }
        i = run_end;
    }
    for (u32 i = 0; i < plex->field_count; ++i) {
        usize code_width = field_indent_width +
                           (field_explicit[i] ? field_align_widths[i] + 2 +
                                                    field_value_widths[i]
                                              : field_name_widths[i]);
        array_push(field_code_widths, code_width);
    }
    format_plan_trailing_comment_columns(lexer,
                                         plex->field_count,
                                         field_start_offsets,
                                         field_end_offsets,
                                         field_code_widths,
                                         field_has_comments,
                                         field_comment_indices,
                                         field_comment_columns);

    if (plex->target_node_index != U32_MAX) {
        format_emit_expr(sb, cst, lexer, plex->target_node_index, 0);
    }
    if (node->kind == CK_PlexUpdate) {
        sb_append_cstr(sb, " with");
    }
    sb_append_cstr(
        sb,
        (plex->target_node_index != U32_MAX || node->kind == CK_PlexUpdate)
            ? " {\n"
            : "{\n");

    u32 open_brace_token = node->token_index;
    while (open_brace_token < array_count(lexer->tokens) &&
           lexer->tokens[open_brace_token].kind != TK_LBrace) {
        open_brace_token++;
    }
    u32 comment_index = 0;
    if (open_brace_token < array_count(lexer->tokens)) {
        usize open_brace_end =
            lex_token_end_offset(lexer, &lexer->tokens[open_brace_token]);
        format_skip_block_comments_before_offset(
            lexer, &comment_index, open_brace_end);
    }

    usize previous_field_end_offset = 0;
    bool  have_previous_field       = false;

    for (u32 i = 0; i < plex->field_count; ++i) {
        const CstPlexLiteralField* field =
            &cst->plex_literal_fields[plex->first_field + i];
        string field_name         = lex_symbol(lexer, field->symbol_handle);
        usize  field_start_offset = lexer->tokens[field->token_index].offset;
        usize  group_start_offset = field_start_offset;
        if (comment_index < array_count(lexer->comments) &&
            lexer->comments[comment_index].offset < field_start_offset) {
            group_start_offset = lexer->comments[comment_index].offset;
        }
        if (have_previous_field &&
            format_has_blank_line_between_offsets(
                lexer->source, previous_field_end_offset, group_start_offset)) {
            sb_append_char(sb, '\n');
        }
        format_emit_block_comments_before_token(sb,
                                                lexer,
                                                &comment_index,
                                                field->token_index,
                                                indent_level + 1,
                                                NULL);
        format_emit_indent(sb, indent_level + 1);
        sb_append_string(sb, field_name);
        if (format_plex_field_is_shorthand(cst, field)) {
        } else {
            for (usize pad = field_name.count; pad < field_align_widths[i];
                 ++pad) {
                sb_append_char(sb, ' ');
            }
            sb_append_char(sb, ':');
            sb_append_char(sb, ' ');
            format_emit_expr_with_indent(
                sb, cst, lexer, field->value_node_index, 0, indent_level + 1);
        }
        usize field_end_offset = field_end_offsets[i];
        if (field_has_comments[i]) {
            usize before_offset = lexer->source.source.count;
            if (i + 1 < plex->field_count) {
                const CstPlexLiteralField* next_field =
                    &cst->plex_literal_fields[plex->first_field + i + 1];
                before_offset = lexer->tokens[next_field->token_index].offset;
            }
            u32    first_comment_index = field_comment_indices[i];
            string comment_text =
                format_merged_trailing_comment_text(lexer,
                                                    first_comment_index,
                                                    field_comment_columns[i],
                                                    before_offset,
                                                    &comment_index);
            format_emit_trailing_comment_text_aligned(sb,
                                                      comment_text,
                                                      field_comment_columns[i],
                                                      field_code_widths[i]);
            format_mark_comment_range_emitted(first_comment_index,
                                              comment_index);
            if (comment_index > first_comment_index &&
                comment_index <= array_count(lexer->comments)) {
                field_end_offset =
                    lexer->comments[comment_index - 1].end_offset;
            }
        } else {
            sb_append_char(sb, '\n');
        }
        previous_field_end_offset = field_end_offset;
        have_previous_field       = true;
    }
    if (plex->flags & CPLF_DefaultMissing) {
        format_emit_indent(sb, indent_level + 1);
        sb_append_cstr(sb, "...\n");
    }
    u32   close_token  = format_node_end_token_index(cst, lexer, node_index);
    usize close_offset = lexer->tokens[close_token].offset;
    format_emit_block_comments_before_offset(
        sb, lexer, &comment_index, close_offset, indent_level + 1, NULL);
    format_emit_indent(sb, indent_level);
    sb_append_char(sb, '}');
    array_free(field_start_offsets);
    array_free(field_name_widths);
    array_free(field_value_widths);
    array_free(field_align_widths);
    array_free(field_code_widths);
    array_free(field_end_offsets);
    array_free(field_group_end_offsets);
    array_free(field_explicit);
    array_free(field_alignable);
    array_free(field_has_comments);
    array_free(field_comment_indices);
    array_free(field_comment_columns);
    arena_done(&value_arena);
}

internal bool format_plex_literals_have_same_shape(const Cst*     cst,
                                                   const CstNode* a,
                                                   const CstNode* b)
{
    if ((a->kind != CK_Plex && a->kind != CK_PlexUpdate) ||
        (b->kind != CK_Plex && b->kind != CK_PlexUpdate)) {
        return false;
    }

    const CstPlexLiteralInfo* plex_a = &cst->plex_literals[a->a];
    const CstPlexLiteralInfo* plex_b = &cst->plex_literals[b->a];
    if (plex_a->field_count != plex_b->field_count) {
        return false;
    }

    for (u32 i = 0; i < plex_a->field_count; ++i) {
        const CstPlexLiteralField* field_a =
            &cst->plex_literal_fields[plex_a->first_field + i];
        const CstPlexLiteralField* field_b =
            &cst->plex_literal_fields[plex_b->first_field + i];
        if (field_a->symbol_handle != field_b->symbol_handle) {
            return false;
        }
    }

    return (plex_a->flags & CPLF_DefaultMissing) ==
           (plex_b->flags & CPLF_DefaultMissing);
}

internal void
format_emit_plex_literal_single_line_aligned(StringBuilder* sb,
                                             const Cst*     cst,
                                             const Lexer*   lexer,
                                             const CstNode* node,
                                             const usize*   field_name_widths,
                                             const usize*   field_value_widths)
{
    const CstPlexLiteralInfo* plex = &cst->plex_literals[node->a];

    if (plex->target_node_index != U32_MAX) {
        format_emit_expr(sb, cst, lexer, plex->target_node_index, 0);
    }
    if (node->kind == CK_PlexUpdate) {
        sb_append_cstr(sb, " with");
    }
    sb_append_cstr(
        sb,
        (plex->target_node_index != U32_MAX || node->kind == CK_PlexUpdate)
            ? " { "
            : "{ ");
    for (u32 i = 0; i < plex->field_count; ++i) {
        const CstPlexLiteralField* field =
            &cst->plex_literal_fields[plex->first_field + i];
        string field_name = lex_symbol(lexer, field->symbol_handle);
        sb_append_string(sb, field_name);
        if (format_plex_field_is_shorthand(cst, field)) {
            if (i + 1 < plex->field_count ||
                (plex->flags & CPLF_DefaultMissing)) {
                sb_append_char(sb, ' ');
            } else {
                sb_append_char(sb, ' ');
            }
            continue;
        }
        for (usize pad = field_name.count; pad <= field_name_widths[i]; ++pad) {
            sb_append_char(sb, ' ');
        }
        sb_append_char(sb, ':');
        sb_append_char(sb, ' ');
        format_emit_expr(sb, cst, lexer, field->value_node_index, 0);
        if (i + 1 < plex->field_count || (plex->flags & CPLF_DefaultMissing)) {
            usize value_width = format_rendered_expr_width(
                cst, lexer, field->value_node_index, 0);
            for (usize pad = value_width; pad <= field_value_widths[i]; ++pad) {
                sb_append_char(sb, ' ');
            }
        } else {
            sb_append_char(sb, ' ');
        }
    }
    if (plex->flags & CPLF_DefaultMissing) {
        sb_append_cstr(sb, "... ");
    }
    sb_append_char(sb, '}');
}

internal u32 format_array_item_line_end_token(const Cst*     cst,
                                              const Lexer*   lexer,
                                              const CstNode* array,
                                              u32            item_offset)
{
    u32 item_index = cst->tuple_items[array->a + item_offset];
    u32 item_end   = format_node_end_token_index(cst, lexer, item_index);
    u32 before_token;
    if (item_offset + 1 < array->b) {
        u32 next_index = cst->tuple_items[array->a + item_offset + 1];
        before_token   = cst->nodes[next_index].token_index;
    } else {
        before_token = format_find_matching_close_token_index(
            lexer, array->token_index, TK_LBracket, TK_RBracket);
    }

    for (u32 token = item_end + 1;
         token < before_token && token < array_count(lexer->tokens);
         ++token) {
        if (lexer->tokens[token].kind == TK_Comma) {
            return token;
        }
    }
    return item_end;
}

internal void format_emit_array_item_trailing_comment(StringBuilder* sb,
                                                      const Cst*     cst,
                                                      const Lexer*   lexer,
                                                      const CstNode* array,
                                                      u32  item_offset,
                                                      u32* comment_index)
{
    u32 line_end_token =
        format_array_item_line_end_token(cst, lexer, array, item_offset);
    (void)format_emit_trailing_comment_after_token(
        sb, lexer, comment_index, line_end_token);
}

internal void format_emit_array_multiline(StringBuilder* sb,
                                          const Cst*     cst,
                                          const Lexer*   lexer,
                                          const CstNode* node,
                                          u32            indent_level)
{
    u32 comment_index = 0;
    sb_append_cstr(sb, "[\n");
    for (u32 i = 0; i < node->b; ++i) {
        u32            item_index = cst->tuple_items[node->a + i];
        const CstNode* item       = &cst->nodes[item_index];
        format_emit_indent(sb, indent_level + 1);

        if ((item->kind == CK_Plex || item->kind == CK_PlexUpdate) &&
            (format_node_is_single_line(cst, lexer, item_index) ||
             format_plex_literal_fits_single_line(
                 cst, lexer, item_index, (usize)(indent_level + 1) * 4))) {
            u32 run_end = i + 1;
            while (run_end < node->b) {
                u32 next_index = cst->tuple_items[node->a + run_end];
                if ((!format_node_is_single_line(cst, lexer, next_index) &&
                     !format_plex_literal_fits_single_line(
                         cst,
                         lexer,
                         next_index,
                         (usize)(indent_level + 1) * 4)) ||
                    !format_plex_literals_have_same_shape(
                        cst, item, &cst->nodes[next_index])) {
                    break;
                }
                ++run_end;
            }

            if (run_end > i + 1) {
                const CstPlexLiteralInfo* first_plex =
                    &cst->plex_literals[item->a];
                Array(usize) field_name_widths  = NULL;
                Array(usize) field_value_widths = NULL;
                for (u32 field = 0; field < first_plex->field_count; ++field) {
                    array_push(field_name_widths, 0);
                    array_push(field_value_widths, 0);
                }

                for (u32 cursor = i; cursor < run_end; ++cursor) {
                    const CstPlexLiteralInfo* current_plex =
                        &cst->plex_literals
                             [cst->nodes[cst->tuple_items[node->a + cursor]].a];
                    for (u32 field = 0; field < current_plex->field_count;
                         ++field) {
                        const CstPlexLiteralField* literal_field =
                            &cst->plex_literal_fields
                                 [current_plex->first_field + field];
                        usize field_name_width =
                            lex_symbol(lexer, literal_field->symbol_handle)
                                .count;
                        if (field_name_width > field_name_widths[field]) {
                            field_name_widths[field] = field_name_width;
                        }

                        usize value_width = format_rendered_expr_width(
                            cst,
                            lexer,
                            literal_field->value_node_index,
                            indent_level + 1);
                        if (value_width > field_value_widths[field]) {
                            field_value_widths[field] = value_width;
                        }
                    }
                }

                for (u32 cursor = i; cursor < run_end; ++cursor) {
                    if (cursor > i) {
                        format_emit_indent(sb, indent_level + 1);
                    }
                    u32 current_index = cst->tuple_items[node->a + cursor];
                    format_emit_plex_literal_single_line_aligned(
                        sb,
                        cst,
                        lexer,
                        &cst->nodes[current_index],
                        field_name_widths,
                        field_value_widths);
                    sb_append_cstr(sb, ",\n");
                    format_emit_array_item_trailing_comment(
                        sb, cst, lexer, node, cursor, &comment_index);
                }

                array_free(field_name_widths);
                array_free(field_value_widths);
                i = run_end - 1;
                continue;
            }
        }

        format_emit_expr_with_indent(
            sb, cst, lexer, item_index, 0, indent_level + 1);
        sb_append_cstr(sb, ",\n");
        format_emit_array_item_trailing_comment(
            sb, cst, lexer, node, i, &comment_index);
    }
    format_emit_indent(sb, indent_level);
    sb_append_char(sb, ']');
}

internal usize format_rendered_expr_width(const Cst*   cst,
                                          const Lexer* lexer,
                                          u32          node_index,
                                          u32          indent_level)
{
    Arena scratch = {0};
    arena_init(&scratch, 0, ARENA_DEFAULT_NUM_PAGES_GROW);

    StringBuilder sb = {0};
    sb_init(&sb, &scratch);
    format_emit_expr_with_indent(&sb, cst, lexer, node_index, 0, indent_level);
    usize width = sb.size;
    arena_done(&scratch);
    return width;
}

internal void format_emit_enum_header(StringBuilder*         sb,
                                      const Cst*             cst,
                                      const Lexer*           lexer,
                                      const CstEnumTypeInfo* enum_type)
{
    sb_append_cstr(sb, "enum");
    if (enum_type->generic_params_index == U32_MAX) {
        return;
    }

    const CstGenericParams* generic =
        &cst->generic_params[enum_type->generic_params_index];
    sb_append_cstr(sb, " [");
    for (u32 i = 0; i < generic->symbol_count; ++i) {
        if (i > 0) {
            sb_append_cstr(sb, ", ");
        }
        sb_append_string(
            sb,
            lex_symbol(lexer,
                       cst->generic_param_symbols[generic->first_symbol + i]));
    }
    sb_append_char(sb, ']');
}

internal usize format_emit_enum_variant_prefix(StringBuilder*        sb,
                                               const Cst*            cst,
                                               const Lexer*          lexer,
                                               const CstEnumVariant* variant)
{
    usize start_size = sb->size;
    sb_append_string(sb, lex_symbol(lexer, variant->symbol_handle));
    if (variant->type_node_index != U32_MAX && !variant->braced_payload) {
        sb_append_char(sb, '(');
        const CstNode* variant_type = &cst->nodes[variant->type_node_index];
        if (variant_type->kind == CK_TypeTuple) {
            for (u32 item = 0; item < variant_type->b; ++item) {
                if (item > 0) {
                    sb_append_cstr(sb, ", ");
                }
                format_emit_expr(sb,
                                 cst,
                                 lexer,
                                 cst->tuple_items[variant_type->a + item],
                                 0);
            }
        } else {
            format_emit_expr(sb, cst, lexer, variant->type_node_index, 0);
        }
        sb_append_char(sb, ')');
    }
    return sb->size - start_size;
}

internal void
format_emit_enum_variant_braced_payload(StringBuilder*        sb,
                                        const Cst*            cst,
                                        const Lexer*          lexer,
                                        const CstEnumVariant* variant,
                                        u32                   indent_level)
{
    sb_append_string(sb, lex_symbol(lexer, variant->symbol_handle));
    sb_append_cstr(sb, " {\n");

    const CstNode* payload_node = &cst->nodes[variant->type_node_index];
    ASSERT(payload_node->kind == CK_TypePlex,
           "Expected braced enum payload to use a plex type");
    const CstPlexTypeInfo* payload = &cst->plex_types[payload_node->a];

    usize max_field_width          = 0;
    for (u32 i = 0; i < payload->field_count; ++i) {
        const CstPlexField* field = &cst->plex_fields[payload->first_field + i];
        usize field_width = lex_symbol(lexer, field->symbol_handle).count;
        if (field_width > max_field_width) {
            max_field_width = field_width;
        }
    }

    for (u32 i = 0; i < payload->field_count; ++i) {
        const CstPlexField* field = &cst->plex_fields[payload->first_field + i];
        string field_name         = lex_symbol(lexer, field->symbol_handle);
        format_emit_indent(sb, indent_level + 2);
        sb_append_string(sb, field_name);
        for (usize pad = field_name.count; pad <= max_field_width; ++pad) {
            sb_append_char(sb, ' ');
        }
        format_emit_expr(sb, cst, lexer, field->type_node_index, 0);
        sb_append_char(sb, '\n');
    }

    format_emit_indent(sb, indent_level + 1);
    sb_append_char(sb, '}');
}

internal void format_emit_enum_variant_code(StringBuilder*        sb,
                                            const Cst*            cst,
                                            const Lexer*          lexer,
                                            const CstEnumVariant* variant,
                                            u32                   indent_level,
                                            usize aligned_prefix_width)
{
    if (variant->braced_payload && variant->type_node_index != U32_MAX &&
        cst->nodes[variant->type_node_index].kind == CK_TypePlex) {
        format_emit_enum_variant_braced_payload(
            sb, cst, lexer, variant, indent_level);
        return;
    }

    usize prefix_width =
        format_emit_enum_variant_prefix(sb, cst, lexer, variant);
    if (variant->value_node_index != U32_MAX) {
        if (aligned_prefix_width > prefix_width) {
            format_emit_spaces(sb, aligned_prefix_width - prefix_width);
        }
        sb_append_cstr(sb, " = ");
        format_emit_expr(sb, cst, lexer, variant->value_node_index, 0);
    }
}

internal usize format_rendered_enum_variant_width(const Cst*            cst,
                                                  const Lexer*          lexer,
                                                  const CstEnumVariant* variant,
                                                  u32   indent_level,
                                                  usize aligned_prefix_width)
{
    Arena         scratch = {0};
    StringBuilder sb      = {0};
    arena_init(&scratch);
    sb_init(&sb, &scratch);
    format_emit_enum_variant_code(
        &sb, cst, lexer, variant, indent_level, aligned_prefix_width);
    usize width = (usize)(indent_level + 1) * 4 + sb.size;
    arena_done(&scratch);
    return width;
}

internal usize format_rendered_enum_variant_prefix_width(
    const Cst* cst, const Lexer* lexer, const CstEnumVariant* variant)
{
    Arena         scratch = {0};
    StringBuilder sb      = {0};
    arena_init(&scratch);
    sb_init(&sb, &scratch);
    format_emit_enum_variant_prefix(&sb, cst, lexer, variant);
    usize width = sb.size;
    arena_done(&scratch);
    return width;
}

internal usize format_enum_variant_end_offset(const Cst*            cst,
                                              const Lexer*          lexer,
                                              const CstEnumVariant* variant)
{
    if (variant->value_node_index != U32_MAX) {
        u32 end_token =
            format_node_end_token_index(cst, lexer, variant->value_node_index);
        return lex_token_end_offset(lexer, &lexer->tokens[end_token]);
    }
    if (variant->type_node_index != U32_MAX) {
        u32 end_token =
            format_node_end_token_index(cst, lexer, variant->type_node_index);
        if (end_token + 1 < array_count(lexer->tokens) &&
            lexer->tokens[end_token + 1].kind == TK_RParen) {
            end_token++;
        }
        return lex_token_end_offset(lexer, &lexer->tokens[end_token]);
    }
    return lex_token_end_offset(lexer, &lexer->tokens[variant->token_index]);
}

internal void format_emit_type_enum_multiline(StringBuilder* sb,
                                              const Cst*     cst,
                                              const Lexer*   lexer,
                                              u32            node_index,
                                              u32            indent_level)
{
    const CstNode* node = &cst->nodes[node_index];
    ASSERT(node->kind == CK_TypeEnum, "Expected enum type node");

    const CstEnumTypeInfo* enum_type           = &cst->enum_types[node->a];
    Array(usize) variant_prefix_widths         = NULL;
    Array(usize) variant_aligned_prefix_widths = NULL;
    Array(usize) variant_code_widths           = NULL;
    Array(bool) variant_has_comments           = NULL;
    Array(u32) variant_comment_indices         = NULL;
    Array(usize) variant_comment_columns       = NULL;

    for (u32 i = 0; i < enum_type->variant_count; ++i) {
        const CstEnumVariant* variant =
            &cst->enum_variants[enum_type->first_variant + i];
        usize prefix_width =
            format_rendered_enum_variant_prefix_width(cst, lexer, variant);
        usize end_offset = format_enum_variant_end_offset(cst, lexer, variant);
        u32   comment_index = U32_MAX;
        bool  has_comment   = format_find_trailing_comment_index_after_offset(
            lexer->source, lexer, end_offset, &comment_index);
        if (!has_comment) {
            has_comment = format_find_attached_next_line_comment_after_offset(
                lexer->source,
                lexer,
                end_offset,
                (indent_level + 1) * 4 + 1,
                &comment_index);
        }
        array_push(variant_prefix_widths, prefix_width);
        array_push(variant_aligned_prefix_widths, prefix_width);
        array_push(variant_code_widths, 0);
        array_push(variant_has_comments, has_comment);
        array_push(variant_comment_indices, comment_index);
        array_push(variant_comment_columns, 0);
    }

    for (u32 i = 0; i < enum_type->variant_count;) {
        u32   start             = i;
        usize max_prefix_width  = 0;
        usize previous_end      = 0;
        bool  have_previous_end = false;
        while (i < enum_type->variant_count) {
            const CstEnumVariant* variant =
                &cst->enum_variants[enum_type->first_variant + i];
            usize variant_start = lexer->tokens[variant->token_index].offset;
            if (have_previous_end &&
                format_has_blank_line_between_offsets(
                    lexer->source, previous_end, variant_start)) {
                break;
            }
            if (variant->value_node_index != U32_MAX &&
                variant_prefix_widths[i] > max_prefix_width) {
                max_prefix_width = variant_prefix_widths[i];
            }
            previous_end = format_enum_variant_end_offset(cst, lexer, variant);
            if (variant_has_comments[i]) {
                usize before_offset = lexer->source.source.count;
                if (i + 1 < enum_type->variant_count) {
                    const CstEnumVariant* next_variant =
                        &cst->enum_variants[enum_type->first_variant + i + 1];
                    before_offset =
                        lexer->tokens[next_variant->token_index].offset;
                }
                previous_end = format_trailing_comment_group_end_offset(
                    lexer, variant_comment_indices[i], before_offset);
            }
            have_previous_end = true;
            i++;
        }
        if (max_prefix_width > 0) {
            for (u32 variant_index = start; variant_index < i;
                 ++variant_index) {
                variant_aligned_prefix_widths[variant_index] = max_prefix_width;
            }
        }
    }

    for (u32 i = 0; i < enum_type->variant_count; ++i) {
        const CstEnumVariant* variant =
            &cst->enum_variants[enum_type->first_variant + i];
        variant_code_widths[i] = format_rendered_enum_variant_width(
            cst,
            lexer,
            variant,
            indent_level,
            variant_aligned_prefix_widths[i]);
    }

    for (u32 i = 0; i < enum_type->variant_count;) {
        u32   start          = i;
        usize comment_column = 0;
        usize previous_end   = 0;
        bool  have_previous  = false;
        while (i < enum_type->variant_count) {
            const CstEnumVariant* variant =
                &cst->enum_variants[enum_type->first_variant + i];
            usize variant_start = lexer->tokens[variant->token_index].offset;
            if (have_previous &&
                format_has_blank_line_between_offsets(
                    lexer->source, previous_end, variant_start)) {
                break;
            }
            if (variant_has_comments[i] &&
                variant_code_widths[i] + 2 > comment_column) {
                comment_column = variant_code_widths[i] + 2;
            }
            previous_end = format_enum_variant_end_offset(cst, lexer, variant);
            if (variant_has_comments[i]) {
                usize before_offset = lexer->source.source.count;
                if (i + 1 < enum_type->variant_count) {
                    const CstEnumVariant* next_variant =
                        &cst->enum_variants[enum_type->first_variant + i + 1];
                    before_offset =
                        lexer->tokens[next_variant->token_index].offset;
                }
                previous_end = format_trailing_comment_group_end_offset(
                    lexer, variant_comment_indices[i], before_offset);
            }
            have_previous = true;
            i++;
        }
        if (comment_column > 0) {
            for (u32 variant_index = start; variant_index < i;
                 ++variant_index) {
                variant_comment_columns[variant_index] = comment_column;
            }
        }
    }

    format_emit_enum_header(sb, cst, lexer, enum_type);
    sb_append_cstr(sb, " {\n");

    u32 open_brace_token = node->token_index;
    while (open_brace_token < array_count(lexer->tokens) &&
           lexer->tokens[open_brace_token].kind != TK_LBrace) {
        open_brace_token++;
    }
    u32 comment_index = 0;
    if (open_brace_token < array_count(lexer->tokens)) {
        usize open_brace_end =
            lex_token_end_offset(lexer, &lexer->tokens[open_brace_token]);
        format_skip_block_comments_before_offset(
            lexer, &comment_index, open_brace_end);
    }

    usize previous_variant_end_offset = 0;
    bool  have_previous_variant       = false;

    for (u32 i = 0; i < enum_type->variant_count; ++i) {
        const CstEnumVariant* variant =
            &cst->enum_variants[enum_type->first_variant + i];
        usize variant_start_offset = lexer->tokens[variant->token_index].offset;
        usize group_start_offset   = variant_start_offset;
        if (comment_index < array_count(lexer->comments) &&
            lexer->comments[comment_index].offset < variant_start_offset) {
            group_start_offset = lexer->comments[comment_index].offset;
        }
        if (have_previous_variant &&
            format_has_blank_line_between_offsets(lexer->source,
                                                  previous_variant_end_offset,
                                                  group_start_offset)) {
            sb_append_char(sb, '\n');
        }
        format_emit_block_comments_before_token(sb,
                                                lexer,
                                                &comment_index,
                                                variant->token_index,
                                                indent_level + 1,
                                                NULL);
        format_emit_indent(sb, indent_level + 1);
        format_emit_enum_variant_code(sb,
                                      cst,
                                      lexer,
                                      variant,
                                      indent_level,
                                      variant_aligned_prefix_widths[i]);
        usize variant_end_offset =
            format_enum_variant_end_offset(cst, lexer, variant);
        if (variant_has_comments[i]) {
            usize before_offset = lexer->source.source.count;
            if (i + 1 < enum_type->variant_count) {
                const CstEnumVariant* next_variant =
                    &cst->enum_variants[enum_type->first_variant + i + 1];
                before_offset = lexer->tokens[next_variant->token_index].offset;
            }
            u32    first_comment_index = variant_comment_indices[i];
            string comment_text =
                format_merged_trailing_comment_text(lexer,
                                                    first_comment_index,
                                                    variant_comment_columns[i],
                                                    before_offset,
                                                    &comment_index);
            format_emit_trailing_comment_text_aligned(
                sb,
                comment_text,
                variant_comment_columns[i],
                variant_code_widths[i]);
            format_mark_comment_range_emitted(first_comment_index,
                                              comment_index);
            if (comment_index > first_comment_index &&
                comment_index <= array_count(lexer->comments)) {
                variant_end_offset =
                    lexer->comments[comment_index - 1].end_offset;
            }
        } else {
            sb_append_char(sb, '\n');
        }
        previous_variant_end_offset = variant_end_offset;
        have_previous_variant       = true;
    }

    u32   close_token  = format_node_end_token_index(cst, lexer, node_index);
    usize close_offset = lexer->tokens[close_token].offset;
    format_emit_block_comments_before_offset(
        sb, lexer, &comment_index, close_offset, indent_level + 1, NULL);
    format_emit_indent(sb, indent_level);
    sb_append_char(sb, '}');

    array_free(variant_prefix_widths);
    array_free(variant_aligned_prefix_widths);
    array_free(variant_code_widths);
    array_free(variant_has_comments);
    array_free(variant_comment_indices);
    array_free(variant_comment_columns);
}

internal void format_emit_type_plex_multiline(StringBuilder* sb,
                                              const Cst*     cst,
                                              const Lexer*   lexer,
                                              u32            node_index,
                                              u32            indent_level)
{
    const CstNode* node = &cst->nodes[node_index];
    ASSERT(node->kind == CK_TypePlex, "Expected plex type node");

    const CstPlexTypeInfo* plex            = &cst->plex_types[node->a];
    usize                  max_field_width = 0;
    for (u32 i = 0; i < plex->field_count; ++i) {
        const CstPlexField* field = &cst->plex_fields[plex->first_field + i];
        if (field->embedded || field->bit_field_group) {
            continue;
        }
        usize field_width = lex_symbol(lexer, field->symbol_handle).count;
        if (field_width > max_field_width) {
            max_field_width = field_width;
        }
    }
    Array(usize) field_start_offsets   = NULL;
    Array(usize) field_code_widths     = NULL;
    Array(usize) field_end_offsets     = NULL;
    Array(bool) field_has_comments     = NULL;
    Array(u32) field_comment_indices   = NULL;
    Array(usize) field_comment_columns = NULL;
    usize field_indent_width           = (usize)(indent_level + 1) * 4;
    for (u32 i = 0; i < plex->field_count; ++i) {
        const CstPlexField* field = &cst->plex_fields[plex->first_field + i];
        usize               type_width =
            format_rendered_expr_width(cst, lexer, field->type_node_index, 0);
        usize code_width =
            field->embedded || field->bit_field_group
                ? field_indent_width + 4 + type_width
                : field_indent_width + max_field_width + 1 + type_width;
        u32 type_end_token =
            format_node_end_token_index(cst, lexer, field->type_node_index);
        if (field->bit_field_group) {
            u32 cursor = type_end_token + 1;
            u32 depth  = 0;
            while (cursor < array_count(lexer->tokens)) {
                if (lexer->tokens[cursor].kind == TK_LBrace) {
                    depth++;
                } else if (lexer->tokens[cursor].kind == TK_RBrace) {
                    depth--;
                    if (depth == 0) {
                        type_end_token = cursor;
                        break;
                    }
                }
                cursor++;
            }
        }
        usize type_end_offset =
            lex_token_end_offset(lexer, &lexer->tokens[type_end_token]);
        u32  comment_index = U32_MAX;
        bool has_comment   = format_trivia_trailing_comment_after_token(
            g_format_trivia, type_end_token, &comment_index);
        if (g_format_trivia == NULL) {
            has_comment = format_find_trailing_comment_index_after_offset(
                lexer->source, lexer, type_end_offset, &comment_index);
        }
        if (!has_comment) {
            has_comment = format_find_attached_next_line_comment_after_offset(
                lexer->source,
                lexer,
                type_end_offset,
                field_indent_width + 1,
                &comment_index);
        }
        array_push(field_start_offsets,
                   lexer->tokens[field->token_index].offset);
        array_push(field_code_widths, code_width);
        array_push(field_end_offsets, type_end_offset);
        array_push(field_has_comments, has_comment);
        array_push(field_comment_indices, comment_index);
        array_push(field_comment_columns, 0);
    }
    format_plan_trailing_comment_columns(lexer,
                                         plex->field_count,
                                         field_start_offsets,
                                         field_end_offsets,
                                         field_code_widths,
                                         field_has_comments,
                                         field_comment_indices,
                                         field_comment_columns);

    bool is_union = (plex->flags & CPTF_Union) != 0;
    sb_append_cstr(sb, is_union ? "union" : "plex");
    if (plex->generic_params_index != U32_MAX) {
        const CstGenericParams* generic =
            &cst->generic_params[plex->generic_params_index];
        sb_append_cstr(sb, " [");
        for (u32 i = 0; i < generic->symbol_count; ++i) {
            if (i > 0) {
                sb_append_cstr(sb, ", ");
            }
            sb_append_string(
                sb,
                lex_symbol(
                    lexer,
                    cst->generic_param_symbols[generic->first_symbol + i]));
        }
        sb_append_char(sb, ']');
    }
    if (!is_union && (plex->flags & CPTF_Packed)) {
        sb_append_cstr(sb, " #packed");
    } else if (!is_union && (plex->flags & CPTF_C)) {
        sb_append_cstr(sb, " #c");
    }
    sb_append_cstr(sb, " {\n");

    u32 open_brace_token = node->token_index;
    while (open_brace_token < array_count(lexer->tokens) &&
           lexer->tokens[open_brace_token].kind != TK_LBrace) {
        open_brace_token++;
    }
    u32 comment_index = 0;
    if (open_brace_token < array_count(lexer->tokens)) {
        usize open_brace_end =
            lex_token_end_offset(lexer, &lexer->tokens[open_brace_token]);
        format_skip_block_comments_before_offset(
            lexer, &comment_index, open_brace_end);
    }

    usize previous_field_end_offset = 0;
    bool  have_previous_field       = false;

    for (u32 i = 0; i < plex->field_count; ++i) {
        const CstPlexField* field = &cst->plex_fields[plex->first_field + i];
        string field_name = field->embedded || field->bit_field_group
                                ? s("")
                                : lex_symbol(lexer, field->symbol_handle);
        usize  field_start_offset = lexer->tokens[field->token_index].offset;
        usize  group_start_offset = field_start_offset;
        if (comment_index < array_count(lexer->comments) &&
            lexer->comments[comment_index].offset < field_start_offset) {
            group_start_offset = lexer->comments[comment_index].offset;
        }
        if (have_previous_field &&
            format_has_blank_line_between_offsets(
                lexer->source, previous_field_end_offset, group_start_offset)) {
            sb_append_char(sb, '\n');
        }
        format_emit_block_comments_before_token(sb,
                                                lexer,
                                                &comment_index,
                                                field->token_index,
                                                indent_level + 1,
                                                NULL);
        format_emit_indent(sb, indent_level + 1);
        if (field->bit_field_group) {
            format_emit_expr(sb, cst, lexer, field->type_node_index, 0);
            sb_append_cstr(sb, " {\n");
            usize max_bit_name = 0;
            for (u32 bit = 0; bit < field->bit_field_count; ++bit) {
                const CstPlexBitField* bit_field =
                    &cst->plex_bit_fields[field->first_bit_field + bit];
                usize width = lex_symbol(lexer, bit_field->symbol_handle).count;
                if (width > max_bit_name) {
                    max_bit_name = width;
                }
            }
            usize max_bit_lhs = max_bit_name;
            for (u32 bit = 0; bit < field->bit_field_count; ++bit) {
                const CstPlexBitField* bit_field =
                    &cst->plex_bit_fields[field->first_bit_field + bit];
                if (bit_field->type_node_index == U32_MAX) {
                    continue;
                }
                usize width = max_bit_name + 1 +
                              format_rendered_expr_width(
                                  cst, lexer, bit_field->type_node_index, 0);
                if (width > max_bit_lhs) {
                    max_bit_lhs = width;
                }
            }
            for (u32 bit = 0; bit < field->bit_field_count; ++bit) {
                const CstPlexBitField* bit_field =
                    &cst->plex_bit_fields[field->first_bit_field + bit];
                format_emit_block_comments_before_token(sb,
                                                        lexer,
                                                        &comment_index,
                                                        bit_field->token_index,
                                                        indent_level + 2,
                                                        NULL);
                format_emit_indent(sb, indent_level + 2);
                string name = lex_symbol(lexer, bit_field->symbol_handle);
                sb_append_string(sb, name);
                usize lhs_width = name.count;
                if (bit_field->type_node_index != U32_MAX) {
                    for (usize pad = name.count; pad <= max_bit_name; ++pad) {
                        sb_append_char(sb, ' ');
                    }
                    format_emit_expr(
                        sb, cst, lexer, bit_field->type_node_index, 0);
                    lhs_width = max_bit_name + 1 +
                                format_rendered_expr_width(
                                    cst, lexer, bit_field->type_node_index, 0);
                }
                for (usize pad = lhs_width; pad < max_bit_lhs; ++pad) {
                    sb_append_char(sb, ' ');
                }
                sb_append_cstr(sb, " : ");
                format_emit_expr(
                    sb, cst, lexer, bit_field->width_node_index, 0);
                if (!format_emit_trailing_comment_for_node(
                        sb,
                        cst,
                        lexer,
                        bit_field->width_node_index,
                        &comment_index)) {
                    sb_append_char(sb, '\n');
                }
            }
            format_emit_indent(sb, indent_level + 1);
            sb_append_char(sb, '}');
            sb_append_char(sb, '\n');
            previous_field_end_offset = field_end_offsets[i];
            have_previous_field       = true;
            continue;
        } else if (field->embedded) {
            if (lexer->tokens[field->token_index].kind == TK_use) {
                sb_append_cstr(sb, "use ");
            }
        } else {
            sb_append_string(sb, field_name);
            for (usize pad = field_name.count; pad <= max_field_width; ++pad) {
                sb_append_char(sb, ' ');
            }
        }
        if (field->embedded &&
            lexer->tokens[field->token_index].kind != TK_use) {
            format_emit_type_plex_multiline(
                sb, cst, lexer, field->type_node_index, indent_level + 1);
            u32 close =
                format_node_end_token_index(cst, lexer, field->type_node_index);
            format_skip_block_comments_before_offset(
                lexer,
                &comment_index,
                lex_token_end_offset(lexer, &lexer->tokens[close]));
        } else {
            format_emit_expr(sb, cst, lexer, field->type_node_index, 0);
        }
        usize field_end_offset = field_end_offsets[i];
        if (field_has_comments[i]) {
            usize before_offset = lexer->source.source.count;
            if (i + 1 < plex->field_count) {
                const CstPlexField* next_field =
                    &cst->plex_fields[plex->first_field + i + 1];
                before_offset = lexer->tokens[next_field->token_index].offset;
            }
            u32    first_comment_index = field_comment_indices[i];
            string comment_text =
                format_merged_trailing_comment_text(lexer,
                                                    first_comment_index,
                                                    field_comment_columns[i],
                                                    before_offset,
                                                    &comment_index);
            format_emit_trailing_comment_text_aligned(sb,
                                                      comment_text,
                                                      field_comment_columns[i],
                                                      field_code_widths[i]);
            format_mark_comment_range_emitted(first_comment_index,
                                              comment_index);
            if (comment_index > first_comment_index &&
                comment_index <= array_count(lexer->comments)) {
                field_end_offset =
                    lexer->comments[comment_index - 1].end_offset;
            }
        } else {
            sb_append_char(sb, '\n');
        }
        previous_field_end_offset = field_end_offset;
        have_previous_field       = true;
    }
    u32   close_token  = format_node_end_token_index(cst, lexer, node_index);
    usize close_offset = lexer->tokens[close_token].offset;
    format_emit_block_comments_before_offset(
        sb, lexer, &comment_index, close_offset, indent_level + 1, NULL);
    format_emit_indent(sb, indent_level);
    sb_append_char(sb, '}');
    array_free(field_start_offsets);
    array_free(field_code_widths);
    array_free(field_end_offsets);
    array_free(field_has_comments);
    array_free(field_comment_indices);
    array_free(field_comment_columns);
}

internal bool format_collect_aligned_statement(Arena*       arena,
                                               const Cst*   cst,
                                               const Lexer* lexer,
                                               u32          node_index,
                                               FormatAlignedStatement* out_stmt)
{
    const CstNode* node = &cst->nodes[node_index];
    if (node->kind == CK_Variable) {
        const CstNode* payload = &cst->nodes[node->b];
        string         type    = {0};
        string         value   = {0};

        if (payload->kind == CK_AnnotatedValue) {
            if (cst->nodes[payload->a].kind == CK_TypePlex ||
                cst->nodes[payload->a].kind == CK_TypeEnum) {
                return false;
            }
            type = format_render_expr_to_string(arena, cst, lexer, payload->a);
            value =
                format_render_value_to_string(arena, cst, lexer, payload->b);
            const CstNode* value_payload = &cst->nodes[payload->b];
            bool           is_multiline_string_value =
                value_payload->kind == CK_StringLiteral ||
                value_payload->kind == CK_StringConcat;
            if (!is_multiline_string_value &&
                format_string_has_newline(value)) {
                return false;
            }
        } else if (payload->kind == CK_ZeroInit) {
            type = format_render_expr_to_string(arena, cst, lexer, payload->a);
        } else if (payload->kind == CK_Undefined) {
            type  = format_render_expr_to_string(arena, cst, lexer, payload->a);
            value = s("undefined");
        } else if (format_node_kind_is_type_syntax(payload->kind)) {
            type = format_render_expr_to_string(arena, cst, lexer, node->b);
        } else {
            if (!format_statement_is_single_line(cst, lexer, node_index) &&
                payload->kind != CK_StringLiteral &&
                !format_expr_has_multiline_plex(cst, lexer, node->b)) {
                return false;
            }
            value = format_render_value_to_string(arena, cst, lexer, node->b);
            if (format_string_has_newline(value)) {
                return false;
            }
        }

        *out_stmt = (FormatAlignedStatement){
            .node_index = node_index,
            .value_node_index =
                payload->kind == CK_AnnotatedValue ? payload->b : node->b,
            .symbol    = lex_symbol(lexer, cst_get_symbol(node)),
            .type      = type,
            .value     = value,
            .is_bind   = false,
            .has_value = payload->kind != CK_ZeroInit &&
                         !format_node_kind_is_type_syntax(payload->kind),
            .is_public = (node->flags & CNF_Public) != 0,
            .uses_standard_single_line = payload->kind != CK_AnnotatedValue &&
                                         payload->kind != CK_ZeroInit &&
                                         payload->kind != CK_Undefined,
        };
        return true;
    }

    if (node->kind == CK_Bind) {
        const CstNode* payload       = &cst->nodes[node->b];
        string         type          = {0};
        string         value         = {0};
        const CstNode* value_payload = payload;

        if (payload->kind == CK_AnnotatedValue) {
            if (cst->nodes[payload->a].kind == CK_TypePlex ||
                cst->nodes[payload->a].kind == CK_TypeEnum) {
                return false;
            }
            type = format_render_expr_to_string(arena, cst, lexer, payload->a);
            value_payload = &cst->nodes[payload->b];
            value         = (value_payload->kind == CK_StringLiteral ||
                             value_payload->kind == CK_StringConcat)
                                ? format_render_value_to_string(
                                      arena, cst, lexer, payload->b)
                                : format_render_expr_to_string(
                                      arena, cst, lexer, payload->b);
        } else if (format_node_is_value_constant_payload(payload)) {
            value = format_render_value_to_string(arena, cst, lexer, node->b);
        } else {
            return false;
        }

        if (!format_node_is_value_constant_payload(value_payload)) {
            return false;
        }
        bool is_multiline_string_value =
            value_payload->kind == CK_StringLiteral ||
            value_payload->kind == CK_StringConcat;
        if (!is_multiline_string_value && format_string_has_newline(value)) {
            return false;
        }

        *out_stmt = (FormatAlignedStatement){
            .node_index       = node_index,
            .value_node_index = (u32)(value_payload - cst->nodes),
            .symbol           = lex_symbol(lexer, cst_get_symbol(node)),
            .type             = type,
            .value            = value,
            .is_bind          = true,
            .has_value        = true,
            .is_public        = (node->flags & CNF_Public) != 0,
            .uses_standard_single_line = payload->kind != CK_AnnotatedValue &&
                                         payload->kind != CK_TypeFn,
        };
        return true;
    }

    if (node->kind == CK_Assign) {
        if (!format_statement_is_single_line(cst, lexer, node_index)) {
            return false;
        }

        *out_stmt = (FormatAlignedStatement){
            .node_index       = node_index,
            .value_node_index = U32_MAX,
            .symbol = format_render_expr_to_string(arena, cst, lexer, node->a),
            .op     = format_assignment_operator(lexer, node),
            .value  = format_render_expr_to_string(arena, cst, lexer, node->b),
            .is_assignment             = true,
            .has_value                 = true,
            .uses_standard_single_line = true,
        };
        return true;
    }

    return false;
}

internal void format_owner_set_lowest(Array(u32) owners, u32 node, u32 owner)
{
    if (node < array_count(owners) && owner < owners[node]) {
        owners[node] = owner;
    }
}

internal void format_owner_set_later(Array(u32) owners, u32 node, u32 owner)
{
    if (node < array_count(owners) && owner > node && owners[node] == U32_MAX) {
        owners[node] = owner;
    }
}

internal void format_owners_build(const Cst* cst, FormatOwners* out_owners)
{
    *out_owners     = (FormatOwners){0};
    out_owners->cst = cst;
    u32 node_count  = (u32)array_count(cst->nodes);
    array_requires_size(out_owners->block_owner, node_count);
    array_requires_size(out_owners->for_item_owner, node_count);
    array_requires_size(out_owners->bind_owner, node_count);
    array_requires_size(out_owners->later_owner, node_count);
    for (u32 i = 0; i < node_count; ++i) {
        out_owners->block_owner[i]    = U32_MAX;
        out_owners->for_item_owner[i] = U32_MAX;
        out_owners->bind_owner[i]     = U32_MAX;
        out_owners->later_owner[i]    = U32_MAX;
    }

    // Owners are visited in ascending order, so the first owner recorded for
    // a node is its lowest.
    for (u32 owner_index = 0; owner_index < node_count; ++owner_index) {
        const CstNode* owner = &cst->nodes[owner_index];
        Array(u32) blocks    = out_owners->block_owner;
        Array(u32) later     = out_owners->later_owner;

        if (owner->kind == CK_For) {
            const CstForInfo* for_info = &cst->fors[owner->a];
            format_owner_set_lowest(blocks, owner->b, owner_index);
            format_owner_set_lowest(
                blocks, for_info->else_block_index, owner_index);
            for (u32 item = 0; item < for_info->init_count; ++item) {
                format_owner_set_lowest(
                    out_owners->for_item_owner,
                    cst->for_items[for_info->first_init + item],
                    owner_index);
            }
            for (u32 item = 0; item < for_info->update_count; ++item) {
                format_owner_set_lowest(
                    out_owners->for_item_owner,
                    cst->for_items[for_info->first_update + item],
                    owner_index);
            }
        }
        if (owner->kind == CK_ExprBlock) {
            format_owner_set_lowest(blocks, owner->a, owner_index);
        }
        if (owner->kind == CK_On) {
            const CstOnInfo* on = &cst->ons[owner->b];
            for (u32 branch_index = 0; branch_index < on->branch_count;
                 ++branch_index) {
                format_owner_set_lowest(
                    blocks,
                    cst->on_branches[on->first_branch + branch_index]
                        .expr_node_index,
                    owner_index);
            }
        }
        if (owner->kind == CK_TopOn) {
            format_owner_set_lowest(
                blocks, cst->top_ons[owner->a].body_node_index, owner_index);
        }
        if (owner->kind == CK_Test || owner->kind == CK_FnBlock) {
            format_owner_set_lowest(blocks, owner->b, owner_index);
        }
        if (owner->kind == CK_Bind) {
            u32 value_node_index = owner->b;
            if (cst->nodes[value_node_index].kind == CK_AnnotatedValue) {
                value_node_index = cst->nodes[value_node_index].b;
            }
            if (cst->nodes[value_node_index].kind == CK_FnBlock) {
                u32 body = cst->nodes[value_node_index].b;
                format_owner_set_lowest(blocks, body, owner_index);
                format_owner_set_lowest(
                    out_owners->bind_owner, body, owner_index);
            }
        }

        // Later owners: the statement-level owners checked after node_index.
        if (owner->kind == CK_Return || owner->kind == CK_ReturnExpr ||
            owner->kind == CK_Defer) {
            format_owner_set_later(later, owner->a, owner_index);
        }
        if (cst_node_is_binding_like(owner)) {
            const CstNode* payload = &cst->nodes[owner->b];
            format_owner_set_later(later, owner->b, owner_index);
            if (payload->kind == CK_AnnotatedValue) {
                format_owner_set_later(later, payload->b, owner_index);
            }
            continue;
        }
        if (owner->kind == CK_For || owner->kind == CK_Test ||
            owner->kind == CK_FnBlock) {
            format_owner_set_later(later, owner->b, owner_index);
        }
        if (owner->kind == CK_ExprBlock || owner->kind == CK_Statement) {
            format_owner_set_later(later, owner->a, owner_index);
        }
        if (owner->kind == CK_On) {
            const CstOnInfo* on = &cst->ons[owner->b];
            for (u32 branch_index = 0; branch_index < on->branch_count;
                 ++branch_index) {
                format_owner_set_later(
                    later,
                    cst->on_branches[on->first_branch + branch_index]
                        .expr_node_index,
                    owner_index);
            }
        }
        if (owner->kind == CK_TopOn) {
            format_owner_set_later(
                later, cst->top_ons[owner->a].body_node_index, owner_index);
        }
        if (owner->kind == CK_Call) {
            const CstCallInfo* call = &cst->calls[owner->b];
            for (u32 arg_index = 0; arg_index < call->arg_count; ++arg_index) {
                format_owner_set_later(
                    later,
                    cst->call_args[call->first_arg + arg_index],
                    owner_index);
            }
        }
    }
}

internal void format_owners_build_enclosing(const Cst*    cst,
                                            FormatOwners* out_owners)
{
    u32 node_count = (u32)array_count(cst->nodes);
    array_requires_size(out_owners->enclosing_start, node_count + 1);
    for (u32 i = 0; i <= node_count; ++i) {
        out_owners->enclosing_start[i] = 0;
    }
    for (u32 i = 0; i < node_count; ++i) {
        const CstNode* block = &cst->nodes[i];
        if (block->kind != CK_Block) {
            continue;
        }
        for (u32 n = block->a; n < block->b && n < node_count; ++n) {
            out_owners->enclosing_start[n + 1]++;
        }
    }
    for (u32 i = 0; i < node_count; ++i) {
        out_owners->enclosing_start[i + 1] += out_owners->enclosing_start[i];
    }

    Array(u32) fill = NULL;
    array_requires_size(fill, node_count);
    for (u32 i = 0; i < node_count; ++i) {
        fill[i] = out_owners->enclosing_start[i];
    }
    array_requires_size(out_owners->enclosing,
                        out_owners->enclosing_start[node_count]);
    for (u32 i = 0; i < node_count; ++i) {
        const CstNode* block = &cst->nodes[i];
        if (block->kind != CK_Block) {
            continue;
        }
        for (u32 n = block->a; n < block->b && n < node_count; ++n) {
            out_owners->enclosing[fill[n]++] = i;
        }
    }
    array_free(fill);
}

internal void format_owners_done(FormatOwners* owners)
{
    array_free(owners->block_owner);
    array_free(owners->for_item_owner);
    array_free(owners->bind_owner);
    array_free(owners->later_owner);
    array_free(owners->enclosing_start);
    array_free(owners->enclosing);
    *owners = (FormatOwners){0};
}

// format_node_is_owned_by_later_statement using the owner tables: each owner
// scan below becomes a lookup of the lowest qualifying owner index.
internal bool
format_node_is_owned_by_later_statement_indexed(const Cst*          cst,
                                                const FormatOwners* owners,
                                                u32                 node_index,
                                                u32                 end,
                                                u32 current_block)
{
    if (node_index >= array_count(cst->nodes)) {
        return false;
    }
    if (cst->nodes[node_index].kind == CK_Block &&
        owners->block_owner[node_index] < end) {
        return true;
    }
    if (owners->for_item_owner[node_index] < end ||
        owners->bind_owner[node_index] < end) {
        return true;
    }

    for (u32 b = owners->enclosing_start[node_index];
         b < owners->enclosing_start[node_index + 1];
         ++b) {
        u32            i     = owners->enclosing[b];
        const CstNode* block = &cst->nodes[i];
        if (i >= end || i == current_block) {
            continue;
        }
        if (current_block < array_count(cst->nodes)) {
            const CstNode* current = &cst->nodes[current_block];
            if (current->kind == CK_Block && block->a <= current_block &&
                current_block < block->b && current->a <= node_index &&
                node_index < current->b) {
                continue;
            }
        }
        if (owners->block_owner[i] < end || owners->for_item_owner[i] < end) {
            return true;
        }
    }

    return owners->later_owner[node_index] < end;
}

internal bool format_node_is_owned_by_later_statement(const Cst* cst,
                                                      u32        node_index,
                                                      u32        end,
                                                      u32        current_block)
{
    if (g_format_owners != NULL && g_format_owners->cst == cst) {
        return format_node_is_owned_by_later_statement_indexed(
            cst, g_format_owners, node_index, end, current_block);
    }

    if (cst->nodes[node_index].kind == CK_Block) {
        for (u32 owner_index = 0; owner_index < end; ++owner_index) {
            const CstNode* owner = &cst->nodes[owner_index];
            if (owner->kind == CK_For &&
                (owner->b == node_index ||
                 cst->fors[owner->a].else_block_index == node_index)) {
                return true;
            }
            if (owner->kind == CK_ExprBlock && owner->a == node_index) {
                return true;
            }
            if (owner->kind == CK_On) {
                const CstOnInfo* on = &cst->ons[owner->b];
                for (u32 branch_index = 0; branch_index < on->branch_count;
                     ++branch_index) {
                    const CstOnBranch* branch =
                        &cst->on_branches[on->first_branch + branch_index];
                    if (branch->expr_node_index == node_index) {
                        return true;
                    }
                }
            }
            if (owner->kind == CK_TopOn &&
                cst->top_ons[owner->a].body_node_index == node_index) {
                return true;
            }
            if (owner->kind == CK_Test && owner->b == node_index) {
                return true;
            }
            if (owner->kind == CK_FnBlock && owner->b == node_index) {
                return true;
            }
            if (owner->kind == CK_Bind) {
                u32 value_node_index = owner->b;
                if (cst->nodes[value_node_index].kind == CK_AnnotatedValue) {
                    value_node_index = cst->nodes[value_node_index].b;
                }
                if (cst->nodes[value_node_index].kind == CK_FnBlock &&
                    cst->nodes[value_node_index].b == node_index) {
                    return true;
                }
            }
        }
    }

    for (u32 owner_index = 0; owner_index < end; ++owner_index) {
        const CstNode* owner = &cst->nodes[owner_index];
        if (owner->kind != CK_For) {
            continue;
        }
        const CstForInfo* for_info = &cst->fors[owner->a];
        for (u32 item = 0; item < for_info->init_count; ++item) {
            if (cst->for_items[for_info->first_init + item] == node_index) {
                return true;
            }
        }
        for (u32 item = 0; item < for_info->update_count; ++item) {
            if (cst->for_items[for_info->first_update + item] == node_index) {
                return true;
            }
        }
    }

    for (u32 owner_index = 0; owner_index < end; ++owner_index) {
        const CstNode* owner = &cst->nodes[owner_index];
        if (owner->kind != CK_Bind) {
            continue;
        }

        u32 value_node_index = owner->b;
        if (cst->nodes[value_node_index].kind == CK_AnnotatedValue) {
            value_node_index = cst->nodes[value_node_index].b;
        }
        if (cst->nodes[value_node_index].kind == CK_FnBlock &&
            cst->nodes[value_node_index].b == node_index) {
            return true;
        }
    }

    for (u32 i = 0; i < end; ++i) {
        const CstNode* block = &cst->nodes[i];
        if (i == current_block || block->kind != CK_Block ||
            !(block->a <= node_index && node_index < block->b)) {
            continue;
        }
        if (current_block < array_count(cst->nodes)) {
            const CstNode* current = &cst->nodes[current_block];
            if (current->kind == CK_Block && block->a <= current_block &&
                current_block < block->b && current->a <= node_index &&
                node_index < current->b) {
                continue;
            }
        }
        for (u32 owner_index = 0; owner_index < end; ++owner_index) {
            const CstNode* owner = &cst->nodes[owner_index];
            if (owner->kind == CK_For &&
                (owner->b == i || cst->fors[owner->a].else_block_index == i)) {
                return true;
            }
            if (owner->kind == CK_For) {
                const CstForInfo* for_info = &cst->fors[owner->a];
                for (u32 item = 0; item < for_info->init_count; ++item) {
                    if (cst->for_items[for_info->first_init + item] == i) {
                        return true;
                    }
                }
                for (u32 item = 0; item < for_info->update_count; ++item) {
                    if (cst->for_items[for_info->first_update + item] == i) {
                        return true;
                    }
                }
            }
            if (owner->kind == CK_ExprBlock && owner->a == i) {
                return true;
            }
            if (owner->kind == CK_On) {
                const CstOnInfo* on = &cst->ons[owner->b];
                for (u32 branch_index = 0; branch_index < on->branch_count;
                     ++branch_index) {
                    const CstOnBranch* branch =
                        &cst->on_branches[on->first_branch + branch_index];
                    if (branch->expr_node_index == i) {
                        return true;
                    }
                }
            }
            if (owner->kind == CK_TopOn &&
                cst->top_ons[owner->a].body_node_index == i) {
                return true;
            }
            if (owner->kind == CK_Test && owner->b == i) {
                return true;
            }
            if (owner->kind == CK_FnBlock && owner->b == i) {
                return true;
            }
            if (owner->kind == CK_Bind) {
                u32 value_node_index = owner->b;
                if (cst->nodes[value_node_index].kind == CK_AnnotatedValue) {
                    value_node_index = cst->nodes[value_node_index].b;
                }
                if (cst->nodes[value_node_index].kind == CK_FnBlock &&
                    cst->nodes[value_node_index].b == i) {
                    return true;
                }
            }
        }
    }

    for (u32 i = node_index + 1; i < end; ++i) {
        const CstNode* node = &cst->nodes[i];
        if ((node->kind == CK_Return || node->kind == CK_ReturnExpr ||
             node->kind == CK_Defer) &&
            node->a == node_index) {
            return true;
        }
        if (cst_node_is_binding_like(node)) {
            const CstNode* payload = &cst->nodes[node->b];
            if (node->b == node_index) {
                return true;
            }
            if (payload->kind == CK_AnnotatedValue &&
                payload->b == node_index) {
                return true;
            }
            continue;
        }
        if (node->kind == CK_For && node->b == node_index) {
            return true;
        }
        if (node->kind == CK_ExprBlock && node->a == node_index) {
            return true;
        }
        if (node->kind == CK_On) {
            const CstOnInfo* on = &cst->ons[node->b];
            for (u32 branch_index = 0; branch_index < on->branch_count;
                 ++branch_index) {
                const CstOnBranch* branch =
                    &cst->on_branches[on->first_branch + branch_index];
                if (branch->expr_node_index == node_index) {
                    return true;
                }
            }
        }
        if (node->kind == CK_TopOn &&
            cst->top_ons[node->a].body_node_index == node_index) {
            return true;
        }
        if (node->kind == CK_Test && node->b == node_index) {
            return true;
        }
        if (node->kind == CK_FnBlock && node->b == node_index) {
            return true;
        }
        if (node->kind == CK_Call) {
            const CstCallInfo* call = &cst->calls[node->b];
            for (u32 arg_index = 0; arg_index < call->arg_count; ++arg_index) {
                if (cst->call_args[call->first_arg + arg_index] == node_index) {
                    return true;
                }
            }
        }
        if (node->kind == CK_Statement && node->a == node_index) {
            return true;
        }
    }

    return false;
}

internal u32 format_next_block_statement(const Cst* cst,
                                         u32        start,
                                         u32        end,
                                         u32        current_block)
{
    for (u32 i = start; i < end; ++i) {
        if (cst_node_is_block_statement(&cst->nodes[i]) &&
            !format_node_is_owned_by_later_statement(
                cst, i, end, current_block)) {
            return i;
        }
    }

    return U32_MAX;
}

internal bool format_block_single_return_expr(const Cst*   cst,
                                              const Lexer* lexer,
                                              u32          block_node_index,
                                              u32*         out_expr_node_index)
{
    if (block_node_index >= array_count(cst->nodes) ||
        cst->nodes[block_node_index].kind != CK_Block) {
        return false;
    }
    const CstNode* block = &cst->nodes[block_node_index];
    u32            statement =
        format_next_block_statement(cst, block->a, block->b, block_node_index);
    if (statement == U32_MAX || cst->nodes[statement].kind != CK_Return ||
        cst->nodes[statement].a == U32_MAX ||
        format_next_block_statement(
            cst, statement + 1, block->b, block_node_index) != U32_MAX) {
        return false;
    }

    usize open_end =
        lex_token_end_offset(lexer, &lexer->tokens[block->token_index]);
    u32 close_token = format_node_end_token_index(cst, lexer, block_node_index);
    usize close_offset = lexer->tokens[close_token].offset;
    for (u32 i = 0; i < array_count(lexer->comments); ++i) {
        if (lexer->comments[i].offset >= open_end &&
            lexer->comments[i].offset < close_offset) {
            return false;
        }
    }

    *out_expr_node_index = cst->nodes[statement].a;
    return true;
}

internal u32 format_collapsible_expr_block_index(const Cst*   cst,
                                                 const Lexer* lexer,
                                                 u32          expr_node_index)
{
    if (expr_node_index >= array_count(cst->nodes)) {
        return U32_MAX;
    }
    const CstNode* expr = &cst->nodes[expr_node_index];
    if (expr->kind == CK_Block) {
        return expr_node_index;
    }
    if (expr->kind == CK_ExprBlock && expr->b == U32_MAX &&
        lexer->tokens[expr->token_index].kind == TK_LBrace) {
        return expr->a;
    }
    return U32_MAX;
}

internal bool format_fn_block_shorthand_expr(const Cst*   cst,
                                             const Lexer* lexer,
                                             u32          fn_node_index,
                                             u32*         out_expr_node_index)
{
    if (fn_node_index >= array_count(cst->nodes) ||
        cst->nodes[fn_node_index].kind != CK_FnBlock) {
        return false;
    }
    const CstNode* fn          = &cst->nodes[fn_node_index];
    u32            return_expr = U32_MAX;
    if (!format_block_single_return_expr(cst, lexer, fn->b, &return_expr)) {
        return false;
    }
    if (!format_node_is_single_line(cst, lexer, return_expr)) {
        return false;
    }
    if (format_node_is_block_form_on(cst, return_expr) ||
        format_node_renders_multiline_on_expr(cst, return_expr)) {
        return false;
    }

    const CstFnSignature* signature = &cst->fn_signatures[fn->a];
    // Formatting has no semantic type information. Even a typed expression
    // may need widening or wrapping to match the declared return type.
    if (signature->return_type_node_index != U32_MAX) {
        return false;
    }

    u32 close_token = format_node_end_token_index(cst, lexer, fn->b);
    if (close_token + 1 < array_count(lexer->tokens)) {
        TokenKind next = lexer->tokens[close_token + 1].kind;
        bool      unbound_symbol =
            next == TK_Symbol &&
            (close_token + 3 >= array_count(lexer->tokens) ||
             lexer->tokens[close_token + 2].kind != TK_Colon ||
             lexer->tokens[close_token + 3].kind != TK_Colon);
        if (next == TK_on || unbound_symbol) {
            return false;
        }
    }

    *out_expr_node_index = return_expr;
    return true;
}

internal bool format_collect_guard_return(const Cst*   cst,
                                          const Lexer* lexer,
                                          Arena*       arena,
                                          u32          statement_node_index,
                                          string*      out_condition,
                                          string*      out_return_expr)
{
    if (statement_node_index >= array_count(cst->nodes)) {
        return false;
    }
    const CstNode* statement = &cst->nodes[statement_node_index];
    if (statement->kind != CK_Statement ||
        format_node_has_trailing_comment(cst, lexer, statement_node_index)) {
        return false;
    }
    const CstNode* expr = &cst->nodes[statement->a];
    if (expr->kind != CK_On) {
        return false;
    }
    const CstOnInfo* on = &cst->ons[expr->b];
    if (on->kind != COK_Bool || on->branch_count != 1) {
        return false;
    }
    const CstOnBranch* branch = &cst->on_branches[on->first_branch];
    // Aligned guard rendering only carries condition and return text. An
    // extraction binder must stay in the general on emitter.
    if (branch->binder_symbol_handle != U32_MAX) {
        return false;
    }
    u32 block_index = format_collapsible_expr_block_index(
        cst, lexer, branch->expr_node_index);
    u32 return_expr = U32_MAX;
    if (block_index != U32_MAX) {
        if (!format_block_single_return_expr(
                cst, lexer, block_index, &return_expr)) {
            return false;
        }
    } else {
        const CstNode* branch_expr = &cst->nodes[branch->expr_node_index];
        if (branch_expr->kind != CK_ReturnExpr || branch_expr->a == U32_MAX) {
            return false;
        }
        return_expr = branch_expr->a;
    }
    if (!format_node_is_single_line(cst, lexer, expr->a) ||
        !format_node_is_single_line(cst, lexer, return_expr)) {
        return false;
    }

    string condition = format_render_expr_to_string(arena, cst, lexer, expr->a);
    string value = format_render_expr_to_string(arena, cst, lexer, return_expr);
    if (format_string_has_newline(condition) ||
        format_string_has_newline(value)) {
        return false;
    }
    *out_condition   = condition;
    *out_return_expr = value;
    return true;
}

internal bool format_aligned_statements_same_family(FormatAlignedStatement a,
                                                    FormatAlignedStatement b)
{
    if (a.is_assignment || b.is_assignment) {
        return a.is_assignment && b.is_assignment;
    }
    return true;
}

internal usize format_string_last_line_width(string text)
{
    usize width = 0;
    for (usize i = 0; i < text.count; ++i) {
        if (text.data[i] == '\n') {
            width = 0;
        } else {
            width++;
        }
    }
    return width;
}

internal bool format_find_wrappable_infix_operator(string value,
                                                   usize  start,
                                                   usize* out_op_start,
                                                   usize* out_op_end)
{
    for (usize i = start; i + 2 < value.count; ++i) {
        if (value.data[i] != ' ') {
            continue;
        }
        usize op_start = i + 1;
        usize op_end   = op_start;
        while (op_end < value.count &&
               (value.data[op_end] == '|' || value.data[op_end] == '&' ||
                value.data[op_end] == '~' || value.data[op_end] == '+' ||
                value.data[op_end] == '-' || value.data[op_end] == '*' ||
                value.data[op_end] == '/' || value.data[op_end] == '%' ||
                value.data[op_end] == '<' || value.data[op_end] == '>' ||
                value.data[op_end] == '=' || value.data[op_end] == '!')) {
            op_end++;
        }
        if (op_end == op_start || op_end >= value.count ||
            value.data[op_end] != ' ') {
            continue;
        }
        *out_op_start = op_start;
        *out_op_end   = op_end;
        return true;
    }
    return false;
}

internal bool format_emit_wrapped_infix_value(StringBuilder* sb,
                                              string         value,
                                              usize          first_column,
                                              usize  continuation_column,
                                              usize* out_current_column)
{
    if (format_string_has_newline(value)) {
        return false;
    }

    usize first_op_start = 0;
    usize first_op_end   = 0;
    if (!format_find_wrappable_infix_operator(
            value, 0, &first_op_start, &first_op_end)) {
        return false;
    }

    usize cursor      = 0;
    usize line_column = first_column;

    while (cursor < value.count) {
        usize next_op_start = 0;
        usize next_op_end   = 0;
        bool  has_next_op   = format_find_wrappable_infix_operator(
            value, cursor, &next_op_start, &next_op_end);
        usize segment_end = has_next_op ? next_op_start - 1 : value.count;
        while (segment_end > cursor && value.data[segment_end - 1] == ' ') {
            segment_end--;
        }
        if (segment_end <= cursor) {
            return false;
        }

        usize segment_width = segment_end - cursor;
        if (line_column + segment_width > FORMAT_WRAP_WIDTH &&
            line_column > first_column) {
            sb_append_char(sb, '\n');
            format_emit_spaces(sb, continuation_column);
            line_column = continuation_column;
            continue;
        }

        sb_append_string(
            sb, string_from(value.data + cursor, segment_end - cursor));
        line_column += segment_width;

        if (!has_next_op) {
            break;
        }

        usize following_start = next_op_end + 1;
        usize following_end   = value.count;
        usize ignored_start   = 0;
        usize ignored_end     = 0;
        if (format_find_wrappable_infix_operator(
                value, following_start, &ignored_start, &ignored_end)) {
            following_end = ignored_start - 1;
        }
        while (following_end > following_start &&
               value.data[following_end - 1] == ' ') {
            following_end--;
        }

        usize op_width        = next_op_end - next_op_start;
        usize following_width = following_end > following_start
                                    ? following_end - following_start
                                    : 0;
        usize op_piece_width  = 1 + op_width + 1;
        if (line_column + op_piece_width + following_width >
            FORMAT_WRAP_WIDTH) {
            sb_append_char(sb, '\n');
            format_emit_spaces(sb, continuation_column);
            sb_append_string(sb,
                             string_from(value.data + next_op_start,
                                         next_op_end - next_op_start));
            sb_append_char(sb, ' ');
            line_column = continuation_column + op_width + 1;
        } else {
            sb_append_char(sb, ' ');
            sb_append_string(sb,
                             string_from(value.data + next_op_start,
                                         next_op_end - next_op_start));
            sb_append_char(sb, ' ');
            line_column += op_piece_width;
        }
        cursor = following_start;
    }

    *out_current_column = line_column;
    return true;
}

internal bool format_aligned_statement_node_value_prefers_multiline(
    const Cst* cst, const FormatAlignedStatement* stmt)
{
    if (stmt->value_node_index >= array_count(cst->nodes) ||
        cst->nodes[stmt->value_node_index].kind != CK_TypeFn) {
        return false;
    }

    u32 signature_index = cst->nodes[stmt->value_node_index].a;
    return signature_index < array_count(cst->fn_signatures) &&
           cst->fn_signatures[signature_index].param_count >= 4;
}

internal bool format_aligned_statement_value_is_multiline_string(
    const FormatAlignedStatement* stmt)
{
    return stmt->value.count >= 4 && stmt->value.data[0] == '"' &&
           stmt->value.data[1] == '"' && stmt->value.data[2] == '"' &&
           stmt->value.data[3] == '\n';
}

internal usize format_multiline_string_delimiter_indent(string value)
{
    if (value.count < 3) {
        return 0;
    }

    usize line_start = value.count;
    while (line_start > 0 && value.data[line_start - 1] != '\n') {
        line_start--;
    }

    usize indent = 0;
    while (line_start + indent < value.count &&
           value.data[line_start + indent] == ' ') {
        indent++;
    }
    return indent;
}

internal usize format_emit_multiline_string_value_at_indent(StringBuilder* sb,
                                                            string value,
                                                            usize  indent)
{
    usize delimiter_indent = format_multiline_string_delimiter_indent(value);
    usize line_start       = 0;
    usize current_column   = indent;
    while (line_start <= value.count) {
        usize line_end = line_start;
        while (line_end < value.count && value.data[line_end] != '\n') {
            line_end++;
        }

        usize content_start = line_start;
        if (line_start > 0) {
            usize stripped = 0;
            while (stripped < delimiter_indent && content_start < line_end &&
                   value.data[content_start] == ' ') {
                content_start++;
                stripped++;
            }
        }

        format_emit_spaces(sb, indent);
        sb_append_string(
            sb,
            string_from(value.data + content_start, line_end - content_start));
        current_column = indent + line_end - content_start;

        if (line_end >= value.count) {
            break;
        }
        sb_append_char(sb, '\n');
        line_start = line_end + 1;
    }

    return current_column;
}

internal bool
format_emit_multiline_string_node_after_operator(StringBuilder* sb,
                                                 const Cst*     cst,
                                                 const Lexer*   lexer,
                                                 u32            node_index,
                                                 usize          indent,
                                                 usize*         out_column)
{
    Arena arena = {0};
    arena_init(&arena);
    string value =
        format_render_value_to_string(&arena, cst, lexer, node_index);
    if (!format_aligned_statement_value_is_multiline_string(
            &(FormatAlignedStatement){.value = value})) {
        arena_done(&arena);
        return false;
    }

    sb_append_char(sb, '\n');
    usize column =
        format_emit_multiline_string_value_at_indent(sb, value, indent);
    if (out_column) {
        *out_column = column;
    }
    arena_done(&arena);
    return true;
}

internal bool
format_emit_aligned_statement_node_value(StringBuilder*                sb,
                                         const Cst*                    cst,
                                         const Lexer*                  lexer,
                                         const FormatAlignedStatement* stmt,
                                         usize* out_current_column)
{
    if (stmt->value_node_index < array_count(cst->nodes) &&
        (cst->nodes[stmt->value_node_index].kind == CK_Plex ||
         cst->nodes[stmt->value_node_index].kind == CK_PlexUpdate)) {
        if (format_plex_literal_fits_single_line(
                cst,
                lexer,
                stmt->value_node_index,
                format_sb_current_column(sb))) {
            format_emit_expr(sb, cst, lexer, stmt->value_node_index, 0);
        } else {
            format_emit_plex_literal_multiline(sb,
                                               cst,
                                               lexer,
                                               stmt->value_node_index,
                                               g_format_expr_indent_level);
        }
        *out_current_column = format_sb_current_column(sb);
        return true;
    }
    if (stmt->value_node_index >= array_count(cst->nodes) ||
        cst->nodes[stmt->value_node_index].kind != CK_TypeFn) {
        return false;
    }

    u32 signature_index = cst->nodes[stmt->value_node_index].a;
    if (format_aligned_statement_node_value_prefers_multiline(cst, stmt)) {
        format_emit_fn_signature_multiline(
            sb, cst, lexer, signature_index, true);
    } else {
        format_emit_expr(sb, cst, lexer, stmt->value_node_index, 0);
    }
    *out_current_column = format_sb_current_column(sb);
    return true;
}

internal void
format_emit_aligned_statement_group(StringBuilder*                sb,
                                    const Cst*                    cst,
                                    const Lexer*                  lexer,
                                    const FormatAlignedStatement* stmts,
                                    u32                           stmt_count,
                                    u32                           indent_level,
                                    u32*                          comment_index)
{
    u32 saved_expr_indent      = g_format_expr_indent_level;
    g_format_expr_indent_level = indent_level;
    usize max_symbol_width     = 0;
    usize max_type_width       = 0;
    for (u32 i = 0; i < stmt_count; ++i) {
        usize symbol_width =
            stmts[i].symbol.count + (stmts[i].is_public ? 4 : 0);
        if (symbol_width > max_symbol_width) {
            max_symbol_width = symbol_width;
        }
        if (stmts[i].type.count > max_type_width) {
            max_type_width = stmts[i].type.count;
        }
    }
    bool has_type_column = max_type_width > 0;

    for (u32 i = 0; i < stmt_count; ++i) {
        usize current_column = (usize)indent_level * 4;
        format_emit_indent(sb, indent_level);
        if (stmts[i].is_public) {
            sb_append_cstr(sb, "pub ");
        }
        sb_append_string(sb, stmts[i].symbol);
        usize symbol_width =
            stmts[i].symbol.count + (stmts[i].is_public ? 4 : 0);
        for (usize pad = symbol_width; pad < max_symbol_width; ++pad) {
            sb_append_char(sb, ' ');
        }
        current_column += max_symbol_width;

        if (stmts[i].is_assignment) {
            sb_append_char(sb, ' ');
            sb_append_string(sb, stmts[i].op);
            sb_append_char(sb, ' ');
            sb_append_string(sb, stmts[i].value);
            current_column += 2 + stmts[i].op.count + stmts[i].value.count;
        } else if (!has_type_column) {
            if (stmts[i].is_bind) {
                usize value_start_width =
                    (usize)indent_level * 4 + max_symbol_width + 4;
                bool force_multiline =
                    format_aligned_statement_node_value_prefers_multiline(
                        cst, &stmts[i]);
                if (force_multiline) {
                    sb_append_cstr(sb, " :: ");
                    if (!format_emit_aligned_statement_node_value(
                            sb, cst, lexer, &stmts[i], &current_column)) {
                        sb_append_string(sb, stmts[i].value);
                        current_column =
                            value_start_width + stmts[i].value.count;
                    }
                } else if (format_aligned_statement_value_is_multiline_string(
                               &stmts[i])) {
                    sb_append_cstr(sb, " ::\n");
                    current_column =
                        format_emit_multiline_string_value_at_indent(
                            sb, stmts[i].value, ((usize)indent_level + 1) * 4);
                } else if (value_start_width + stmts[i].value.count <=
                           FORMAT_WRAP_WIDTH) {
                    sb_append_cstr(sb, " :: ");
                    sb_append_string(sb, stmts[i].value);
                    current_column = value_start_width + stmts[i].value.count;
                } else {
                    sb_append_cstr(sb, " ::");
                    sb_append_char(sb, '\n');
                    format_emit_spaces(sb, value_start_width);
                    if (!format_emit_aligned_statement_node_value(
                            sb, cst, lexer, &stmts[i], &current_column)) {
                        sb_append_string(sb, stmts[i].value);
                        current_column =
                            value_start_width +
                            format_string_last_line_width(stmts[i].value);
                    }
                }
            } else {
                sb_append_cstr(sb, " := ");
                if (!format_emit_aligned_statement_node_value(
                        sb, cst, lexer, &stmts[i], &current_column)) {
                    sb_append_string(sb, stmts[i].value);
                    current_column += 4 + stmts[i].value.count;
                }
            }
        } else {
            usize value_start_width =
                (usize)indent_level * 4 + max_symbol_width + max_type_width + 6;
            if (stmts[i].type.count == 0 &&
                stmts[i].uses_standard_single_line) {
                if (stmts[i].is_bind) {
                    format_emit_spaces(sb, max_type_width + 4);
                    sb_append_cstr(sb, ":: ");
                    current_column = value_start_width + 1;
                } else {
                    sb_append_cstr(sb, " : ");
                    format_emit_spaces(sb, max_type_width + 1);
                    sb_append_cstr(sb, "= ");
                    current_column = value_start_width;
                }
                sb_append_string(sb, stmts[i].value);
                current_column += stmts[i].value.count;
                goto aligned_statement_done;
            }

            sb_append_cstr(sb, " : ");
            sb_append_string(sb, stmts[i].type);
            if (!stmts[i].has_value) {
                sb_append_char(sb, '\n');
                continue;
            }
            for (usize pad = stmts[i].type.count; pad <= max_type_width;
                 ++pad) {
                sb_append_char(sb, ' ');
            }
            current_column += 3 + max_type_width + 1;
            bool force_multiline =
                format_aligned_statement_node_value_prefers_multiline(
                    cst, &stmts[i]);
            if (force_multiline) {
                sb_append_char(sb, stmts[i].is_bind ? ':' : '=');
                sb_append_char(sb, ' ');
                if (!format_emit_aligned_statement_node_value(
                        sb, cst, lexer, &stmts[i], &current_column)) {
                    sb_append_string(sb, stmts[i].value);
                    current_column = value_start_width + stmts[i].value.count;
                }
            } else if (!format_string_has_newline(stmts[i].value) &&
                       value_start_width + stmts[i].value.count <=
                           FORMAT_WRAP_WIDTH) {
                sb_append_char(sb, stmts[i].is_bind ? ':' : '=');
                sb_append_char(sb, ' ');
                sb_append_string(sb, stmts[i].value);
                current_column = value_start_width + stmts[i].value.count;
            } else {
                sb_append_char(sb, stmts[i].is_bind ? ':' : '=');
                usize first_op_start = 0;
                usize first_op_end   = 0;
                if (format_aligned_statement_value_is_multiline_string(
                        &stmts[i])) {
                    sb_append_char(sb, '\n');
                    current_column =
                        format_emit_multiline_string_value_at_indent(
                            sb, stmts[i].value, ((usize)indent_level + 1) * 4);
                } else if (!format_string_has_newline(stmts[i].value) &&
                           format_find_wrappable_infix_operator(
                               stmts[i].value,
                               0,
                               &first_op_start,
                               &first_op_end)) {
                    sb_append_char(sb, ' ');
                    bool wrapped =
                        format_emit_wrapped_infix_value(sb,
                                                        stmts[i].value,
                                                        value_start_width,
                                                        value_start_width + 4,
                                                        &current_column);
                    ASSERT(wrapped, "Expected infix value to wrap");
                    UNUSED(wrapped);
                    goto aligned_statement_done;
                } else {
                    sb_append_char(sb, '\n');
                    format_emit_spaces(sb, value_start_width);
                    if (!format_emit_aligned_statement_node_value(
                            sb, cst, lexer, &stmts[i], &current_column)) {
                        sb_append_string(sb, stmts[i].value);
                        current_column =
                            value_start_width +
                            format_string_last_line_width(stmts[i].value);
                    }
                }
            }
        }

    aligned_statement_done:
        u32 trailing_comment_index = U32_MAX;
        if (comment_index &&
            format_find_trailing_comment_index_after_offset(
                lexer->source,
                lexer,
                lex_token_end_offset(lexer,
                                     &lexer->tokens[format_node_end_token_index(
                                         cst, lexer, stmts[i].node_index)]),
                &trailing_comment_index) &&
            trailing_comment_index >= *comment_index) {
            LexerComment comment = lexer->comments[trailing_comment_index];
            format_emit_trailing_comment_text_aligned(
                sb, comment.text, current_column + 2, current_column);
            format_mark_comment_index_emitted(trailing_comment_index);
            *comment_index = trailing_comment_index + 1;
        } else {
            sb_append_char(sb, '\n');
        }
    }
    g_format_expr_indent_level = saved_expr_indent;
}

internal void format_emit_fn_signature_prefix(StringBuilder*        sb,
                                              const Cst*            cst,
                                              const Lexer*          lexer,
                                              const CstFnSignature* signature)
{
    sb_append_cstr(sb, "fn");
    if (signature->generic_params_index != U32_MAX) {
        const CstGenericParams* generic =
            &cst->generic_params[signature->generic_params_index];
        sb_append_cstr(sb, " [");
        for (u32 i = 0; i < generic->symbol_count; ++i) {
            if (i > 0) {
                sb_append_cstr(sb, ", ");
            }
            sb_append_string(
                sb,
                lex_symbol(
                    lexer,
                    cst->generic_param_symbols[generic->first_symbol + i]));
        }
        sb_append_char(sb, ']');
    }
}

internal void format_emit_where_constraints_at_indent(StringBuilder* sb,
                                                      const Cst*     cst,
                                                      const Lexer*   lexer,
                                                      u32   first_constraint,
                                                      u32   constraint_count,
                                                      usize indent)
{
    if (constraint_count == 0) {
        return;
    }

    usize name_width = 0;
    if (constraint_count > 1) {
        for (u32 i = 0; i < constraint_count; ++i) {
            const CstWhereConstraint* constraint =
                &cst->where_constraints[first_constraint + i];
            usize name_count =
                lex_symbol(lexer, constraint->param_symbol).count;
            if (name_count > name_width) {
                name_width = name_count;
            }
        }
    }

    sb_append_char(sb, '\n');
    format_emit_spaces(sb, indent);
    sb_append_cstr(sb, "where ");
    for (u32 i = 0; i < constraint_count; ++i) {
        if (i > 0) {
            sb_append_cstr(sb, ",\n");
            format_emit_spaces(sb, indent + 6);
        }
        const CstWhereConstraint* constraint =
            &cst->where_constraints[first_constraint + i];
        string name = lex_symbol(lexer, constraint->param_symbol);
        sb_append_string(sb, name);
        for (usize pad = name.count; pad < name_width; ++pad) {
            sb_append_char(sb, ' ');
        }
        sb_append_cstr(sb, ": ");
        format_emit_expr(sb, cst, lexer, constraint->trait_type_node_index, 0);
    }
}

internal void format_emit_where_constraints(StringBuilder* sb,
                                            const Cst*     cst,
                                            const Lexer*   lexer,
                                            u32            first_constraint,
                                            u32            constraint_count)
{
    format_emit_where_constraints_at_indent(sb,
                                            cst,
                                            lexer,
                                            first_constraint,
                                            constraint_count,
                                            format_sb_current_line_indent(sb));
}

internal void format_emit_fn_param(StringBuilder*  sb,
                                   const Cst*      cst,
                                   const Lexer*    lexer,
                                   const CstParam* param)
{
    if (param->symbol_handle != U32_MAX) {
        sb_append_string(sb, lex_symbol(lexer, param->symbol_handle));
        sb_append_cstr(sb, param->compile_time ? " :: " : ": ");
    }
    format_emit_expr(sb, cst, lexer, param->type_node_index, 0);
    if (param->default_node_index != U32_MAX) {
        sb_append_cstr(sb, " = ");
        format_emit_expr(sb, cst, lexer, param->default_node_index, 0);
    }
}

internal usize format_fn_signature_param_name_width(
    const Cst* cst, const Lexer* lexer, const CstFnSignature* signature)
{
    if (signature->param_count <= 1) {
        return 0;
    }

    usize name_width = 0;
    for (u32 i = 0; i < signature->param_count; ++i) {
        const CstParam* param = &cst->params[signature->first_param + i];
        if (param->symbol_handle == U32_MAX) {
            continue;
        }
        usize name_count = lex_symbol(lexer, param->symbol_handle).count;
        if (name_count > name_width) {
            name_width = name_count;
        }
    }
    return name_width;
}

internal void format_emit_fn_param_aligned(StringBuilder*  sb,
                                           const Cst*      cst,
                                           const Lexer*    lexer,
                                           const CstParam* param,
                                           usize           name_width)
{
    if (param->symbol_handle == U32_MAX || name_width == 0) {
        format_emit_fn_param(sb, cst, lexer, param);
        return;
    }

    string name = lex_symbol(lexer, param->symbol_handle);
    sb_append_string(sb, name);
    for (usize pad = name.count; pad <= name_width; ++pad) {
        sb_append_char(sb, ' ');
    }
    sb_append_cstr(sb, param->compile_time ? ":: " : ": ");
    format_emit_expr(sb, cst, lexer, param->type_node_index, 0);
    if (param->default_node_index != U32_MAX) {
        sb_append_cstr(sb, " = ");
        format_emit_expr(sb, cst, lexer, param->default_node_index, 0);
    }
}

internal void format_emit_fn_signature_one_line(StringBuilder*        sb,
                                                const Cst*            cst,
                                                const Lexer*          lexer,
                                                const CstFnSignature* signature,
                                                bool include_return_type)
{
    format_emit_fn_signature_prefix(sb, cst, lexer, signature);
    sb_append_cstr(sb, " (");
    for (u32 i = 0; i < signature->param_count; ++i) {
        if (i > 0) {
            sb_append_cstr(sb, ", ");
        }

        const CstParam* param = &cst->params[signature->first_param + i];
        format_emit_fn_param(sb, cst, lexer, param);
    }
    if (signature->is_varargs) {
        if (signature->param_count > 0) {
            sb_append_cstr(sb, ", ");
        }
        if (signature->named_varargs) {
            sb_append_string(sb, lex_symbol(lexer, signature->varargs_symbol));
            sb_append_cstr(sb, ": ");
        }
        sb_append_cstr(sb, "...");
    }
    sb_append_char(sb, ')');

    if (include_return_type && signature->return_type_node_index != U32_MAX) {
        sb_append_cstr(sb, " -> ");
        format_emit_expr(sb, cst, lexer, signature->return_type_node_index, 0);
    }
    format_emit_where_constraints_at_indent(sb,
                                            cst,
                                            lexer,
                                            signature->first_constraint,
                                            signature->constraint_count,
                                            0);
}

internal void format_emit_fn_signature(StringBuilder* sb,
                                       const Cst*     cst,
                                       const Lexer*   lexer,
                                       u32            signature_index,
                                       bool           include_return_type)
{
    const CstFnSignature* signature = &cst->fn_signatures[signature_index];

    usize start_indent              = format_sb_current_line_indent(sb);
    Arena temp_arena                = {0};
    arena_init(&temp_arena);
    StringBuilder single_line = {0};
    sb_init(&single_line, &temp_arena);
    format_emit_fn_signature_one_line(
        &single_line, cst, lexer, signature, include_return_type);

    usize start_column = format_sb_current_column(sb);
    if (signature->param_count == 0 ||
        start_column + single_line.size <= FORMAT_WRAP_WIDTH) {
        sb_append_string(sb, sb_to_string(&single_line));
        arena_done(&temp_arena);
        return;
    }

    format_emit_fn_signature_prefix(sb, cst, lexer, signature);
    sb_append_cstr(sb, " (");
    usize param_column = format_sb_current_column(sb);
    usize name_width =
        format_fn_signature_param_name_width(cst, lexer, signature);
    for (u32 i = 0; i < signature->param_count; ++i) {
        if (i > 0) {
            sb_append_cstr(sb, ",\n");
            format_emit_spaces(sb, param_column);
        }
        const CstParam* param = &cst->params[signature->first_param + i];
        format_emit_fn_param_aligned(sb, cst, lexer, param, name_width);
    }
    if (signature->is_varargs) {
        if (signature->param_count > 0) {
            sb_append_cstr(sb, ",\n");
            format_emit_spaces(sb, param_column);
        }
        if (signature->named_varargs) {
            sb_append_string(sb, lex_symbol(lexer, signature->varargs_symbol));
            sb_append_cstr(sb, ": ");
        }
        sb_append_cstr(sb, "...");
    }
    sb_append_char(sb, ')');

    if (include_return_type && signature->return_type_node_index != U32_MAX) {
        sb_append_cstr(sb, " -> ");
        format_emit_expr(sb, cst, lexer, signature->return_type_node_index, 0);
    }
    format_emit_where_constraints_at_indent(sb,
                                            cst,
                                            lexer,
                                            signature->first_constraint,
                                            signature->constraint_count,
                                            start_indent);

    arena_done(&temp_arena);
}

internal void format_emit_fn_signature_multiline(StringBuilder* sb,
                                                 const Cst*     cst,
                                                 const Lexer*   lexer,
                                                 u32            signature_index,
                                                 bool include_return_type)
{
    const CstFnSignature* signature    = &cst->fn_signatures[signature_index];
    usize                 start_indent = format_sb_current_line_indent(sb);

    format_emit_fn_signature_prefix(sb, cst, lexer, signature);
    sb_append_cstr(sb, " (");
    usize param_column = format_sb_current_column(sb);
    usize name_width =
        format_fn_signature_param_name_width(cst, lexer, signature);
    for (u32 i = 0; i < signature->param_count; ++i) {
        if (i > 0) {
            sb_append_cstr(sb, ",\n");
            format_emit_spaces(sb, param_column);
        }
        const CstParam* param = &cst->params[signature->first_param + i];
        format_emit_fn_param_aligned(sb, cst, lexer, param, name_width);
    }
    if (signature->is_varargs) {
        if (signature->param_count > 0) {
            sb_append_cstr(sb, ",\n");
            format_emit_spaces(sb, param_column);
        }
        if (signature->named_varargs) {
            sb_append_string(sb, lex_symbol(lexer, signature->varargs_symbol));
            sb_append_cstr(sb, ": ");
        }
        sb_append_cstr(sb, "...");
    }
    sb_append_char(sb, ')');

    if (include_return_type && signature->return_type_node_index != U32_MAX) {
        sb_append_cstr(sb, " -> ");
        format_emit_expr(sb, cst, lexer, signature->return_type_node_index, 0);
    }
    format_emit_where_constraints_at_indent(sb,
                                            cst,
                                            lexer,
                                            signature->first_constraint,
                                            signature->constraint_count,
                                            start_indent);
}

typedef struct {
    usize bind_prefix_width;
    usize foreign_name_width;
} FormatFfiEntryWidths;

internal usize format_ffi_entry_bind_prefix_width(const Cst*   cst,
                                                  const Lexer* lexer,
                                                  u32          ffi_info_index)
{
    const CstFfiInfo* ffi = &cst->ffi_infos[ffi_info_index];
    if (ffi->foreign_symbol_handle == ffi->symbol_handle) {
        return 0;
    }
    usize width = lex_symbol(lexer, ffi->symbol_handle).count;
    if (ffi->flags & CNF_Public) {
        width += 4;
    }
    return width;
}

internal void format_emit_ffi_entry_prefix(StringBuilder*       sb,
                                           const Cst*           cst,
                                           const Lexer*         lexer,
                                           u32                  ffi_info_index,
                                           FormatFfiEntryWidths widths)
{
    const CstFfiInfo* ffi  = &cst->ffi_infos[ffi_info_index];
    string            name = lex_symbol(lexer, ffi->symbol_handle);
    string foreign_name    = lex_symbol(lexer, ffi->foreign_symbol_handle);
    bool   is_renamed      = ffi->foreign_symbol_handle != ffi->symbol_handle;
    usize  prefix_width    = name.count;
    if (ffi->flags & CNF_Public) {
        sb_append_cstr(sb, "pub ");
        prefix_width += 4;
    }
    if (is_renamed) {
        sb_append_string(sb, name);
        for (usize pad = prefix_width; pad <= widths.bind_prefix_width; ++pad) {
            sb_append_char(sb, ' ');
        }
        sb_append_cstr(sb, ":: ");
        sb_append_string(sb, foreign_name);
    } else if (widths.bind_prefix_width > 0) {
        usize public_prefix_width = (ffi->flags & CNF_Public) ? 4 : 0;
        for (usize pad = public_prefix_width; pad <= widths.bind_prefix_width;
             ++pad) {
            sb_append_char(sb, ' ');
        }
        format_emit_spaces(sb, 3);
        sb_append_string(sb, foreign_name);
    } else {
        sb_append_string(sb, name);
    }
    for (usize pad = foreign_name.count; pad <= widths.foreign_name_width;
         ++pad) {
        sb_append_char(sb, ' ');
    }
    sb_append_char(sb, '(');
}

internal void format_emit_ffi_entry_one_line(StringBuilder* sb,
                                             const Cst*     cst,
                                             const Lexer*   lexer,
                                             u32            ffi_info_index,
                                             FormatFfiEntryWidths widths)
{
    const CstFfiInfo*     ffi       = &cst->ffi_infos[ffi_info_index];
    const CstFnSignature* signature = &cst->fn_signatures[ffi->signature_index];

    format_emit_ffi_entry_prefix(sb, cst, lexer, ffi_info_index, widths);
    for (u32 i = 0; i < signature->param_count; ++i) {
        if (i > 0) {
            sb_append_cstr(sb, ", ");
        }
        const CstParam* param = &cst->params[signature->first_param + i];
        format_emit_fn_param(sb, cst, lexer, param);
    }
    if (signature->is_varargs) {
        if (signature->param_count > 0) {
            sb_append_cstr(sb, ", ");
        }
        if (signature->named_varargs) {
            sb_append_string(sb, lex_symbol(lexer, signature->varargs_symbol));
            sb_append_cstr(sb, ": ");
        }
        sb_append_cstr(sb, "...");
    }
    sb_append_char(sb, ')');
    if (signature->return_type_node_index != U32_MAX) {
        sb_append_cstr(sb, " -> ");
        format_emit_expr(sb, cst, lexer, signature->return_type_node_index, 0);
    }
}

internal void format_emit_ffi_entry(StringBuilder*       sb,
                                    const Cst*           cst,
                                    const Lexer*         lexer,
                                    u32                  ffi_info_index,
                                    FormatFfiEntryWidths widths)
{
    const CstFfiInfo*     ffi       = &cst->ffi_infos[ffi_info_index];
    const CstFnSignature* signature = &cst->fn_signatures[ffi->signature_index];

    Arena temp_arena                = {0};
    arena_init(&temp_arena);
    StringBuilder single_line = {0};
    sb_init(&single_line, &temp_arena);
    format_emit_ffi_entry_one_line(
        &single_line, cst, lexer, ffi_info_index, widths);

    usize start_column = format_sb_current_column(sb);
    if (signature->param_count == 0 ||
        start_column + single_line.size <= FORMAT_WRAP_WIDTH) {
        sb_append_string(sb, sb_to_string(&single_line));
        arena_done(&temp_arena);
        return;
    }

    format_emit_ffi_entry_prefix(sb, cst, lexer, ffi_info_index, widths);
    usize param_column = format_sb_current_column(sb);
    usize param_name_width =
        format_fn_signature_param_name_width(cst, lexer, signature);
    for (u32 i = 0; i < signature->param_count; ++i) {
        if (i > 0) {
            sb_append_cstr(sb, ",\n");
            format_emit_spaces(sb, param_column);
        }
        const CstParam* param = &cst->params[signature->first_param + i];
        format_emit_fn_param_aligned(sb, cst, lexer, param, param_name_width);
    }
    if (signature->is_varargs) {
        if (signature->param_count > 0) {
            sb_append_cstr(sb, ",\n");
            format_emit_spaces(sb, param_column);
        }
        if (signature->named_varargs) {
            sb_append_string(sb, lex_symbol(lexer, signature->varargs_symbol));
            sb_append_cstr(sb, ": ");
        }
        sb_append_cstr(sb, "...");
    }
    sb_append_char(sb, ')');
    if (signature->return_type_node_index != U32_MAX) {
        sb_append_cstr(sb, " -> ");
        format_emit_expr(sb, cst, lexer, signature->return_type_node_index, 0);
    }

    arena_done(&temp_arena);
}

internal void format_emit_ffi_signature_tail(StringBuilder* sb,
                                             const Cst*     cst,
                                             const Lexer*   lexer,
                                             u32            signature_index)
{
    const CstFnSignature* signature = &cst->fn_signatures[signature_index];
    sb_append_char(sb, '(');
    for (u32 i = 0; i < signature->param_count; ++i) {
        if (i > 0) {
            sb_append_cstr(sb, ", ");
        }
        const CstParam* param = &cst->params[signature->first_param + i];
        format_emit_fn_param(sb, cst, lexer, param);
    }
    if (signature->is_varargs) {
        if (signature->param_count > 0) {
            sb_append_cstr(sb, ", ");
        }
        if (signature->named_varargs) {
            sb_append_string(sb, lex_symbol(lexer, signature->varargs_symbol));
            sb_append_cstr(sb, ": ");
        }
        sb_append_cstr(sb, "...");
    }
    sb_append_char(sb, ')');
    if (signature->return_type_node_index != U32_MAX) {
        sb_append_cstr(sb, " -> ");
        format_emit_expr(sb, cst, lexer, signature->return_type_node_index, 0);
    }
}

internal void format_emit_ffi_def(StringBuilder* sb,
                                  const Cst*     cst,
                                  const Lexer*   lexer,
                                  u32            ffi_info_index,
                                  u32            flags)
{
    const CstFfiInfo* ffi = &cst->ffi_infos[ffi_info_index];

    UNUSED(flags);
    if (ffi->library_node_index == U32_MAX) {
        sb_append_cstr(sb, "intrinsic \"");
        sb_append_string(sb, lex_symbol(lexer, ffi->foreign_symbol_handle));
        sb_append_cstr(sb, "\" ");
        format_emit_ffi_signature_tail(sb, cst, lexer, ffi->signature_index);
        return;
    }
    sb_append_cstr(sb, "ffi ");
    format_emit_expr(sb, cst, lexer, ffi->library_node_index, 0);
    sb_append_char(sb, ' ');
    format_emit_ffi_entry(
        sb,
        cst,
        lexer,
        ffi_info_index,
        (FormatFfiEntryWidths){
            .bind_prefix_width =
                format_ffi_entry_bind_prefix_width(cst, lexer, ffi_info_index),
            .foreign_name_width =
                lex_symbol(lexer, ffi->foreign_symbol_handle).count,
        });
}

internal bool format_ffi_infos_have_blank_line_between(const Cst*   cst,
                                                       const Lexer* lexer,
                                                       u32 previous_ffi_info,
                                                       u32 current_ffi_info)
{
    const CstFfiInfo* current = &cst->ffi_infos[current_ffi_info];
    if (current->token_index == 0) {
        return false;
    }

    const CstFfiInfo* previous   = &cst->ffi_infos[previous_ffi_info];
    u32 previous_end_token_index = format_fn_signature_end_token_index(
        cst, lexer, previous->token_index, previous->signature_index);
    if (previous_end_token_index >= array_count(lexer->tokens)) {
        return false;
    }

    if (format_trivia_has_blank_line_between_tokens(
            g_format_trivia, previous_end_token_index, current->token_index)) {
        return true;
    }

    usize previous_end =
        lex_token_end_offset(lexer, &lexer->tokens[previous_end_token_index]);
    usize current_start = lexer->tokens[current->token_index].offset;
    return format_has_blank_line_between_offsets(
        lexer->source, previous_end, current_start);
}

internal FormatFfiEntryWidths format_ffi_block_group_entry_widths(
    const Cst* cst, const Lexer* lexer, u32 first_ffi_info, u32 end_ffi_info)
{
    FormatFfiEntryWidths widths = {
        .bind_prefix_width  = 0,
        .foreign_name_width = 0,
    };
    for (u32 i = first_ffi_info; i < end_ffi_info; ++i) {
        usize bind_prefix_width =
            format_ffi_entry_bind_prefix_width(cst, lexer, i);
        if (bind_prefix_width > widths.bind_prefix_width) {
            widths.bind_prefix_width = bind_prefix_width;
        }
        usize foreign_name_width =
            lex_symbol(lexer, cst->ffi_infos[i].foreign_symbol_handle).count;
        if (foreign_name_width > widths.foreign_name_width) {
            widths.foreign_name_width = foreign_name_width;
        }
    }
    return widths;
}

internal void format_emit_ffi_block_group(StringBuilder* sb,
                                          const Cst*     cst,
                                          const Lexer*   lexer,
                                          u32            first_ffi_info,
                                          u32            end_ffi_info,
                                          u32            indent_level,
                                          u32*           comment_index)
{
    FormatFfiEntryWidths widths = format_ffi_block_group_entry_widths(
        cst, lexer, first_ffi_info, end_ffi_info);
    for (u32 i = first_ffi_info; i < end_ffi_info; ++i) {
        const CstFfiInfo* ffi = &cst->ffi_infos[i];
        format_emit_block_comments_before_token(
            sb, lexer, comment_index, ffi->token_index, indent_level + 1, NULL);
        format_emit_indent(sb, indent_level + 1);
        format_emit_ffi_entry(sb, cst, lexer, i, widths);
        u32 end_token = format_fn_signature_end_token_index(
            cst, lexer, ffi->token_index, ffi->signature_index);
        if (!format_emit_trailing_comment_after_token(
                sb, lexer, comment_index, end_token)) {
            sb_append_char(sb, '\n');
        }
    }
}

internal void format_emit_ffi_block(StringBuilder* sb,
                                    const Cst*     cst,
                                    const Lexer*   lexer,
                                    u32            ffi_block_info_index,
                                    u32            indent_level)
{
    const CstFfiBlockInfo* block = &cst->ffi_block_infos[ffi_block_info_index];

    sb_append_cstr(sb, "ffi ");
    format_emit_expr(sb, cst, lexer, block->library_node_index, 0);
    sb_append_cstr(sb, " {\n");

    u32 open_token = cst->nodes[block->library_node_index].token_index;
    while (open_token < array_count(lexer->tokens) &&
           lexer->tokens[open_token].kind != TK_LBrace) {
        ++open_token;
    }
    u32 close_token = format_find_matching_close_token_index(
        lexer, open_token, TK_LBrace, TK_RBrace);
    u32 comment_index = 0;
    format_skip_block_comments_before_offset(
        lexer,
        &comment_index,
        lex_token_end_offset(lexer, &lexer->tokens[open_token]));

    u32 group_start = block->first_ffi_info;
    u32 block_end   = block->first_ffi_info + block->ffi_info_count;
    for (u32 i = group_start + 1; i < block_end; ++i) {
        if (!format_ffi_infos_have_blank_line_between(cst, lexer, i - 1, i)) {
            continue;
        }
        format_emit_ffi_block_group(
            sb, cst, lexer, group_start, i, indent_level, &comment_index);
        sb_append_char(sb, '\n');
        group_start = i;
    }
    format_emit_ffi_block_group(
        sb, cst, lexer, group_start, block_end, indent_level, &comment_index);

    format_emit_block_comments_before_token(
        sb, lexer, &comment_index, close_token, indent_level + 1, NULL);
    format_emit_indent(sb, indent_level);
    sb_append_char(sb, '}');
}

internal void format_emit_mod_ref(StringBuilder* sb,
                                  const Cst*     cst,
                                  const Lexer*   lexer,
                                  u32            module_path_index)
{
    sb_append_cstr(sb, "use ");
    format_emit_module_path(sb, cst, lexer, module_path_index);
}

internal void format_emit_module_path(StringBuilder* sb,
                                      const Cst*     cst,
                                      const Lexer*   lexer,
                                      u32            module_path_index)
{
    const CstModulePath* path = &cst->module_paths[module_path_index];
    for (u32 i = 0; i < path->symbol_count; ++i) {
        if (i > 0) {
            sb_append_char(sb, '.');
        }
        sb_append_string(
            sb,
            lex_symbol(lexer,
                       cst->module_path_symbols[path->first_symbol + i]));
    }
}

internal void format_emit_top_on(StringBuilder* sb,
                                 const Cst*     cst,
                                 const Lexer*   lexer,
                                 u32            top_on_index,
                                 u32            indent_level)
{
    const CstTopOnInfo* top_on = &cst->top_ons[top_on_index];

    format_emit_indent(sb, indent_level);
    if (top_on->is_assert) {
        sb_append_cstr(sb, "assert on ");
    } else {
        sb_append_cstr(sb, "on ");
    }
    if (top_on->is_negated) {
        sb_append_char(sb, '!');
    }
    format_emit_string_literal(sb, lexer->strings[top_on->string_index], false);
    if (top_on->is_assert) {
        return;
    }
    sb_append_cstr(sb, top_on->is_statement ? " {\n" : " {\n\n");
    format_emit_block_contents(
        sb, cst, lexer, top_on->body_node_index, indent_level + 1);
    if (!top_on->is_statement) {
        sb_append_char(sb, '\n');
    }
    format_emit_indent(sb, indent_level);
    sb_append_char(sb, '}');
}

internal void format_emit_build(StringBuilder* sb,
                                const Lexer*   lexer,
                                const CstNode* node,
                                u32            indent_level)
{
    u32 depth   = indent_level;
    u32 comment = 0;
    while (comment < array_count(lexer->comments) &&
           lexer->comments[comment].offset < lexer->tokens[node->a].offset) {
        ++comment;
    }
    for (u32 i = node->a; i < node->b;) {
        const Token* token = &lexer->tokens[i];
        bool         close = token->kind == TK_RBrace;
        if (close && depth > indent_level) {
            --depth;
        }
        // Comments between a header/key and its delimiter move immediately
        // before that line; never fall back to expression spacing for paths.
        u32 comment_limit = i;
        if (!close) {
            while (comment_limit < node->b &&
                   lexer->tokens[comment_limit].kind != TK_Colon &&
                   lexer->tokens[comment_limit].kind != TK_LBrace) {
                ++comment_limit;
            }
            if (comment_limit < node->b &&
                lexer->tokens[comment_limit].kind == TK_Colon) {
                ++comment_limit;
            }
        }
        format_emit_block_comments_before_offset(
            sb,
            lexer,
            &comment,
            lexer->tokens[comment_limit].offset,
            depth,
            NULL);
        if (i != node->a) {
            format_emit_indent(sb, depth);
        }
        u32 end = i;
        if (close) {
            sb_append_char(sb, '}');
            ++i;
        } else {
            // A header ends at '{'; an entry ends after its single value.
            while (end < node->b && lexer->tokens[end].kind != TK_Colon &&
                   lexer->tokens[end].kind != TK_LBrace) {
                ++end;
            }
            if (end == node->b) {
                return;
            }
            bool header = lexer->tokens[end].kind == TK_LBrace;
            if (header) {
                for (u32 j = i; j < end; ++j) {
                    const Token* part = &lexer->tokens[j];
                    usize        stop = lex_token_end_offset(lexer, part);
                    if (j > i && lexer->tokens[j - 1].kind != TK_Bang) {
                        sb_append_char(sb, ' ');
                    }
                    sb_append_string(
                        sb,
                        (string){.data =
                                     lexer->source.source.data + part->offset,
                                 .count = stop - part->offset});
                }
                sb_append_cstr(sb, " {");
                ++depth;
                i = end + 1;
            } else {
                usize key_end = lex_token_end_offset(lexer, token);
                sb_append_string(
                    sb,
                    (string){.data  = lexer->source.source.data + token->offset,
                             .count = key_end - token->offset});
                sb_append_cstr(sb, ": ");
                i = end + 1;
                if (i >= node->b) {
                    return;
                }
                usize start = lexer->tokens[i].offset;
                usize stop  = lex_token_end_offset(lexer, &lexer->tokens[i]);
                bool  environment = lexer->tokens[i].kind == TK_Dollar;
                ++i;
                while (environment && i < node->b &&
                       lexer->tokens[i].offset == stop &&
                       lexer->tokens[i].kind != TK_RBrace) {
                    stop = lex_token_end_offset(lexer, &lexer->tokens[i++]);
                }
                sb_append_string(
                    sb,
                    (string){.data  = lexer->source.source.data + start,
                             .count = stop - start});
            }
        }
        if (i < node->b) {
            if (!format_emit_trailing_comment_after_token(
                    sb, lexer, &comment, i - 1)) {
                sb_append_char(sb, '\n');
            }
        }
    }
}

internal void format_emit_pragma(StringBuilder* sb,
                                 const Cst*     cst,
                                 const Lexer*   lexer,
                                 u32            pragma_index)
{
    const CstPragmaInfo* pragma = &cst->pragmas[pragma_index];
    sb_append_cstr(sb, "pragma ");
    sb_append_string(sb, lex_symbol(lexer, pragma->symbol_handle));
    if (pragma->param_count == 0) {
        return;
    }

    sb_append_char(sb, '(');
    for (u32 i = 0; i < pragma->param_count; ++i) {
        if (i > 0) {
            sb_append_cstr(sb, ", ");
        }
        const CstPragmaParam* param =
            &cst->pragma_params[pragma->first_param + i];
        switch (param->kind) {
        case CPPK_Integer:
            format_emit_integer_literal(sb, lexer, param->token_index);
            break;
        case CPPK_Float:
            format_emit_float_literal(sb, lexer, param->token_index);
            break;
        case CPPK_String:
            format_emit_string_literal(
                sb, lexer->strings[param->value_index], false);
            break;
        case CPPK_Bool:
            sb_append_cstr(sb, param->bool_value ? "yes" : "no");
            break;
        }
    }
    sb_append_char(sb, ')');
}

internal void format_emit_impl(StringBuilder* sb,
                               const Cst*     cst,
                               const Lexer*   lexer,
                               u32            impl_index,
                               u32            indent_level)
{
    const CstImplInfo* impl = &cst->impls[impl_index];

    format_emit_indent(sb, indent_level);
    if (impl->flags & CNF_Public) {
        sb_append_cstr(sb, "pub ");
    }
    sb_append_cstr(sb, "impl ");
    if (impl->generic_params_index != U32_MAX) {
        const CstGenericParams* generic =
            &cst->generic_params[impl->generic_params_index];
        sb_append_char(sb, '[');
        for (u32 i = 0; i < generic->symbol_count; ++i) {
            if (i > 0) {
                sb_append_cstr(sb, ", ");
            }
            sb_append_string(
                sb,
                lex_symbol(
                    lexer,
                    cst->generic_param_symbols[generic->first_symbol + i]));
        }
        sb_append_cstr(sb, "] ");
    }
    if (impl->trait_type_node_index != U32_MAX) {
        format_emit_expr(sb, cst, lexer, impl->trait_type_node_index, 0);
        sb_append_cstr(sb, " for ");
    }
    format_emit_expr(sb, cst, lexer, impl->target_type_node_index, 0);
    format_emit_where_constraints(
        sb, cst, lexer, impl->first_constraint, impl->constraint_count);
    sb_append_cstr(sb, " {\n\n");
    format_emit_block_contents(
        sb, cst, lexer, impl->body_node_index, indent_level + 1);
    sb_append_char(sb, '\n');
    format_emit_indent(sb, indent_level);
    sb_append_char(sb, '}');
}

internal void format_emit_trait_multiline(StringBuilder* sb,
                                          const Cst*     cst,
                                          const Lexer*   lexer,
                                          u32            node_index,
                                          u32            indent_level)
{
    const CstNode* trait = &cst->nodes[node_index];
    ASSERT(trait->kind == CK_Trait, "Expected trait node");
    ASSERT(trait->a < array_count(cst->trait_infos), "Expected trait info");
    const CstTraitInfo* info = &cst->trait_infos[trait->a];

    sb_append_cstr(sb, "trait");
    if (info->generic_params_index != U32_MAX) {
        const CstGenericParams* generic =
            &cst->generic_params[info->generic_params_index];
        sb_append_cstr(sb, " [");
        for (u32 i = 0; i < generic->symbol_count; ++i) {
            if (i > 0) {
                sb_append_cstr(sb, ", ");
            }
            sb_append_string(
                sb,
                lex_symbol(
                    lexer,
                    cst->generic_param_symbols[generic->first_symbol + i]));
        }
        sb_append_char(sb, ']');
    }
    if (info->self_alias_symbol != U32_MAX) {
        sb_append_cstr(sb, " for ");
        sb_append_string(sb, lex_symbol(lexer, info->self_alias_symbol));
    }
    sb_append_cstr(sb, " {\n");
    format_emit_block_contents(
        sb, cst, lexer, info->body_node_index, indent_level + 1);
    format_emit_indent(sb, indent_level);
    sb_append_char(sb, '}');
}

internal void format_emit_test(StringBuilder* sb,
                               const Cst*     cst,
                               const Lexer*   lexer,
                               u32            node_index,
                               u32            indent_level)
{
    const CstNode* test = &cst->nodes[node_index];

    format_emit_indent(sb, indent_level);
    sb_append_cstr(sb, "test");
    bool is_decl_block = test->a == U32_MAX;
    if (!is_decl_block) {
        sb_append_char(sb, ' ');
        // Test declarations require one string token for their name; unlike
        // expression strings, the label cannot use continuation syntax.
        bool saved_suppress_wrap      = g_format_suppress_string_wrap;
        g_format_suppress_string_wrap = true;
        format_emit_expr(sb, cst, lexer, test->a, 0);
        g_format_suppress_string_wrap = saved_suppress_wrap;
    }
    sb_append_cstr(sb, " {\n");
    if (is_decl_block) {
        sb_append_char(sb, '\n');
    }
    format_emit_block_contents(sb, cst, lexer, test->b, indent_level + 1);
    if (is_decl_block) {
        sb_append_char(sb, '\n');
    }
    format_emit_indent(sb, indent_level);
    sb_append_char(sb, '}');
}

internal bool format_emit_block_comments_before_offset(StringBuilder* sb,
                                                       const Lexer*   lexer,
                                                       u32*   io_comment_index,
                                                       usize  end_offset,
                                                       u32    indent_level,
                                                       usize* out_last_end)
{
    bool         emitted          = false;
    LexerComment previous_comment = {0};
    while (*io_comment_index < array_count(lexer->comments)) {
        if (format_comment_index_is_consumed(*io_comment_index)) {
            (*io_comment_index)++;
            continue;
        }
        LexerComment comment = lexer->comments[*io_comment_index];
        if (comment.offset >= end_offset) {
            break;
        }

        if (emitted && format_comments_have_blank_line_between(
                           lexer->source, previous_comment, comment)) {
            sb_append_char(sb, '\n');
        }
        format_emit_line_comment(sb, indent_level, comment.text);
        format_mark_comment_index_emitted(*io_comment_index);
        emitted          = true;
        previous_comment = comment;
        if (out_last_end) {
            *out_last_end = comment.end_offset;
        }
        (*io_comment_index)++;
    }
    return emitted;
}

internal bool format_emit_block_comments_before_token(StringBuilder* sb,
                                                      const Lexer*   lexer,
                                                      u32*   io_comment_index,
                                                      u32    token_index,
                                                      u32    indent_level,
                                                      usize* out_last_end)
{
    if (g_format_trivia == NULL || token_index >= array_count(lexer->tokens)) {
        usize end_offset = token_index < array_count(lexer->tokens)
                               ? lexer->tokens[token_index].offset
                               : lexer->source.source.count;
        return format_emit_block_comments_before_offset(sb,
                                                        lexer,
                                                        io_comment_index,
                                                        end_offset,
                                                        indent_level,
                                                        out_last_end);
    }

    u32 first_comment_index = U32_MAX;
    u32 comment_count       = 0;
    if (!format_trivia_comments_before_token(g_format_trivia,
                                             token_index,
                                             &first_comment_index,
                                             &comment_count)) {
        return format_emit_block_comments_before_offset(
            sb,
            lexer,
            io_comment_index,
            lexer->tokens[token_index].offset,
            indent_level,
            out_last_end);
    }

    u32 end_comment_index = first_comment_index + comment_count;
    if (*io_comment_index < first_comment_index) {
        return format_emit_block_comments_before_offset(
            sb,
            lexer,
            io_comment_index,
            lexer->tokens[token_index].offset,
            indent_level,
            out_last_end);
    }
    if (*io_comment_index >= end_comment_index) {
        return false;
    }

    bool         emitted          = false;
    LexerComment previous_comment = {0};
    while (*io_comment_index < end_comment_index &&
           *io_comment_index < array_count(lexer->comments)) {
        if (format_comment_index_is_consumed(*io_comment_index)) {
            (*io_comment_index)++;
            continue;
        }
        LexerComment comment = lexer->comments[*io_comment_index];
        if (emitted && format_comments_have_blank_line_between(
                           lexer->source, previous_comment, comment)) {
            sb_append_char(sb, '\n');
        }
        format_emit_line_comment(sb, indent_level, comment.text);
        format_mark_comment_index_emitted(*io_comment_index);
        emitted          = true;
        previous_comment = comment;
        if (out_last_end) {
            *out_last_end = comment.end_offset;
        }
        (*io_comment_index)++;
    }
    return emitted;
}

internal void format_skip_block_comments_before_offset(const Lexer* lexer,
                                                       u32*  io_comment_index,
                                                       usize end_offset)
{
    while (*io_comment_index < array_count(lexer->comments) &&
           lexer->comments[*io_comment_index].offset < end_offset) {
        (*io_comment_index)++;
    }
}

internal bool format_comment_is_trailing_after_offset(NerdSource   source,
                                                      usize        end_offset,
                                                      LexerComment comment)
{
    if (comment.offset < end_offset || comment.offset > source.source.count) {
        return false;
    }

    // Same line as the byte before end_offset: no newline from that byte up
    // to the comment. Counting only this gap keeps the check proportional to
    // the gap rather than the file.
    if (end_offset > 0 && source.source.data[end_offset - 1] == '\n') {
        return false;
    }

    for (usize i = end_offset; i < comment.offset && i < source.source.count;
         ++i) {
        if (source.source.data[i] != ' ' && source.source.data[i] != '\t' &&
            source.source.data[i] != '\r') {
            return false;
        }
    }
    return true;
}

internal bool format_comments_have_blank_line_between(NerdSource   source,
                                                      LexerComment previous,
                                                      LexerComment current)
{
    if (previous.end_offset > current.offset ||
        current.offset > source.source.count) {
        return false;
    }

    return format_count_newlines_between(
               source.source, previous.end_offset, current.offset) > 1;
}

internal bool format_comment_index_is_consumed(u32 comment_index)
{
    return g_format_consumed_comments != NULL &&
           comment_index < array_count(g_format_consumed_comments) &&
           g_format_consumed_comments[comment_index];
}

internal void format_mark_comment_index_emitted(u32 comment_index)
{
    if (g_format_emitted_comments == NULL ||
        comment_index >= array_count(g_format_emitted_comments)) {
        return;
    }
    g_format_emitted_comments[comment_index] = true;
}

internal void format_mark_comment_range_emitted(u32 first_comment_index,
                                                u32 end_comment_index)
{
    for (u32 comment_index = first_comment_index;
         comment_index < end_comment_index;
         ++comment_index) {
        format_mark_comment_index_emitted(comment_index);
    }
}

internal void format_mark_comment_index_consumed(u32 comment_index)
{
    if (g_format_consumed_comments == NULL ||
        comment_index >= array_count(g_format_consumed_comments)) {
        return;
    }
    g_format_consumed_comments[comment_index] = true;
    format_mark_comment_index_emitted(comment_index);
}

internal void format_mark_comment_range_consumed(u32 first_comment_index,
                                                 u32 end_comment_index)
{
    for (u32 comment_index = first_comment_index;
         comment_index < end_comment_index;
         ++comment_index) {
        format_mark_comment_index_consumed(comment_index);
    }
}

// The first token ending exactly at end_offset. Tokens are in source order
// and do not overlap, so their end offsets never decrease.
internal bool format_token_index_ending_at(const Lexer* lexer,
                                           usize        end_offset,
                                           u32*         out_token_index)
{
    u32 low  = 0;
    u32 high = (u32)array_count(lexer->tokens);
    while (low < high) {
        u32 middle = low + (high - low) / 2;
        if (lex_token_end_offset(lexer, &lexer->tokens[middle]) < end_offset) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    if (low == array_count(lexer->tokens) ||
        lex_token_end_offset(lexer, &lexer->tokens[low]) != end_offset) {
        return false;
    }
    *out_token_index = low;
    return true;
}

// Index of the first comment starting at or after offset (comments are in
// source order), or the comment count when there is none.
internal u32 format_first_comment_index_at_or_after(const Lexer* lexer,
                                                    usize        offset)
{
    u32 low  = 0;
    u32 high = (u32)array_count(lexer->comments);
    while (low < high) {
        u32 middle = low + (high - low) / 2;
        if (lexer->comments[middle].offset < offset) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

internal bool format_node_has_trailing_comment(const Cst*   cst,
                                               const Lexer* lexer,
                                               u32          node_index)
{
    u32 end_token = format_node_end_token_index(cst, lexer, node_index);
    if (format_trivia_trailing_comment_after_token(
            g_format_trivia, end_token, NULL)) {
        return true;
    }

    // Only the first comment at or after the end can trail it: a later one
    // has that comment's text between it and the end.
    usize end_offset = lex_token_end_offset(lexer, &lexer->tokens[end_token]);
    u32   i = format_first_comment_index_at_or_after(lexer, end_offset);
    return i < array_count(lexer->comments) &&
           format_comment_is_trailing_after_offset(
               lexer->source, end_offset, lexer->comments[i]);
}

internal bool format_emit_trailing_comment_by_index(StringBuilder* sb,
                                                    const Lexer*   lexer,
                                                    u32* io_comment_index,
                                                    u32  comment_index)
{
    if (comment_index >= array_count(lexer->comments) ||
        comment_index < *io_comment_index) {
        return false;
    }
    if (format_comment_index_is_consumed(comment_index)) {
        *io_comment_index = comment_index + 1;
        return false;
    }

    LexerComment comment = lexer->comments[comment_index];
    if (sb->size > 0 && sb->data[sb->size - 1] == '\n') {
        sb->data[sb->size - 1] = ' ';
        sb_append_char(sb, ' ');
    } else {
        sb_append_cstr(sb, "  ");
    }
    sb_append_cstr(sb, "--");
    sb_append_string(sb, comment.text);
    sb_append_char(sb, '\n');
    format_mark_comment_index_emitted(comment_index);
    *io_comment_index = comment_index + 1;
    return true;
}

internal bool format_emit_trailing_comment_after_token(StringBuilder* sb,
                                                       const Lexer*   lexer,
                                                       u32* io_comment_index,
                                                       u32  token_index)
{
    u32 comment_index = U32_MAX;
    if (!format_trivia_trailing_comment_after_token(
            g_format_trivia, token_index, &comment_index)) {
        return false;
    }

    return format_emit_trailing_comment_by_index(
        sb, lexer, io_comment_index, comment_index);
}

internal bool format_emit_trailing_comment_after_offset(StringBuilder* sb,
                                                        const Lexer*   lexer,
                                                        u32*  io_comment_index,
                                                        usize end_offset)
{
    u32 token_index = 0;
    if (g_format_trivia != NULL &&
        format_token_index_ending_at(lexer, end_offset, &token_index)) {
        return format_emit_trailing_comment_after_token(
            sb, lexer, io_comment_index, token_index);
    }

    while (*io_comment_index < array_count(lexer->comments) &&
           lexer->comments[*io_comment_index].offset < end_offset) {
        (*io_comment_index)++;
    }

    if (*io_comment_index >= array_count(lexer->comments)) {
        return false;
    }

    LexerComment comment = lexer->comments[*io_comment_index];
    if (!format_comment_is_trailing_after_offset(
            lexer->source, end_offset, comment)) {
        return false;
    }

    return format_emit_trailing_comment_by_index(
        sb, lexer, io_comment_index, *io_comment_index);
}

internal bool
format_find_trailing_comment_index_after_offset(NerdSource   source,
                                                const Lexer* lexer,
                                                usize        end_offset,
                                                u32*         out_comment_index)
{
    u32 token_index = 0;
    if (g_format_trivia != NULL &&
        format_token_index_ending_at(lexer, end_offset, &token_index)) {
        return format_trivia_trailing_comment_after_token(
            g_format_trivia, token_index, out_comment_index);
    }

    return format_find_trailing_comment_index_after_offset_scan(
        source, lexer, end_offset, out_comment_index);
}

internal bool
format_find_trailing_comment_index_after_offset_scan(NerdSource   source,
                                                     const Lexer* lexer,
                                                     usize        end_offset,
                                                     u32* out_comment_index)
{
    // As in format_node_has_trailing_comment, only the first comment at or
    // after the end can trail it.
    u32 i = format_first_comment_index_at_or_after(lexer, end_offset);
    if (i < array_count(lexer->comments) &&
        format_comment_is_trailing_after_offset(
            source, end_offset, lexer->comments[i])) {
        *out_comment_index = i;
        return true;
    }
    return false;
}

internal bool
format_find_attached_next_line_comment_after_offset(NerdSource   source,
                                                    const Lexer* lexer,
                                                    usize        end_offset,
                                                    usize        min_column,
                                                    u32* out_comment_index)
{
    if (end_offset > source.source.count) {
        return false;
    }

    // Lines and columns are counted from end_offset rather than the file
    // start, keeping each call proportional to the next line's length.
    usize scanned  = end_offset;
    u32   newlines = 0;
    for (u32 i = format_first_comment_index_at_or_after(lexer, end_offset + 1);
         i < array_count(lexer->comments);
         ++i) {
        LexerComment comment = lexer->comments[i];
        if (comment.offset > source.source.count) {
            return false;
        }
        for (; scanned < comment.offset; ++scanned) {
            if (source.source.data[scanned] == '\n') {
                newlines++;
            }
        }
        if (newlines > 1) {
            return false;
        }

        usize line_start = comment.offset;
        while (line_start > 0 && source.source.data[line_start - 1] != '\n') {
            line_start--;
        }
        usize comment_col = comment.offset - line_start;
        if (newlines != 1 || comment_col <= min_column) {
            continue;
        }

        bool line_prefix_is_blank = true;
        for (usize offset = line_start; offset < comment.offset; ++offset) {
            if (source.source.data[offset] != ' ' &&
                source.source.data[offset] != '\t') {
                line_prefix_is_blank = false;
                break;
            }
        }
        if (line_prefix_is_blank) {
            *out_comment_index = i;
            return true;
        }
    }
    return false;
}

internal void format_emit_trailing_comment_text_aligned(StringBuilder* sb,
                                                        string comment_text,
                                                        usize  comment_column,
                                                        usize  current_column)
{
    string text = format_trim_ascii(comment_text);
    if (comment_column <= current_column) {
        comment_column = current_column + 2;
    }

    if (text.count == 0) {
        for (usize pad = current_column; pad < comment_column; ++pad) {
            sb_append_char(sb, ' ');
        }
        sb_append_cstr(sb, "--");
        sb_append_char(sb, '\n');
        return;
    }

    usize first_prefix_width        = comment_column + 3;
    usize continuation_indent       = 4;
    usize continuation_prefix_width = comment_column + 2 + continuation_indent;
    usize first_width = FORMAT_WRAP_WIDTH > first_prefix_width
                            ? FORMAT_WRAP_WIDTH - first_prefix_width
                            : 1;
    usize continuation_width =
        FORMAT_WRAP_WIDTH > continuation_prefix_width
            ? FORMAT_WRAP_WIDTH - continuation_prefix_width
            : 1;
    for (usize pad = current_column; pad < comment_column; ++pad) {
        sb_append_char(sb, ' ');
    }
    sb_append_cstr(sb, "--");

    bool  first_line = true;
    usize cursor     = 0;
    while (cursor < text.count) {
        while (cursor < text.count && text.data[cursor] == ' ') {
            cursor++;
        }
        if (cursor >= text.count) {
            break;
        }

        usize line_width    = first_line ? first_width : continuation_width;
        usize probe         = cursor;
        usize line_len      = 0;
        usize last_word_end = cursor;
        while (probe < text.count) {
            while (probe < text.count && text.data[probe] == ' ') {
                probe++;
            }
            if (probe >= text.count) {
                break;
            }

            usize word_end = probe;
            while (word_end < text.count && text.data[word_end] != ' ') {
                word_end++;
            }

            usize word_len = word_end - probe;
            usize needed   = line_len == 0 ? word_len : line_len + 1 + word_len;
            if (line_len != 0 && needed > line_width) {
                break;
            }
            if (line_len == 0 && word_len > line_width) {
                last_word_end = word_end;
                line_len      = word_len;
                probe         = word_end;
                break;
            }

            last_word_end = word_end;
            line_len      = needed;
            probe         = word_end;
        }

        sb_append_char(sb, ' ');
        sb_append_string(
            sb, string_from(text.data + cursor, last_word_end - cursor));
        sb_append_char(sb, '\n');
        cursor = last_word_end;

        if (cursor < text.count) {
            for (usize pad = 0; pad < comment_column; ++pad) {
                sb_append_char(sb, ' ');
            }
            sb_append_cstr(sb, "--");
            for (usize pad = 0; pad < continuation_indent; ++pad) {
                sb_append_char(sb, ' ');
            }
        }
        first_line = false;
    }
}

internal string format_merged_trailing_comment_text(const Lexer* lexer,
                                                    u32   first_comment_index,
                                                    usize comment_column,
                                                    usize before_offset,
                                                    u32* out_next_comment_index)
{
    if (out_next_comment_index) {
        *out_next_comment_index = first_comment_index;
    }
    if (first_comment_index >= array_count(lexer->comments)) {
        return (string){0};
    }
    if (out_next_comment_index) {
        *out_next_comment_index = first_comment_index + 1;
    }

    Arena         arena = {0};
    StringBuilder sb    = {0};
    arena_init(&arena);
    sb_init(&sb, &arena);

    LexerComment first = lexer->comments[first_comment_index];
    sb_append_string(&sb, format_trim_ascii(first.text));

    u32 previous_line = 0;
    u32 previous_col  = 0;
    format_offset_to_line_col(
        lexer->source, first.offset, &previous_line, &previous_col);
    UNUSED(previous_col);

    for (u32 i = first_comment_index + 1; i < array_count(lexer->comments);
         ++i) {
        LexerComment comment = lexer->comments[i];
        if (comment.offset >= before_offset) {
            break;
        }

        u32 line = 0;
        u32 col  = 0;
        if (!format_offset_to_line_col(
                lexer->source, comment.offset, &line, &col)) {
            break;
        }
        string raw_text = comment.text;
        if (line != previous_line + 1 ||
            (col != comment_column && col + 1 != comment_column) ||
            raw_text.count < 4 || raw_text.data[0] != ' ' ||
            raw_text.data[1] != ' ' || raw_text.data[2] != ' ' ||
            raw_text.data[3] != ' ') {
            break;
        }

        string text = format_trim_ascii(comment.text);
        if (text.count > 0) {
            if (sb.size > 0) {
                sb_append_char(&sb, ' ');
            }
            sb_append_string(&sb, text);
        }
        previous_line = line;
        if (out_next_comment_index) {
            *out_next_comment_index = i + 1;
        }
    }

    string merged =
        string_format(&temp_arena, STRINGP, STRINGV(sb_to_string(&sb)));
    arena_done(&arena);
    return merged;
}

internal usize format_trailing_comment_group_end_offset(const Lexer* lexer,
                                                        u32 first_comment_index,
                                                        usize before_offset)
{
    if (first_comment_index >= array_count(lexer->comments)) {
        return 0;
    }

    LexerComment first = lexer->comments[first_comment_index];
    usize        end   = first.end_offset;

    u32 first_line     = 0;
    u32 first_col      = 0;
    if (!format_offset_to_line_col(
            lexer->source, first.offset, &first_line, &first_col)) {
        return end;
    }

    u32 previous_line = first_line;
    for (u32 i = first_comment_index + 1; i < array_count(lexer->comments);
         ++i) {
        LexerComment comment = lexer->comments[i];
        if (comment.offset >= before_offset) {
            break;
        }

        u32 line = 0;
        u32 col  = 0;
        if (!format_offset_to_line_col(
                lexer->source, comment.offset, &line, &col)) {
            break;
        }
        string raw_text = comment.text;
        if (line != previous_line + 1 || col != first_col ||
            raw_text.count < 4 || raw_text.data[0] != ' ' ||
            raw_text.data[1] != ' ' || raw_text.data[2] != ' ' ||
            raw_text.data[3] != ' ') {
            break;
        }

        end           = comment.end_offset;
        previous_line = line;
    }

    return end;
}

internal bool format_emit_trailing_comment_for_node(StringBuilder* sb,
                                                    const Cst*     cst,
                                                    const Lexer*   lexer,
                                                    u32            node_index,
                                                    u32* io_comment_index)
{
    u32 end_token = format_node_end_token_index(cst, lexer, node_index);
    if (format_emit_trailing_comment_after_token(
            sb, lexer, io_comment_index, end_token)) {
        return true;
    }

    usize end_offset = lex_token_end_offset(lexer, &lexer->tokens[end_token]);
    return format_emit_trailing_comment_after_offset(
        sb, lexer, io_comment_index, end_offset);
}

internal bool format_match_while_not_header(const Cst*   cst,
                                            const Lexer* lexer,
                                            u32          statement_index,
                                            u32          block_end,
                                            u32          current_block,
                                            u32* out_condition_statement,
                                            u32* out_condition_expression,
                                            u32* out_body_block)
{
    const CstNode* statement = &cst->nodes[statement_index];
    if (statement->kind != CK_Statement) {
        return false;
    }

    const CstNode* header_expr         = &cst->nodes[statement->a];
    const CstNode* while_symbol        = header_expr;
    bool           legacy_error_inject = header_expr->kind == CK_ErrorInject;
    if (legacy_error_inject) {
        while_symbol = &cst->nodes[header_expr->a];
    }
    if (while_symbol->kind != CK_SymbolRef ||
        !string_eq_cstr(lex_symbol(lexer, cst_get_symbol(while_symbol)),
                        "while")) {
        return false;
    }

    u32 condition_statement = format_next_block_statement(
        cst, statement_index + 1, block_end, current_block);
    if (condition_statement == U32_MAX ||
        cst->nodes[condition_statement].kind != CK_Statement) {
        return false;
    }

    u32 condition_expression = cst->nodes[condition_statement].a;
    if (!legacy_error_inject) {
        const CstNode* logical_not = &cst->nodes[condition_expression];
        if (logical_not->kind != CK_LogicalNot) {
            return false;
        }
        condition_expression = logical_not->a;
    }

    u32 body_block = format_next_block_statement(
        cst, condition_statement + 1, block_end, current_block);
    if (body_block == U32_MAX || cst->nodes[body_block].kind != CK_Block) {
        return false;
    }

    *out_condition_statement  = condition_statement;
    *out_condition_expression = condition_expression;
    *out_body_block           = body_block;
    return true;
}

internal bool
format_match_reversed_arena_declaration(const Cst*   cst,
                                        const Lexer* lexer,
                                        u32          statement_index,
                                        u32          block_end,
                                        u32          current_block,
                                        u32*         out_binding_statement)
{
    const CstNode* statement = &cst->nodes[statement_index];
    if (statement->kind != CK_Statement ||
        cst->nodes[statement->a].kind != CK_SymbolRef ||
        !string_eq_cstr(
            lex_symbol(lexer, cst_get_symbol(&cst->nodes[statement->a])),
            "arena")) {
        return false;
    }

    u32 binding_statement = format_next_block_statement(
        cst, statement_index + 1, block_end, current_block);
    if (binding_statement == U32_MAX ||
        cst->nodes[binding_statement].kind != CK_Statement ||
        cst->nodes[cst->nodes[binding_statement].a].kind != CK_SymbolRef) {
        return false;
    }

    usize arena_end = format_syntax_node_end_offset(
        &(FormatSyntaxContext){.cst = cst, .lexer = lexer}, statement_index);
    usize binding_start = format_syntax_node_start_offset(
        &(FormatSyntaxContext){.cst = cst, .lexer = lexer}, binding_statement);
    if (arena_end > binding_start ||
        binding_start > lexer->source.source.count ||
        format_string_has_newline(
            string_from(lexer->source.source.data + arena_end,
                        binding_start - arena_end))) {
        return false;
    }

    *out_binding_statement = binding_statement;
    return true;
}

internal void format_emit_block_contents(StringBuilder* sb,
                                         const Cst*     cst,
                                         const Lexer*   lexer,
                                         u32            block_node_index,
                                         u32            indent_level)
{
    const CstNode* block = &cst->nodes[block_node_index];
    ASSERT(block->kind == CK_Block, "Expected block node");
    FormatSyntaxContext syntax = format_syntax_context(cst, lexer);
    u32                 previous_statement_index = U32_MAX;
    Arena               align_arena              = {0};
    arena_init(&align_arena);

    u32   comment_index = 0;
    usize block_open_end =
        lex_token_end_offset(lexer, &lexer->tokens[block->token_index]);
    u32 block_close_token =
        format_node_end_token_index(cst, lexer, block_node_index);
    usize block_close_offset = lexer->tokens[block_close_token].offset;
    format_skip_block_comments_before_offset(
        lexer, &comment_index, block_open_end);

    for (u32 i = block->a; i < block->b; ++i) {
        if (!cst_node_is_block_statement(&cst->nodes[i]) ||
            format_node_is_owned_by_later_statement(
                cst, i, block->b, block_node_index)) {
            continue;
        }

        usize statement_start_offset =
            format_syntax_node_start_offset(&syntax, i);
        bool emitted_comments = false;
        if (comment_index < array_count(lexer->comments) &&
            lexer->comments[comment_index].offset < statement_start_offset) {
            if (previous_statement_index != U32_MAX) {
                usize previous_end_offset = format_syntax_node_end_offset(
                    &syntax, previous_statement_index);
                if (format_has_blank_line_between_offsets(
                        lexer->source,
                        previous_end_offset,
                        lexer->comments[comment_index].offset)) {
                    sb_append_char(sb, '\n');
                }
            }
            usize last_comment_end = 0;
            emitted_comments       = format_emit_block_comments_before_token(
                sb,
                lexer,
                &comment_index,
                cst->nodes[i].token_index,
                indent_level,
                &last_comment_end);
            if (emitted_comments &&
                format_has_blank_line_between_offsets(
                    lexer->source, last_comment_end, statement_start_offset)) {
                sb_append_char(sb, '\n');
            }
        }

        if (!emitted_comments && previous_statement_index != U32_MAX &&
            format_syntax_has_blank_line_between_nodes(
                &syntax, previous_statement_index, i)) {
            sb_append_char(sb, '\n');
        }
        if (!emitted_comments && previous_statement_index != U32_MAX &&
            format_statement_is_function_binding(cst, i) &&
            !format_statement_is_function_binding(cst,
                                                  previous_statement_index) &&
            !format_syntax_has_blank_line_between_nodes(
                &syntax, previous_statement_index, i)) {
            sb_append_char(sb, '\n');
        }

        u32 reversed_arena_binding = U32_MAX;
        if (format_match_reversed_arena_declaration(cst,
                                                    lexer,
                                                    i,
                                                    block->b,
                                                    block_node_index,
                                                    &reversed_arena_binding)) {
            format_emit_indent(sb, indent_level);
            sb_append_cstr(sb, "arena ");
            const CstNode* binding =
                &cst->nodes[cst->nodes[reversed_arena_binding].a];
            sb_append_string(sb, lex_symbol(lexer, cst_get_symbol(binding)));
            sb_append_char(sb, '\n');
            format_emit_trailing_comment_for_node(
                sb, cst, lexer, reversed_arena_binding, &comment_index);
            previous_statement_index = reversed_arena_binding;
            i = cst_block_statement_end_exclusive(cst, reversed_arena_binding) -
                1;
            continue;
        }

        u32 while_condition  = U32_MAX;
        u32 while_expression = U32_MAX;
        u32 while_body       = U32_MAX;
        if (format_match_while_not_header(cst,
                                          lexer,
                                          i,
                                          block->b,
                                          block_node_index,
                                          &while_condition,
                                          &while_expression,
                                          &while_body) &&
            !format_syntax_has_comment_between_nodes(
                &syntax, i, while_condition) &&
            !format_syntax_has_comment_between_nodes(
                &syntax, while_condition, while_body)) {
            format_emit_indent(sb, indent_level);
            sb_append_cstr(sb, "while !");
            format_emit_wrapped_call_expr_if_long(sb,
                                                  cst,
                                                  lexer,
                                                  while_expression,
                                                  (usize)indent_level * 4 + 7,
                                                  indent_level);
            sb_append_cstr(sb, " {\n");
            format_emit_block_contents(
                sb, cst, lexer, while_body, indent_level + 1);
            format_emit_indent(sb, indent_level);
            sb_append_cstr(sb, "}\n");

            previous_statement_index = while_body;
            usize while_end_offset =
                format_syntax_node_end_offset(&syntax, while_body);
            format_skip_block_comments_before_offset(
                lexer, &comment_index, while_end_offset);
            i = cst_block_statement_end_exclusive(cst, while_body) - 1;
            continue;
        }

        if (cst->nodes[i].kind == CK_Use) {
            Array(u32) use_nodes = NULL;
            u32 last_use_index   = i;
            u32 cursor           = cst_block_statement_end_exclusive(cst, i);
            array_push(use_nodes, i);
            while (true) {
                u32 next_statement = format_next_block_statement(
                    cst, cursor, block->b, block_node_index);
                if (next_statement == U32_MAX ||
                    cst->nodes[next_statement].kind != CK_Use) {
                    break;
                }
                if (format_syntax_has_comment_between_nodes(
                        &syntax, last_use_index, next_statement)) {
                    break;
                }
                array_push(use_nodes, next_statement);
                last_use_index = next_statement;
                cursor         = next_statement + 1;
            }

            bool use_run_has_trailing_comment = false;
            for (u32 use_index = 0; use_index < array_count(use_nodes);
                 ++use_index) {
                if (format_node_has_trailing_comment(
                        cst, lexer, use_nodes[use_index])) {
                    use_run_has_trailing_comment = true;
                    break;
                }
            }
            if (use_run_has_trailing_comment) {
                for (u32 use_index = 0; use_index < array_count(use_nodes);
                     ++use_index) {
                    format_emit_block_statement(
                        sb, cst, lexer, use_nodes[use_index], indent_level);
                    format_emit_trailing_comment_for_node(
                        sb, cst, lexer, use_nodes[use_index], &comment_index);
                }
                previous_statement_index = last_use_index;
                i = cst_block_statement_end_exclusive(cst, last_use_index) - 1;
                array_free(use_nodes);
                continue;
            }

            if (!format_emit_sorted_use_run(
                    sb, cst, lexer, use_nodes, indent_level)) {
                array_free(use_nodes);
                break;
            }

            previous_statement_index = last_use_index;
            i = cst_block_statement_end_exclusive(cst, last_use_index) - 1;
            usize use_end_offset =
                format_syntax_node_end_offset(&syntax, last_use_index);
            format_skip_block_comments_before_offset(
                lexer, &comment_index, use_end_offset);
            array_free(use_nodes);
            continue;
        }

        string first_guard_condition = {0};
        string first_guard_return    = {0};
        if (format_collect_guard_return(cst,
                                        lexer,
                                        &align_arena,
                                        i,
                                        &first_guard_condition,
                                        &first_guard_return)) {
            Array(u32) guard_indices       = NULL;
            Array(string) guard_conditions = NULL;
            Array(string) guard_returns    = NULL;
            array_push(guard_indices, i);
            array_push(guard_conditions, first_guard_condition);
            array_push(guard_returns, first_guard_return);

            u32   last_guard_index = i;
            u32   cursor           = i + 1;
            usize condition_width  = first_guard_condition.count;
            while (true) {
                u32 next_statement = format_next_block_statement(
                    cst, cursor, block->b, block_node_index);
                if (next_statement == U32_MAX ||
                    format_syntax_has_blank_line_between_nodes(
                        &syntax, last_guard_index, next_statement) ||
                    format_syntax_has_comment_between_nodes(
                        &syntax, last_guard_index, next_statement)) {
                    break;
                }
                string condition = {0};
                string value     = {0};
                if (!format_collect_guard_return(cst,
                                                 lexer,
                                                 &align_arena,
                                                 next_statement,
                                                 &condition,
                                                 &value)) {
                    break;
                }
                array_push(guard_indices, next_statement);
                array_push(guard_conditions, condition);
                array_push(guard_returns, value);
                condition_width  = MAX(condition_width, condition.count);
                last_guard_index = next_statement;
                cursor           = next_statement + 1;
            }

            bool fits = array_count(guard_indices) > 1;
            for (u32 guard = 0; fits && guard < array_count(guard_indices);
                 ++guard) {
                usize line_width = (usize)indent_level * 4 + 3 +
                                   condition_width + 11 +
                                   guard_returns[guard].count;
                fits             = line_width <= FORMAT_WRAP_WIDTH;
            }
            if (fits) {
                for (u32 guard = 0; guard < array_count(guard_indices);
                     ++guard) {
                    format_emit_indent(sb, indent_level);
                    sb_append_cstr(sb, "on ");
                    sb_append_string(sb, guard_conditions[guard]);
                    format_emit_spaces(
                        sb, condition_width - guard_conditions[guard].count);
                    sb_append_cstr(sb, " => return ");
                    sb_append_string(sb, guard_returns[guard]);
                    sb_append_char(sb, '\n');
                }
                previous_statement_index = last_guard_index;
                i                        = last_guard_index;
                usize guard_end_offset =
                    format_syntax_node_end_offset(&syntax, last_guard_index);
                format_skip_block_comments_before_offset(
                    lexer, &comment_index, guard_end_offset);
                array_free(guard_indices);
                array_free(guard_conditions);
                array_free(guard_returns);
                continue;
            }
            array_free(guard_indices);
            array_free(guard_conditions);
            array_free(guard_returns);
        }

        FormatAlignedStatement first_aligned = {0};
        if (format_collect_aligned_statement(
                &align_arena, cst, lexer, i, &first_aligned)) {
            Array(FormatAlignedStatement) aligned = NULL;
            array_push(aligned, first_aligned);

            u32 last_aligned_index = i;
            u32 cursor             = i + 1;
            while (true) {
                u32 next_statement = format_next_block_statement(
                    cst, cursor, block->b, block_node_index);
                if (next_statement == U32_MAX) {
                    break;
                }

                bool has_blank_line =
                    format_syntax_has_blank_line_between_nodes(
                        &syntax, last_aligned_index, next_statement);
                bool has_comment = format_syntax_has_comment_between_nodes(
                    &syntax, last_aligned_index, next_statement);
                FormatAlignedStatement next_aligned = {0};
                if (!format_collect_aligned_statement(&align_arena,
                                                      cst,
                                                      lexer,
                                                      next_statement,
                                                      &next_aligned)) {
                    break;
                }
                if (!format_aligned_statements_same_family(first_aligned,
                                                           next_aligned)) {
                    break;
                }
                if (has_blank_line) {
                    break;
                }
                if (has_comment && !format_node_has_trailing_comment(
                                       cst, lexer, last_aligned_index)) {
                    break;
                }

                array_push(aligned, next_aligned);
                last_aligned_index = next_statement;
                cursor             = next_statement + 1;
            }

            if (array_count(aligned) > 1 ||
                !aligned[0].uses_standard_single_line) {
                format_emit_aligned_statement_group(sb,
                                                    cst,
                                                    lexer,
                                                    aligned,
                                                    (u32)array_count(aligned),
                                                    indent_level,
                                                    &comment_index);
                previous_statement_index = last_aligned_index;
                i                        = last_aligned_index;
                usize aligned_end_offset =
                    format_syntax_node_end_offset(&syntax, last_aligned_index);
                format_skip_block_comments_before_offset(
                    lexer, &comment_index, aligned_end_offset);

                u32 next_statement = format_next_block_statement(
                    cst, i + 1, block->b, block_node_index);
                if (!first_aligned.is_assignment && array_count(aligned) > 1 &&
                    next_statement != U32_MAX &&
                    !format_syntax_has_blank_line_between_nodes(
                        &syntax, last_aligned_index, next_statement)) {
                    FormatAlignedStatement ignored = {0};
                    if (!format_collect_aligned_statement(&align_arena,
                                                          cst,
                                                          lexer,
                                                          next_statement,
                                                          &ignored)) {
                        sb_append_char(sb, '\n');
                    } else if (!format_aligned_statements_same_family(
                                   first_aligned, ignored)) {
                        sb_append_char(sb, '\n');
                    }
                }

                array_free(aligned);
                continue;
            }

            array_free(aligned);
        }

        format_emit_block_statement(sb, cst, lexer, i, indent_level);
        format_emit_trailing_comment_for_node(
            sb, cst, lexer, i, &comment_index);
        if (format_statement_is_function_binding(cst, i)) {
            u32 next_statement = format_next_block_statement(
                cst, i + 1, block->b, block_node_index);
            if (next_statement != U32_MAX &&
                !format_syntax_has_blank_line_between_nodes(
                    &syntax, i, next_statement)) {
                sb_append_char(sb, '\n');
            }
        }
        FormatAlignedStatement current_aligned = {0};
        if (format_collect_aligned_statement(
                &align_arena, cst, lexer, i, &current_aligned) &&
            !current_aligned.is_assignment) {
            u32 next_statement = format_next_block_statement(
                cst, i + 1, block->b, block_node_index);
            if (next_statement != U32_MAX &&
                !format_syntax_has_blank_line_between_nodes(
                    &syntax, i, next_statement)) {
                FormatAlignedStatement next_aligned = {0};
                if (format_collect_aligned_statement(&align_arena,
                                                     cst,
                                                     lexer,
                                                     next_statement,
                                                     &next_aligned) &&
                    !format_aligned_statements_same_family(current_aligned,
                                                           next_aligned)) {
                    sb_append_char(sb, '\n');
                }
            }
        }
        previous_statement_index   = i;
        usize statement_end_offset = format_syntax_node_end_offset(&syntax, i);
        format_skip_block_comments_before_offset(
            lexer, &comment_index, statement_end_offset);
        i = cst_block_statement_end_exclusive(cst, i) - 1;
    }

    if (comment_index < array_count(lexer->comments) &&
        lexer->comments[comment_index].offset < block_close_offset &&
        previous_statement_index != U32_MAX) {
        usize previous_end_offset =
            format_syntax_node_end_offset(&syntax, previous_statement_index);
        if (format_has_blank_line_between_offsets(
                lexer->source,
                previous_end_offset,
                lexer->comments[comment_index].offset)) {
            sb_append_char(sb, '\n');
        }
    }
    format_emit_block_comments_before_offset(
        sb, lexer, &comment_index, block_close_offset, indent_level, NULL);

    arena_done(&align_arena);
}

internal bool format_emit_call_with_block_on_arg(StringBuilder* sb,
                                                 const Cst*     cst,
                                                 const Lexer*   lexer,
                                                 u32            node_index,
                                                 u32            indent_level)
{
    const CstNode* node = &cst->nodes[node_index];
    if (node->kind != CK_Call) {
        return false;
    }

    const CstCallInfo* call = &cst->calls[node->b];
    if (call->arg_count != 1) {
        return false;
    }

    u32 arg_node = cst->call_args[call->first_arg];
    if (!format_node_is_block_form_on(cst, arg_node)) {
        return false;
    }

    format_emit_expr(sb, cst, lexer, node->a, 0);
    sb_append_char(sb, '(');
    format_emit_on_block_multiline(sb, cst, lexer, arg_node, indent_level);
    sb_append_char(sb, ')');
    return true;
}

internal void format_emit_for_header_item(StringBuilder* sb,
                                          const Cst*     cst,
                                          const Lexer*   lexer,
                                          u32            node_index)
{
    const CstNode* item = &cst->nodes[node_index];
    if (item->kind == CK_Variable) {
        sb_append_string(sb, lex_symbol(lexer, cst_get_symbol(item)));
        if (cst->nodes[item->b].kind == CK_AnnotatedValue ||
            cst->nodes[item->b].kind == CK_ZeroInit ||
            cst->nodes[item->b].kind == CK_Undefined) {
            sb_append_cstr(sb, ": ");
            format_emit_variable_payload(sb, cst, lexer, item->b, 0);
        } else {
            sb_append_cstr(sb, " := ");
            format_emit_expr(sb, cst, lexer, item->b, 0);
        }
        return;
    }
    if (item->kind == CK_Bind) {
        if (item->flags & CNF_Public) {
            sb_append_cstr(sb, "pub ");
        }
        sb_append_string(sb, lex_symbol(lexer, cst_get_symbol(item)));
        sb_append_cstr(
            sb, cst->nodes[item->b].kind == CK_AnnotatedValue ? " : " : " :: ");
        if (cst->nodes[item->b].kind == CK_TypePlex) {
            format_emit_type_plex_multiline(sb, cst, lexer, item->b, 0);
        } else if (cst->nodes[item->b].kind == CK_TypeEnum) {
            format_emit_type_enum_multiline(sb, cst, lexer, item->b, 0);
        } else if (cst->nodes[item->b].kind == CK_Trait) {
            format_emit_trait_multiline(sb, cst, lexer, item->b, 0);
        } else {
            format_emit_value_with_indent(sb, cst, lexer, item->b, 0);
        }
        return;
    }
    if (item->kind == CK_Assign) {
        format_emit_expr(sb, cst, lexer, item->a, 0);
        sb_append_char(sb, ' ');
        sb_append_string(sb, format_assignment_operator(lexer, item));
        sb_append_char(sb, ' ');
        format_emit_expr(sb, cst, lexer, item->b, 0);
        return;
    }
    ASSERT(item->kind == CK_Statement, "Expected for header statement item");
    format_emit_expr(sb, cst, lexer, item->a, 0);
}

internal void format_emit_for_header_items(StringBuilder* sb,
                                           const Cst*     cst,
                                           const Lexer*   lexer,
                                           u32            first_item,
                                           u32            item_count)
{
    for (u32 i = 0; i < item_count; ++i) {
        if (i > 0) {
            sb_append_cstr(sb, ", ");
        }
        format_emit_for_header_item(
            sb, cst, lexer, cst->for_items[first_item + i]);
    }
}

internal bool format_c_style_for_header_has_newline(const Lexer* lexer,
                                                    u32 for_token_index)
{
    for (u32 i = for_token_index; i < array_count(lexer->tokens); ++i) {
        if (lexer->tokens[i].kind == TK_LBrace) {
            return format_count_newlines_between(
                       lexer->source.source,
                       lexer->tokens[for_token_index].offset,
                       lexer->tokens[i].offset) > 0;
        }
    }
    return false;
}

internal void format_emit_c_style_for_header(StringBuilder*    sb,
                                             const Cst*        cst,
                                             const Lexer*      lexer,
                                             const CstForInfo* for_info,
                                             u32               for_token_index,
                                             u32               indent_level)
{
    Arena arena = {0};
    arena_init(&arena);

    StringBuilder one_line = {0};
    sb_init(&one_line, &arena);
    sb_append_char(&one_line, ' ');
    if (for_info->init_count > 0) {
        format_emit_for_header_items(
            &one_line, cst, lexer, for_info->first_init, for_info->init_count);
    }
    sb_append_cstr(&one_line, "; ");
    if (for_info->condition_node_index != U32_MAX) {
        format_emit_expr(
            &one_line, cst, lexer, for_info->condition_node_index, 0);
    }
    sb_append_cstr(&one_line, "; ");
    if (for_info->update_count > 0) {
        format_emit_for_header_items(&one_line,
                                     cst,
                                     lexer,
                                     for_info->first_update,
                                     for_info->update_count);
    }

    bool multiline =
        format_c_style_for_header_has_newline(lexer, for_token_index) ||
        format_sb_current_column(sb) + one_line.size > FORMAT_WRAP_WIDTH;
    if (!multiline) {
        sb_append_string(sb, sb_to_string(&one_line));
        arena_done(&arena);
        return;
    }

    sb_append_char(sb, ' ');
    if (for_info->init_count > 0) {
        format_emit_for_header_items(
            sb, cst, lexer, for_info->first_init, for_info->init_count);
    }
    sb_append_cstr(sb, ";\n");
    format_emit_indent(sb, indent_level + 1);
    if (for_info->condition_node_index != U32_MAX) {
        format_emit_expr(sb, cst, lexer, for_info->condition_node_index, 0);
    }
    sb_append_cstr(sb, ";\n");
    format_emit_indent(sb, indent_level + 1);
    if (for_info->update_count > 0) {
        format_emit_for_header_items(
            sb, cst, lexer, for_info->first_update, for_info->update_count);
    }

    arena_done(&arena);
}

internal void format_emit_block_statement(StringBuilder* sb,
                                          const Cst*     cst,
                                          const Lexer*   lexer,
                                          u32            node_index,
                                          u32            indent_level)
{
    const CstNode* stmt = &cst->nodes[node_index];
    if (stmt->kind != CK_TopOn && stmt->kind != CK_Test &&
        stmt->kind != CK_Impl) {
        format_emit_indent(sb, indent_level);
    }

    if (stmt->kind == CK_Block) {
        sb_append_cstr(sb, "{\n");
        format_emit_block_contents(
            sb, cst, lexer, node_index, indent_level + 1);
        format_emit_indent(sb, indent_level);
        sb_append_cstr(sb, "}\n");
        return;
    }

    if (stmt->kind == CK_For) {
#if CONFIG_DEBUG
        const CstNode* body = &cst->nodes[stmt->b];
        ASSERT(body->kind == CK_Block, "Expected for body block");
#endif
        const CstForInfo* for_info = &cst->fors[stmt->a];
        sb_append_cstr(sb, "for");
        if (for_info->iterable_node_index != U32_MAX) {
            sb_append_char(sb, ' ');
            if (for_info->index_symbol != U32_MAX) {
                sb_append_string(sb, lex_symbol(lexer, for_info->index_symbol));
                sb_append_cstr(sb, ", ");
            }
            sb_append_string(sb, lex_symbol(lexer, for_info->item_symbol));
            sb_append_cstr(sb, " in ");
            format_emit_expr(sb, cst, lexer, for_info->iterable_node_index, 0);
        } else if (for_info->mode == CFM_CStyle) {
            format_emit_c_style_for_header(
                sb, cst, lexer, for_info, stmt->token_index, indent_level);
        } else if (for_info->condition_node_index != U32_MAX) {
            format_emit_for_condition_header(sb,
                                             cst,
                                             lexer,
                                             for_info->condition_node_index,
                                             stmt->token_index,
                                             cst->nodes[stmt->b].token_index,
                                             indent_level);
        }
        if (for_info->label_symbol != U32_MAX) {
            sb_append_cstr(sb, " $");
            sb_append_string(sb, lex_symbol(lexer, for_info->label_symbol));
        }
        sb_append_cstr(sb, " {\n");
        format_emit_block_contents(sb, cst, lexer, stmt->b, indent_level + 1);
        format_emit_indent(sb, indent_level);
        sb_append_cstr(sb, "}\n");
        if (for_info->else_block_index != U32_MAX) {
            format_emit_indent(sb, indent_level);
            sb_append_cstr(sb, "else {\n");
            format_emit_block_contents(
                sb, cst, lexer, for_info->else_block_index, indent_level + 1);
            format_emit_indent(sb, indent_level);
            sb_append_cstr(sb, "}\n");
        }
        return;
    }

    if (stmt->kind == CK_Return) {
        sb_append_cstr(sb, "return");
        if (stmt->a != U32_MAX) {
            if (format_node_is_block_form_on(cst, stmt->a)) {
                sb_append_char(sb, ' ');
                if (!format_emit_block_form_on_single_line_if_fits(
                        sb,
                        cst,
                        lexer,
                        stmt->a,
                        0,
                        (usize)indent_level * 4 + 7,
                        indent_level)) {
                    format_emit_on_block_multiline(
                        sb, cst, lexer, stmt->a, indent_level);
                }
            } else {
                sb_append_char(sb, ' ');
                format_emit_wrapped_call_expr_if_long(sb,
                                                      cst,
                                                      lexer,
                                                      stmt->a,
                                                      (usize)indent_level * 4 +
                                                          7,
                                                      indent_level);
            }
        }
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_Defer) {
        const CstNode* deferred = &cst->nodes[stmt->a];
        sb_append_cstr(sb, stmt->b ? "undo" : "defer");
        if (deferred->kind == CK_Block) {
            sb_append_cstr(sb, " {\n");
            format_emit_block_contents(
                sb, cst, lexer, stmt->a, indent_level + 1);
            format_emit_indent(sb, indent_level);
            sb_append_cstr(sb, "}\n");
        } else {
            sb_append_char(sb, ' ');
            if (deferred->kind == CK_Variable || deferred->kind == CK_Bind) {
                format_emit_for_header_item(sb, cst, lexer, stmt->a);
                sb_append_char(sb, '\n');
            } else if (deferred->kind == CK_Statement) {
                format_emit_expr_with_indent(
                    sb, cst, lexer, deferred->a, 0, indent_level);
                sb_append_char(sb, '\n');
            } else if (deferred->kind == CK_Assert) {
                sb_append_cstr(sb, "assert ");
                format_emit_expr_with_indent(
                    sb, cst, lexer, deferred->a, 0, indent_level);
                if (deferred->b != U32_MAX) {
                    sb_append_cstr(sb, ", ");
                    format_emit_expr_with_indent(
                        sb, cst, lexer, deferred->b, 0, indent_level);
                }
                sb_append_char(sb, '\n');
            } else if (deferred->kind == CK_Return) {
                sb_append_cstr(sb, "return");
                if (deferred->a != U32_MAX) {
                    sb_append_char(sb, ' ');
                    format_emit_expr_with_indent(
                        sb, cst, lexer, deferred->a, 0, indent_level);
                }
                sb_append_char(sb, '\n');
            } else if (deferred->kind == CK_Break ||
                       deferred->kind == CK_Continue) {
                sb_append_cstr(sb,
                               deferred->kind == CK_Break ? "break" : "again");
                if (deferred->b != U32_MAX) {
                    sb_append_cstr(sb, " $");
                    sb_append_string(sb, lex_symbol(lexer, deferred->b));
                }
                if (deferred->a != U32_MAX) {
                    sb_append_char(sb, ' ');
                    format_emit_expr_with_indent(
                        sb, cst, lexer, deferred->a, 0, indent_level);
                }
                sb_append_char(sb, '\n');
            } else {
                format_emit_expr_with_indent(
                    sb, cst, lexer, stmt->a, 0, indent_level);
                sb_append_char(sb, '\n');
            }
        }
        return;
    }

    if (stmt->kind == CK_Assert) {
        Arena temp_arena = {0};
        arena_init(&temp_arena);
        StringBuilder single_line = {0};
        sb_init(&single_line, &temp_arena);
        sb_append_cstr(&single_line, "assert ");
        format_emit_expr_with_indent(
            &single_line, cst, lexer, stmt->a, 0, indent_level);
        if (stmt->b != U32_MAX) {
            sb_append_cstr(&single_line, ", ");
            format_emit_expr_with_indent(
                &single_line, cst, lexer, stmt->b, 0, indent_level);
        }

        string rendered     = sb_to_string(&single_line);
        usize  start_column = (usize)indent_level * 4;
        if (!format_string_has_newline(rendered) &&
            start_column + rendered.count <= FORMAT_WRAP_WIDTH) {
            sb_append_string(sb, rendered);
            sb_append_char(sb, '\n');
            arena_done(&temp_arena);
            return;
        }

        sb_append_cstr(sb, "assert ");
        format_emit_expr_with_indent(sb, cst, lexer, stmt->a, 0, indent_level);
        if (stmt->b != U32_MAX) {
            sb_append_cstr(sb, ",\n");
            format_emit_indent(sb, indent_level + 1);
            format_emit_expr_with_indent(
                sb, cst, lexer, stmt->b, 0, indent_level);
        }
        sb_append_char(sb, '\n');
        arena_done(&temp_arena);
        return;
    }

    if (stmt->kind == CK_Break || stmt->kind == CK_BreakOn ||
        stmt->kind == CK_Continue) {
        if (stmt->kind == CK_BreakOn) {
            format_emit_expr_with_indent(
                sb, cst, lexer, node_index, 0, indent_level);
            sb_append_char(sb, '\n');
            return;
        }
        sb_append_cstr(sb, stmt->kind == CK_Break ? "break" : "again");
        if (stmt->b != U32_MAX) {
            sb_append_cstr(sb, " $");
            sb_append_string(sb, lex_symbol(lexer, stmt->b));
        }
        if (stmt->a != U32_MAX) {
            sb_append_char(sb, ' ');
            format_emit_expr_with_indent(
                sb, cst, lexer, stmt->a, 0, indent_level);
        }
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_Variable) {
        string symbol              = lex_symbol(lexer, cst_get_symbol(stmt));
        usize  public_prefix_width = (stmt->flags & CNF_Public) ? 4 : 0;
        if (public_prefix_width != 0) {
            sb_append_cstr(sb, "pub ");
        }
        sb_append_string(sb, symbol);
        if (cst->nodes[stmt->b].kind == CK_AnnotatedValue ||
            cst->nodes[stmt->b].kind == CK_ZeroInit ||
            cst->nodes[stmt->b].kind == CK_Undefined) {
            sb_append_cstr(sb, ": ");
            format_emit_variable_payload(sb, cst, lexer, stmt->b, indent_level);
        } else {
            sb_append_cstr(sb, " :=");
            if (!format_emit_multiline_string_node_after_operator(
                    sb,
                    cst,
                    lexer,
                    stmt->b,
                    ((usize)indent_level + 1) * 4,
                    NULL)) {
                sb_append_char(sb, ' ');
                format_emit_wrapped_call_expr_if_long(sb,
                                                      cst,
                                                      lexer,
                                                      stmt->b,
                                                      (usize)indent_level * 4 +
                                                          public_prefix_width +
                                                          symbol.count + 4,
                                                      indent_level);
            }
        }
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_Bind) {
        if (stmt->flags & CNF_Public) {
            sb_append_cstr(sb, "pub ");
        }
        sb_append_string(sb, lex_symbol(lexer, cst_get_symbol(stmt)));
        bool is_annotated = cst->nodes[stmt->b].kind == CK_AnnotatedValue;
        sb_append_cstr(sb, is_annotated ? " : " : " ::");
        if (cst->nodes[stmt->b].kind == CK_TypePlex) {
            if (!is_annotated) {
                sb_append_char(sb, ' ');
            }
            format_emit_type_plex_multiline(
                sb, cst, lexer, stmt->b, indent_level);
        } else if (cst->nodes[stmt->b].kind == CK_TypeEnum) {
            if (!is_annotated) {
                sb_append_char(sb, ' ');
            }
            format_emit_type_enum_multiline(
                sb, cst, lexer, stmt->b, indent_level);
        } else if (cst->nodes[stmt->b].kind == CK_Trait) {
            if (!is_annotated) {
                sb_append_char(sb, ' ');
            }
            format_emit_trait_multiline(sb, cst, lexer, stmt->b, indent_level);
        } else if (!is_annotated &&
                   format_emit_multiline_string_node_after_operator(
                       sb,
                       cst,
                       lexer,
                       stmt->b,
                       ((usize)indent_level + 1) * 4,
                       NULL)) {
        } else {
            if (!is_annotated) {
                sb_append_char(sb, ' ');
            }
            format_emit_value_with_indent(
                sb, cst, lexer, stmt->b, indent_level);
        }
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_DestructureBind) {
        format_emit_pattern(sb, cst, lexer, stmt->a, false);
        sb_append_cstr(
            sb, cst->nodes[stmt->b].kind == CK_AnnotatedValue ? " : " : " :: ");
        format_emit_value(sb, cst, lexer, stmt->b);
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_DestructureVariable) {
        format_emit_pattern(sb, cst, lexer, stmt->a, false);
        if (cst->nodes[stmt->b].kind == CK_AnnotatedValue) {
            sb_append_cstr(sb, ": ");
            format_emit_variable_payload(sb, cst, lexer, stmt->b, indent_level);
        } else {
            sb_append_cstr(sb, " := ");
            format_emit_wrapped_call_expr_if_long(
                sb, cst, lexer, stmt->b, (usize)indent_level * 4, indent_level);
        }
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_DestructureAssign) {
        format_emit_pattern(sb, cst, lexer, stmt->a, false);
        sb_append_cstr(sb, " = ");
        format_emit_wrapped_call_expr_if_long(
            sb, cst, lexer, stmt->b, (usize)indent_level * 4, indent_level);
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_Assign) {
        Arena arena = {0};
        arena_init(&arena);
        string lhs = format_render_expr_to_string(&arena, cst, lexer, stmt->a);
        string op  = format_assignment_operator(lexer, stmt);
        sb_append_string(sb, lhs);
        sb_append_char(sb, ' ');
        sb_append_string(sb, op);
        sb_append_char(sb, ' ');
        format_emit_wrapped_call_expr_if_long(sb,
                                              cst,
                                              lexer,
                                              stmt->b,
                                              (usize)indent_level * 4 +
                                                  lhs.count + op.count + 2,
                                              indent_level);
        arena_done(&arena);
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_Use) {
        if (stmt->flags & CNF_Public) {
            sb_append_cstr(sb, "pub ");
        }
        sb_append_cstr(sb, "use ");
        if (cst->nodes[stmt->a].kind == CK_ModRef) {
            format_emit_module_path(sb, cst, lexer, cst->nodes[stmt->a].a);
        } else {
            format_emit_expr_with_indent(
                sb, cst, lexer, stmt->a, 0, indent_level);
        }
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_FfiDef) {
        if (stmt->flags & CNF_Public) {
            sb_append_cstr(sb, "pub ");
        }
        format_emit_ffi_def(sb, cst, lexer, stmt->a, stmt->flags);
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_FfiBlock) {
        if (stmt->flags & CNF_Public) {
            sb_append_cstr(sb, "pub ");
        }
        format_emit_ffi_block(sb, cst, lexer, stmt->a, indent_level);
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_TopOn) {
        format_emit_top_on(sb, cst, lexer, stmt->a, indent_level);
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_Build) {
        format_emit_build(sb, lexer, stmt, indent_level);
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_Pragma) {
        format_emit_pragma(sb, cst, lexer, stmt->a);
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_Impl) {
        format_emit_impl(sb, cst, lexer, stmt->a, indent_level);
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_Test) {
        format_emit_test(sb, cst, lexer, node_index, indent_level);
        sb_append_char(sb, '\n');
        return;
    }

    if (stmt->kind == CK_Statement) {
        if (format_node_is_block_form_on(cst, stmt->a)) {
            format_emit_on_block_multiline(
                sb, cst, lexer, stmt->a, indent_level);
        } else if (format_emit_bool_on_multiline_if_long(
                       sb, cst, lexer, stmt->a, indent_level)) {
        } else if (!format_emit_call_with_block_on_arg(
                       sb, cst, lexer, stmt->a, indent_level)) {
            format_emit_wrapped_call_expr_if_long(
                sb, cst, lexer, stmt->a, (usize)indent_level * 4, indent_level);
        }
        if (sb->size == 0 || sb->data[sb->size - 1] != '\n') {
            sb_append_char(sb, '\n');
        }
    }
}

internal bool format_use_sort_key(StringBuilder* sb,
                                  const Cst*     cst,
                                  const Lexer*   lexer,
                                  u32            node_index)
{
    const CstNode* node = &cst->nodes[node_index];
    if (node->kind != CK_Use) {
        return false;
    }

    if (cst->nodes[node->a].kind == CK_ModRef) {
        format_emit_module_path(sb, cst, lexer, cst->nodes[node->a].a);
        return true;
    }

    format_emit_expr(sb, cst, lexer, node->a, 0);
    return true;
}

internal void format_sort_use_items(Array(FormatUseItem) items)
{
    for (usize i = 1; i < array_count(items); ++i) {
        FormatUseItem item = items[i];
        usize         j    = i;
        while (j > 0 && format_string_compare(items[j - 1].key, item.key) > 0) {
            items[j] = items[j - 1];
            j--;
        }
        items[j] = item;
    }
}

internal void format_emit_use_statement_from_key(StringBuilder* sb,
                                                 FormatUseItem  item,
                                                 u32            indent_level)
{
    format_emit_indent(sb, indent_level);
    if (item.is_public) {
        sb_append_cstr(sb, "pub ");
    }
    sb_append_cstr(sb, "use ");
    sb_append_string(sb, item.key);
    sb_append_char(sb, '\n');
}

internal bool format_emit_sorted_use_run(StringBuilder* sb,
                                         const Cst*     cst,
                                         const Lexer*   lexer,
                                         Array(u32) use_nodes,
                                         u32 indent_level)
{
    Arena arena = {0};
    arena_init(&arena);

    Array(FormatUseItem) private_items = NULL;
    Array(FormatUseItem) public_items  = NULL;
    for (usize i = 0; i < array_count(use_nodes); ++i) {
        u32            node_index = use_nodes[i];
        const CstNode* node       = &cst->nodes[node_index];

        StringBuilder key_sb      = {0};
        sb_init(&key_sb, &arena);
        if (!format_use_sort_key(&key_sb, cst, lexer, node_index)) {
            arena_done(&arena);
            return false;
        }

        FormatUseItem item = {
            .node_index = node_index,
            .key        = sb_to_string(&key_sb),
            .is_public  = (node->flags & CNF_Public) != 0,
        };
        if (item.is_public) {
            array_push(public_items, item);
        } else {
            array_push(private_items, item);
        }
    }

    format_sort_use_items(private_items);
    format_sort_use_items(public_items);

    for (usize i = 0; i < array_count(private_items); ++i) {
        format_emit_use_statement_from_key(sb, private_items[i], indent_level);
    }
    if (array_count(private_items) > 0 && array_count(public_items) > 0) {
        sb_append_char(sb, '\n');
    }
    for (usize i = 0; i < array_count(public_items); ++i) {
        format_emit_use_statement_from_key(sb, public_items[i], indent_level);
    }

    array_free(private_items);
    array_free(public_items);
    arena_done(&arena);
    return true;
}

// Keep constructor expression bodies within the same width policy as record
// declarations, counting the declaration/signature prefix already emitted.
internal void format_emit_fn_expr_body(StringBuilder* sb,
                                       const Cst*     cst,
                                       const Lexer*   lexer,
                                       u32            node_index,
                                       u32            indent_level)
{
    const CstNode* node = &cst->nodes[node_index];
    if ((node->kind == CK_Plex || node->kind == CK_PlexUpdate) &&
        format_node_is_single_line(cst, lexer, node_index) &&
        format_sb_current_column(sb) +
                format_rendered_expr_width(
                    cst, lexer, node_index, indent_level) >
            FORMAT_WRAP_WIDTH) {
        format_emit_plex_literal_multiline(
            sb, cst, lexer, node_index, indent_level);
        return;
    }
    format_emit_expr_with_indent(sb, cst, lexer, node_index, 0, indent_level);
}

//------------------------------------------------------------------------------
// Format one top-level value node.

internal void format_emit_value(StringBuilder* sb,
                                const Cst*     cst,
                                const Lexer*   lexer,
                                u32            node_index)
{
    const CstNode* node = &cst->nodes[node_index];

    if (node->kind == CK_AnnotatedValue) {
        format_emit_expr(sb, cst, lexer, node->a, 0);
        sb_append_cstr(sb, " :");
        if (format_emit_multiline_string_node_after_operator(
                sb,
                cst,
                lexer,
                node->b,
                ((usize)g_format_value_indent_level + 1) * 4,
                NULL)) {
            return;
        }
        sb_append_char(sb, ' ');
        format_emit_value(sb, cst, lexer, node->b);
        return;
    }

    if (node->kind == CK_ZeroInit) {
        format_emit_expr(sb, cst, lexer, node->a, 0);
        return;
    }

    if (node->kind == CK_Undefined) {
        format_emit_expr(sb, cst, lexer, node->a, 0);
        sb_append_cstr(sb, " = undefined");
        return;
    }

    switch (node->kind) {
    case CK_FnExpr:
        format_emit_fn_signature(sb, cst, lexer, node->a, false);
        if (format_node_is_block_form_on(cst, node->b)) {
            sb_append_cstr(sb, " =>\n");
            format_emit_indent(sb, g_format_value_indent_level + 1);
            format_emit_on_block_multiline(
                sb, cst, lexer, node->b, g_format_value_indent_level + 1);
        } else {
            sb_append_cstr(sb, " => ");
            format_emit_fn_expr_body(
                sb, cst, lexer, node->b, g_format_value_indent_level);
        }
        break;
    case CK_FnBlock:
        {
            u32 return_expr = U32_MAX;
            if (format_fn_block_shorthand_expr(
                    cst, lexer, node_index, &return_expr)) {
                format_emit_fn_signature(sb, cst, lexer, node->a, false);
                sb_append_cstr(sb, " => ");
                format_emit_fn_expr_body(
                    sb, cst, lexer, return_expr, g_format_value_indent_level);
            } else {
                format_emit_fn_signature(sb, cst, lexer, node->a, true);
                sb_append_cstr(sb, " {\n");
                format_emit_block_contents(
                    sb, cst, lexer, node->b, g_format_value_indent_level + 1);
                format_emit_indent(sb, g_format_value_indent_level);
                sb_append_cstr(sb, "}");
            }
        }
        break;
    case CK_FfiDef:
        format_emit_ffi_def(sb, cst, lexer, node->a, node->flags);
        break;
    case CK_FfiBlock:
        format_emit_ffi_block(
            sb, cst, lexer, node->a, g_format_value_indent_level);
        break;
    case CK_ModRef:
        format_emit_mod_ref(sb, cst, lexer, node->a);
        break;
    default:
        format_emit_expr_with_indent(
            sb, cst, lexer, node_index, 0, g_format_value_indent_level);
        break;
    }
}

internal void format_emit_variable_payload(StringBuilder* sb,
                                           const Cst*     cst,
                                           const Lexer*   lexer,
                                           u32            node_index,
                                           u32            indent_level)
{
    const CstNode* node = &cst->nodes[node_index];

    if (node->kind == CK_AnnotatedValue) {
        if (cst->nodes[node->a].kind == CK_TypePlex) {
            format_emit_type_plex_multiline(
                sb, cst, lexer, node->a, indent_level);
            sb_append_char(sb, '\n');
            format_emit_indent(sb, indent_level);
            sb_append_cstr(sb, "= ");
            if (format_plex_literal_fits_single_line(
                    cst, lexer, node->b, format_sb_current_column(sb))) {
                format_emit_plex_literal_single_line(sb, cst, lexer, node->b);
            } else {
                format_emit_value_with_indent(
                    sb, cst, lexer, node->b, indent_level);
            }
            return;
        }
        if (cst->nodes[node->a].kind == CK_TypeEnum) {
            format_emit_type_enum_multiline(
                sb, cst, lexer, node->a, indent_level);
            sb_append_char(sb, '\n');
            format_emit_indent(sb, indent_level);
            sb_append_cstr(sb, "= ");
            format_emit_value_with_indent(
                sb, cst, lexer, node->b, indent_level);
            return;
        }
        format_emit_expr(sb, cst, lexer, node->a, 0);
        sb_append_cstr(sb, " =");
        if (format_emit_multiline_string_node_after_operator(
                sb, cst, lexer, node->b, ((usize)indent_level + 1) * 4, NULL)) {
            return;
        }
        sb_append_char(sb, ' ');
        format_emit_value_with_indent(sb, cst, lexer, node->b, indent_level);
        return;
    }

    if (node->kind == CK_ZeroInit) {
        format_emit_expr(sb, cst, lexer, node->a, 0);
        return;
    }

    if (node->kind == CK_Undefined) {
        format_emit_expr(sb, cst, lexer, node->a, 0);
        sb_append_cstr(sb, " = undefined");
        return;
    }

    sb_append_cstr(sb, "= ");
    format_emit_expr(sb, cst, lexer, node_index, 0);
}

//------------------------------------------------------------------------------
// Format a parsed code block with one binding per line.

internal bool format_emit_code_block(StringBuilder* sb, NerdSource source)
{
    void* output_mark = arena_store(sb->arena);
    usize output_size = sb->size;

    Lexer lexer       = {0};
    if (!lex_with_config(
            source, &(LexerConfig){.mode = LEXER_MODE_FORMAT}, &lexer)) {
        return false;
    }

    FormatTrivia trivia = {0};
    format_trivia_build(&lexer, &trivia);
    format_trivia_validate(&lexer, &trivia);
    const FormatTrivia* previous_trivia    = g_format_trivia;
    Array(bool) previous_consumed_comments = g_format_consumed_comments;
    Array(bool) previous_emitted_comments  = g_format_emitted_comments;
    Array(bool) consumed_comments          = NULL;
    Array(bool) emitted_comments           = NULL;
    array_requires_size(consumed_comments, array_count(lexer.comments));
    array_requires_size(emitted_comments, array_count(lexer.comments));
    for (u32 i = 0; i < array_count(consumed_comments); ++i) {
        consumed_comments[i] = false;
        emitted_comments[i]  = false;
    }
    g_format_trivia            = &trivia;
    g_format_consumed_comments = consumed_comments;
    g_format_emitted_comments  = emitted_comments;

    Cst cst                    = {0};
    if (!cst_parse(&lexer, &cst) || array_count(cst.bindings) == 0) {
        g_format_trivia            = previous_trivia;
        g_format_consumed_comments = previous_consumed_comments;
        g_format_emitted_comments  = previous_emitted_comments;
        array_free(consumed_comments);
        array_free(emitted_comments);
        format_trivia_done(&trivia);
        cst_done(&cst);
        lex_done(&lexer);
        return false;
    }

    Arena align_arena = {0};
    arena_init(&align_arena);

    FormatOwners owners = {0};
    format_owners_build(&cst, &owners);
    format_owners_build_enclosing(&cst, &owners);
    const FormatOwners* previous_owners = g_format_owners;
    g_format_owners                     = &owners;

    FormatSyntaxContext syntax          = format_syntax_context(&cst, &lexer);
    bool                first_binding   = true;
    u32                 previous_binding_index = U32_MAX;
    u32                 comment_index          = 0;
    for (u32 i = 0; i < array_count(cst.bindings); ++i) {
        u32            node_index = cst.bindings[i];
        const CstNode* node       = &cst.nodes[node_index];

        if (!first_binding) {
            const CstNode* previous = &cst.nodes[previous_binding_index];
            if (previous->kind != CK_Use || node->kind != CK_Use) {
                sb_append_char(sb, '\n');
            }
        }

        if (node->kind == CK_Use) {
            Array(u32) use_nodes = NULL;
            array_push(use_nodes, node_index);

            u32 last_use_binding = i;
            for (u32 cursor = i + 1; cursor < array_count(cst.bindings);
                 ++cursor) {
                u32 next_index = cst.bindings[cursor];
                if (cst.nodes[next_index].kind != CK_Use) {
                    break;
                }
                if (format_syntax_has_comment_between_nodes(
                        &syntax, cst.bindings[last_use_binding], next_index)) {
                    break;
                }
                array_push(use_nodes, next_index);
                last_use_binding = cursor;
            }

            bool use_run_has_trailing_comment = false;
            for (u32 use_index = 0; use_index < array_count(use_nodes);
                 ++use_index) {
                if (format_node_has_trailing_comment(
                        &cst, &lexer, use_nodes[use_index])) {
                    use_run_has_trailing_comment = true;
                    break;
                }
            }
            if (use_run_has_trailing_comment) {
                for (u32 use_index = 0; use_index < array_count(use_nodes);
                     ++use_index) {
                    format_emit_block_statement(
                        sb, &cst, &lexer, use_nodes[use_index], 0);
                    format_emit_trailing_comment_for_node(
                        sb, &cst, &lexer, use_nodes[use_index], &comment_index);
                }
                i                      = last_use_binding;
                first_binding          = false;
                previous_binding_index = cst.bindings[last_use_binding];
                array_free(use_nodes);
                continue;
            }

            if (!format_emit_sorted_use_run(sb, &cst, &lexer, use_nodes, 0)) {
                array_free(use_nodes);
                break;
            }

            i                      = last_use_binding;
            first_binding          = false;
            previous_binding_index = cst.bindings[last_use_binding];
            format_emit_trailing_comment_for_node(
                sb, &cst, &lexer, previous_binding_index, &comment_index);
            array_free(use_nodes);
            continue;
        }

        if (node->kind == CK_FfiDef) {
            if (node->flags & CNF_Public) {
                sb_append_cstr(sb, "pub ");
            }
            format_emit_ffi_def(sb, &cst, &lexer, node->a, node->flags);
            sb_append_char(sb, '\n');
            format_emit_trailing_comment_for_node(
                sb, &cst, &lexer, node_index, &comment_index);
            first_binding          = false;
            previous_binding_index = node_index;
            continue;
        }

        if (node->kind == CK_FfiBlock) {
            if (node->flags & CNF_Public) {
                sb_append_cstr(sb, "pub ");
            }
            format_emit_ffi_block(sb, &cst, &lexer, node->a, 0);
            sb_append_char(sb, '\n');
            format_emit_trailing_comment_for_node(
                sb, &cst, &lexer, node_index, &comment_index);
            first_binding          = false;
            previous_binding_index = node_index;
            continue;
        }

        if (node->kind == CK_TopOn) {
            format_emit_top_on(sb, &cst, &lexer, node->a, 0);
            sb_append_char(sb, '\n');
            format_emit_trailing_comment_for_node(
                sb, &cst, &lexer, node_index, &comment_index);
            first_binding          = false;
            previous_binding_index = node_index;
            continue;
        }

        if (node->kind == CK_Build) {
            format_emit_build(sb, &lexer, node, 0);
            sb_append_char(sb, '\n');
            format_emit_trailing_comment_for_node(
                sb, &cst, &lexer, node_index, &comment_index);
            first_binding          = false;
            previous_binding_index = node_index;
            continue;
        }

        if (node->kind == CK_Pragma) {
            format_emit_pragma(sb, &cst, &lexer, node->a);
            sb_append_char(sb, '\n');
            format_emit_trailing_comment_for_node(
                sb, &cst, &lexer, node_index, &comment_index);
            first_binding          = false;
            previous_binding_index = node_index;
            continue;
        }

        if (node->kind == CK_Impl) {
            format_emit_impl(sb, &cst, &lexer, node->a, 0);
            sb_append_char(sb, '\n');
            format_emit_trailing_comment_for_node(
                sb, &cst, &lexer, node_index, &comment_index);
            first_binding          = false;
            previous_binding_index = node_index;
            continue;
        }

        if (node->kind == CK_Test) {
            format_emit_test(sb, &cst, &lexer, node_index, 0);
            sb_append_char(sb, '\n');
            format_emit_trailing_comment_for_node(
                sb, &cst, &lexer, node_index, &comment_index);
            first_binding          = false;
            previous_binding_index = node_index;
            continue;
        }

        FormatAlignedStatement first_aligned = {0};
        if (format_collect_aligned_statement(
                &align_arena, &cst, &lexer, node_index, &first_aligned)) {
            Array(FormatAlignedStatement) aligned = NULL;
            array_push(aligned, first_aligned);

            u32 last_aligned_binding = i;
            for (u32 cursor = i + 1; cursor < array_count(cst.bindings);
                 ++cursor) {
                u32  next_index = cst.bindings[cursor];
                bool has_blank_line =
                    format_syntax_has_blank_line_between_nodes(
                        &syntax,
                        cst.bindings[last_aligned_binding],
                        next_index);
                bool has_comment = format_syntax_has_comment_between_nodes(
                    &syntax, cst.bindings[last_aligned_binding], next_index);
                FormatAlignedStatement next_aligned = {0};
                if (!format_collect_aligned_statement(&align_arena,
                                                      &cst,
                                                      &lexer,
                                                      next_index,
                                                      &next_aligned) ||
                    !format_aligned_statements_same_family(first_aligned,
                                                           next_aligned)) {
                    break;
                }
                if (has_blank_line) {
                    break;
                }
                if (has_comment &&
                    !format_node_has_trailing_comment(
                        &cst, &lexer, cst.bindings[last_aligned_binding])) {
                    break;
                }

                array_push(aligned, next_aligned);
                last_aligned_binding = cursor;
            }

            if (array_count(aligned) > 1) {
                format_emit_aligned_statement_group(sb,
                                                    &cst,
                                                    &lexer,
                                                    aligned,
                                                    (u32)array_count(aligned),
                                                    0,
                                                    &comment_index);
                i                      = last_aligned_binding;
                first_binding          = false;
                previous_binding_index = cst.bindings[last_aligned_binding];
                format_emit_trailing_comment_for_node(
                    sb, &cst, &lexer, previous_binding_index, &comment_index);
                array_free(aligned);
                continue;
            }

            array_free(aligned);
        }

        if (node->kind == CK_Bind) {
            if (node->flags & CNF_Public) {
                sb_append_cstr(sb, "pub ");
            }
            sb_append_string(sb, lex_symbol(&lexer, cst_get_symbol(node)));
            bool is_annotated = cst.nodes[node->b].kind == CK_AnnotatedValue;
            sb_append_cstr(sb, is_annotated ? " : " : " ::");
            if (cst.nodes[node->b].kind == CK_TypePlex) {
                if (!is_annotated) {
                    sb_append_char(sb, ' ');
                }
                format_emit_type_plex_multiline(sb, &cst, &lexer, node->b, 0);
            } else if (cst.nodes[node->b].kind == CK_TypeEnum) {
                if (!is_annotated) {
                    sb_append_char(sb, ' ');
                }
                format_emit_type_enum_multiline(sb, &cst, &lexer, node->b, 0);
            } else if (cst.nodes[node->b].kind == CK_Trait) {
                if (!is_annotated) {
                    sb_append_char(sb, ' ');
                }
                format_emit_trait_multiline(sb, &cst, &lexer, node->b, 0);
            } else if (!is_annotated &&
                       format_emit_multiline_string_node_after_operator(
                           sb, &cst, &lexer, node->b, 4, NULL)) {
            } else {
                if (!is_annotated) {
                    sb_append_char(sb, ' ');
                }
                format_emit_value(sb, &cst, &lexer, node->b);
            }
        } else {
            if (node->flags & CNF_Public) {
                sb_append_cstr(sb, "pub ");
            }
            sb_append_string(sb, lex_symbol(&lexer, cst_get_symbol(node)));
            if (cst.nodes[node->b].kind == CK_AnnotatedValue ||
                cst.nodes[node->b].kind == CK_ZeroInit ||
                cst.nodes[node->b].kind == CK_Undefined) {
                sb_append_cstr(sb, ": ");
                format_emit_variable_payload(sb, &cst, &lexer, node->b, 0);
            } else {
                sb_append_cstr(sb, " :=");
                if (!format_emit_multiline_string_node_after_operator(
                        sb, &cst, &lexer, node->b, 4, NULL)) {
                    sb_append_char(sb, ' ');
                    format_emit_expr(sb, &cst, &lexer, node->b, 0);
                }
            }
        }
        sb_append_char(sb, '\n');
        format_emit_trailing_comment_for_node(
            sb, &cst, &lexer, node_index, &comment_index);
        first_binding          = false;
        previous_binding_index = node_index;
    }

    bool all_comments_emitted = true;
    for (u32 i = 0; i < array_count(emitted_comments); ++i) {
        if (!emitted_comments[i]) {
            all_comments_emitted = false;
            break;
        }
    }

    arena_done(&align_arena);
    g_format_owners = previous_owners;
    format_owners_done(&owners);
    g_format_trivia            = previous_trivia;
    g_format_consumed_comments = previous_consumed_comments;
    g_format_emitted_comments  = previous_emitted_comments;
    array_free(consumed_comments);
    array_free(emitted_comments);
    format_trivia_done(&trivia);
    cst_done(&cst);
    lex_done(&lexer);

    if (!all_comments_emitted) {
        arena_restore(sb->arena, output_mark);
        sb->size = output_size;
        return false;
    }
    return true;
}

//------------------------------------------------------------------------------
// Return whether a line is entirely blank.

internal bool format_is_blank_line(string line)
{
    for (usize i = 0; i < line.count; ++i) {
        if (line.data[i] != ' ' && line.data[i] != '\t' &&
            line.data[i] != '\r') {
            return false;
        }
    }
    return true;
}

//------------------------------------------------------------------------------
// Advance delimiter nesting for formatter block detection.

internal void format_advance_delimiter_depth(const Lexer* lexer,
                                             u32*         io_token_index,
                                             usize        end_offset,
                                             i32*         io_depth)
{
    while (*io_token_index < array_count(lexer->tokens)) {
        Token token = lexer->tokens[*io_token_index];
        if (token.offset >= end_offset) {
            break;
        }

        switch (token.kind) {
        case TK_LParen:
        case TK_LBracket:
        case TK_LBrace:
            (*io_depth)++;
            break;
        case TK_RParen:
        case TK_RBracket:
        case TK_RBrace:
            if (*io_depth > 0) {
                (*io_depth)--;
            }
            break;
        default:
            break;
        }

        (*io_token_index)++;
    }
}

typedef struct {
    StringBuilder* sb;
    const Lexer*   lexer;
    u32            indent_level;
    bool           at_line_start;
} FormatTokenState;

internal string format_token_text(const Lexer* lexer, u32 token_index)
{
    if (token_index >= array_count(lexer->tokens)) {
        return (string){0};
    }

    const Token* token = &lexer->tokens[token_index];
    usize        start = token->offset;
    usize        end   = lex_token_end_offset(lexer, token);
    if (start > lexer->source.source.count) {
        start = lexer->source.source.count;
    }
    if (end > lexer->source.source.count) {
        end = lexer->source.source.count;
    }
    if (end < start) {
        end = start;
    }
    return string_from(lexer->source.source.data + start, end - start);
}

internal u32 format_token_string_index(const Lexer* lexer, u32 token_index)
{
    u32 string_index = 0;
    for (u32 i = 0; i < token_index && i < array_count(lexer->tokens); ++i) {
        TokenKind kind = lexer->tokens[i].kind;
        if (kind == TK_String || kind == TK_CString) {
            string_index++;
        }
    }
    return string_index;
}

internal bool format_token_had_space_between(const Lexer* lexer,
                                             u32          previous_token_index,
                                             u32          current_token_index)
{
    if (previous_token_index >= array_count(lexer->tokens) ||
        current_token_index >= array_count(lexer->tokens) ||
        previous_token_index >= current_token_index) {
        return false;
    }

    usize previous_end =
        lex_token_end_offset(lexer, &lexer->tokens[previous_token_index]);
    usize current_start = lexer->tokens[current_token_index].offset;
    if (previous_end >= current_start) {
        return false;
    }

    string source = lexer->source.source;
    for (usize i = previous_end; i < current_start && i < source.count; ++i) {
        if (source.data[i] == '\n' || source.data[i] == '\r') {
            return false;
        }
        if (source.data[i] == ' ' || source.data[i] == '\t') {
            return true;
        }
    }
    return false;
}

// Return whether an opening brace follows a short-form `on` extraction binder
// such as `=> [value]` or `else [error]`.
internal bool format_token_starts_extract_binder_block(const Lexer* lexer,
                                                       u32          token_index)
{
    if (token_index < 4 || token_index >= array_count(lexer->tokens) ||
        lexer->tokens[token_index].kind != TK_LBrace ||
        lexer->tokens[token_index - 1].kind != TK_RBracket ||
        lexer->tokens[token_index - 2].kind != TK_Symbol ||
        lexer->tokens[token_index - 3].kind != TK_LBracket) {
        return false;
    }

    TokenKind introducer = lexer->tokens[token_index - 4].kind;
    return introducer == TK_FatArrow || introducer == TK_else;
}

internal void format_token_state_newline(FormatTokenState* state)
{
    if (state->sb->size > 0 && state->sb->data[state->sb->size - 1] != '\n') {
        sb_append_char(state->sb, '\n');
    }
    state->at_line_start = true;
}

internal void format_token_state_blank_line(FormatTokenState* state)
{
    format_token_state_newline(state);
    if (state->sb->size > 0 && state->sb->data[state->sb->size - 1] == '\n') {
        sb_append_char(state->sb, '\n');
    }
    state->at_line_start = true;
}

internal bool format_token_kind_is_binary_operator(TokenKind kind)
{
    switch (kind) {
    case TK_Backslash:
    case TK_Plus:
    case TK_PlusEqual:
    case TK_Minus:
    case TK_MinusEqual:
    case TK_Star:
    case TK_StarEqual:
    case TK_Slash:
    case TK_SlashEqual:
    case TK_Percent:
    case TK_PercentEqual:
    case TK_Equal:
    case TK_EqualEqual:
    case TK_BangEqual:
    case TK_Amp:
    case TK_AmpEqual:
    case TK_AmpAmp:
    case TK_AmpAmpEqual:
    case TK_Pipe:
    case TK_PipeEqual:
    case TK_PipePipe:
    case TK_PipePipeEqual:
    case TK_TildeEqual:
    case TK_Less:
    case TK_LessEqual:
    case TK_ShiftLeft:
    case TK_ShiftLeftEqual:
    case TK_Greater:
    case TK_GreaterEqual:
    case TK_ShiftRight:
    case TK_ShiftRightEqual:
    case TK_FatArrow:
    case TK_ThinArrow:
    case TK_Range:
    case TK_RangeInclusive:
    case TK_as:
    case TK_in:
        return true;
    default:
        return false;
    }
}

internal bool format_token_kind_is_atom(TokenKind kind)
{
    switch (kind) {
    case TK_Integer:
    case TK_Float:
    case TK_String:
    case TK_CString:
    case TK_InterpolatedStringEnd:
    case TK_Symbol:
    case TK_yes:
    case TK_no:
    case TK_nil:
    case TK_undefined:
        return true;
    default:
        return false;
    }
}

internal bool format_token_needs_space_between(TokenKind previous,
                                               TokenKind current,
                                               TokenKind next)
{
    if (previous == TK_EOF) {
        return false;
    }

    if (previous == TK_Colon && current == TK_Caret) {
        return true;
    }

    if (current == TK_RParen || current == TK_RBracket || current == TK_Comma ||
        current == TK_Dot || current == TK_Caret) {
        return false;
    }

    if (previous == TK_Colon && (current == TK_Colon || current == TK_Equal)) {
        return false;
    }

    if (current == TK_Colon && (next == TK_Colon || next == TK_Equal)) {
        return true;
    }

    if (current == TK_Colon) {
        return false;
    }

    if (current == TK_LBrace && previous == TK_Caret) {
        return true;
    }

    if (current == TK_FatArrow) {
        return previous != TK_EOF;
    }

    if (previous == TK_LParen || previous == TK_LBracket ||
        previous == TK_Dot || previous == TK_Dollar || previous == TK_At ||
        previous == TK_Hash || previous == TK_Caret) {
        return false;
    }

    if (previous == TK_fn && current == TK_LParen) {
        return true;
    }

    if (previous == TK_Equal && current == TK_LBracket) {
        return true;
    }

    if (current == TK_LParen || current == TK_LBracket) {
        return false;
    }

    if (current == TK_LBrace) {
        return previous != TK_EOF;
    }

    if (format_token_kind_is_atom(previous) &&
        format_token_kind_is_atom(current)) {
        return true;
    }

    if (format_token_kind_is_binary_operator(previous) ||
        format_token_kind_is_binary_operator(current)) {
        return true;
    }

    switch (previous) {
    case TK_Comma:
    case TK_Colon:
    case TK_fn:
    case TK_for:
    case TK_on:
    case TK_else:
    case TK_defer:
    case TK_undo:
    case TK_assert:
    case TK_break:
    case TK_again:
    case TK_return:
    case TK_plex:
    case TK_union:
    case TK_enum:
    case TK_ffi:
    case TK_intrinsic:
    case TK_pragma:
    case TK_use:
    case TK_pub:
    case TK_impl:
    case TK_trait:
    case TK_where:
    case TK_with:
        return true;
    default:
        break;
    }

    switch (current) {
    case TK_fn:
    case TK_for:
    case TK_on:
    case TK_else:
    case TK_defer:
    case TK_undo:
    case TK_assert:
    case TK_break:
    case TK_again:
    case TK_return:
    case TK_plex:
    case TK_union:
    case TK_enum:
    case TK_ffi:
    case TK_intrinsic:
    case TK_pragma:
    case TK_use:
    case TK_pub:
    case TK_impl:
    case TK_trait:
    case TK_where:
    case TK_with:
        return true;
    default:
        break;
    }

    return false;
}

internal bool format_emit_token_comments_before(FormatTokenState*   state,
                                                const FormatTrivia* trivia,
                                                u32* io_comment_index,
                                                u32  token_index,
                                                u32  extra_indent_level)
{
    u32 first_comment_index = U32_MAX;
    u32 comment_count       = 0;
    if (!format_trivia_comments_before_token(
            trivia, token_index, &first_comment_index, &comment_count)) {
        return false;
    }

    if (*io_comment_index < first_comment_index) {
        *io_comment_index = first_comment_index;
    }

    u32          end_comment_index = first_comment_index + comment_count;
    LexerComment previous_comment  = {0};
    bool         emitted           = false;
    while (*io_comment_index < end_comment_index &&
           *io_comment_index < array_count(state->lexer->comments)) {
        LexerComment comment = state->lexer->comments[*io_comment_index];
        if (emitted && format_comments_have_blank_line_between(
                           state->lexer->source, previous_comment, comment)) {
            format_token_state_blank_line(state);
        }
        format_emit_line_comment(
            state->sb, state->indent_level + extra_indent_level, comment.text);
        state->at_line_start = true;
        previous_comment     = comment;
        emitted              = true;
        (*io_comment_index)++;
    }
    return true;
}

typedef struct FormatTokenForHeader {
    u32   body_token_index;
    usize flat_width;
    bool  is_condition;
    bool  has_logical_operator;
    bool  has_source_newline;
} FormatTokenForHeader;

internal bool format_token_for_header(const Lexer*          lexer,
                                      const FormatTrivia*   trivia,
                                      u32                   for_token_index,
                                      FormatTokenForHeader* out_header)
{
    u32  paren_depth             = 0;
    u32  bracket_depth           = 0;
    bool has_top_level_in        = false;
    bool has_top_level_semicolon = false;
    bool has_logical_operator    = false;
    bool has_source_newline      = false;
    u32  body_token_index        = U32_MAX;

    for (u32 i = for_token_index + 1; i < array_count(lexer->tokens); ++i) {
        TokenKind kind = lexer->tokens[i].kind;
        if (trivia->newlines_before_token[i] > 0) {
            has_source_newline = true;
        }

        if (kind == TK_LBrace && paren_depth == 0 && bracket_depth == 0) {
            body_token_index = i;
            break;
        }

        if (paren_depth == 0 && bracket_depth == 0) {
            if (kind == TK_in) {
                has_top_level_in = true;
            } else if (kind == TK_Semicolon) {
                has_top_level_semicolon = true;
            }
        }
        if (kind == TK_AmpAmp || kind == TK_PipePipe) {
            has_logical_operator = true;
        }

        if (kind == TK_LParen) {
            paren_depth++;
        } else if (kind == TK_RParen && paren_depth > 0) {
            paren_depth--;
        } else if (kind == TK_LBracket) {
            bracket_depth++;
        } else if (kind == TK_RBracket && bracket_depth > 0) {
            bracket_depth--;
        }
    }

    if (body_token_index == U32_MAX) {
        return false;
    }

    usize flat_width = 0;
    for (u32 i = for_token_index; i <= body_token_index; ++i) {
        TokenKind kind = lexer->tokens[i].kind;
        TokenKind previous_kind =
            i == for_token_index ? TK_EOF : lexer->tokens[i - 1].kind;
        TokenKind next_kind = i + 1 < array_count(lexer->tokens)
                                  ? lexer->tokens[i + 1].kind
                                  : TK_EOF;
        if (i > for_token_index &&
            (format_token_needs_space_between(previous_kind, kind, next_kind) ||
             format_token_had_space_between(lexer, i - 1, i))) {
            flat_width++;
        }
        flat_width += format_token_text(lexer, i).count;
    }

    *out_header = (FormatTokenForHeader){
        .body_token_index     = body_token_index,
        .flat_width           = flat_width,
        .is_condition         = !has_top_level_in && !has_top_level_semicolon,
        .has_logical_operator = has_logical_operator,
        .has_source_newline   = has_source_newline,
    };
    return true;
}

internal bool format_emit_token_stream_block(StringBuilder* sb,
                                             NerdSource     source)
{
    Lexer lexer = {0};
    if (!lex_with_config(
            source, &(LexerConfig){.mode = LEXER_MODE_FORMAT}, &lexer)) {
        return false;
    }

    bool* result_type_tokens =
        arena_alloc(&temp_arena, array_count(lexer.tokens) * sizeof(bool));
    memset(result_type_tokens, 0, array_count(lexer.tokens) * sizeof(bool));
    cst_mark_result_type_tokens(&lexer, result_type_tokens);

    FormatTrivia trivia = {0};
    format_trivia_build(&lexer, &trivia);
    format_trivia_validate(&lexer, &trivia);

    FormatTokenState state = {
        .sb            = sb,
        .lexer         = &lexer,
        .indent_level  = 0,
        .at_line_start = true,
    };

    u32  comment_index           = 0;
    u32  multiline_bracket_depth = 0;
    u32  paren_depth             = 0;
    bool in_interpolated_string  = false;
    u32* interpolation_braces =
        arena_alloc(&temp_arena, array_count(lexer.tokens) * sizeof(u32));
    u32       interpolation_depth            = 0;
    u32       interp_multiline_depth         = 0;
    TokenKind previous_kind                  = TK_EOF;
    bool      previous_plus_continues_string = false;
    bool      in_on_header                   = false;
    u32       wrapped_for_token              = U32_MAX;
    u32       wrapped_for_body_token         = U32_MAX;
    u32       for_continuation_indent        = 0;
    for (u32 i = 0; i < array_count(lexer.tokens); ++i) {
        TokenKind kind      = lexer.tokens[i].kind;
        TokenKind next_kind = i + 1 < array_count(lexer.tokens)
                                  ? lexer.tokens[i + 1].kind
                                  : TK_EOF;
        u16       next_newlines =
            i + 1 < array_count(lexer.tokens)
                ? trivia.newlines_before_token[i + 1]
                : trivia.newlines_before_token[array_count(lexer.tokens)];
        bool next_has_comments =
            i + 1 < array_count(lexer.tokens) &&
            format_trivia_comments_before_token(&trivia, i + 1, NULL, NULL);

        u16  newlines_before      = trivia.newlines_before_token[i];
        u32  first_comment_before = U32_MAX;
        u32  comment_count_before = 0;
        bool has_comments_before  = format_trivia_comments_before_token(
            &trivia, i, &first_comment_before, &comment_count_before);
        u32 comment_continuation_indent =
            has_comments_before &&
                    (previous_kind == TK_AmpAmp || previous_kind == TK_PipePipe)
                ? 1
                : 0;
        bool current_starts_binding =
            kind == TK_Symbol &&
            (next_kind == TK_Colon || next_kind == TK_Equal);
        if (kind == TK_for && wrapped_for_body_token == U32_MAX) {
            FormatTokenForHeader header = {0};
            if (format_token_for_header(&lexer, &trivia, i, &header) &&
                header.is_condition && header.has_logical_operator) {
                usize start_column = state.at_line_start
                                         ? state.indent_level * 4
                                         : format_sb_current_column(sb);
                if (header.has_source_newline ||
                    start_column + header.flat_width >
                        FORMAT_CONTROL_HEADER_WRAP_WIDTH) {
                    wrapped_for_token      = i;
                    wrapped_for_body_token = header.body_token_index;
                }
            }
        }
        if (in_on_header && newlines_before > 0 && current_starts_binding) {
            in_on_header = false;
        }
        bool suppress_newline_before =
            !has_comments_before && newlines_before > 0 &&
            (in_on_header ||
             (wrapped_for_token != U32_MAX && i > wrapped_for_token &&
              i <= wrapped_for_body_token) ||
             format_token_starts_extract_binder_block(&lexer, i) ||
             (kind == TK_RParen && previous_kind == TK_RBrace));
        if (has_comments_before) {
            if (i > 0 && first_comment_before < array_count(lexer.comments)) {
                usize previous_end =
                    lex_token_end_offset(&lexer, &lexer.tokens[i - 1]);
                usize comment_start =
                    lexer.comments[first_comment_before].offset;
                if (format_has_blank_line_between_offsets(
                        lexer.source, previous_end, comment_start)) {
                    format_token_state_blank_line(&state);
                } else if (!state.at_line_start) {
                    format_token_state_newline(&state);
                }
            } else if (newlines_before > 0 && !state.at_line_start) {
                format_token_state_newline(&state);
            }
        } else if (suppress_newline_before) {
        } else if (newlines_before > 1 && sb->size > 0) {
            format_token_state_blank_line(&state);
        } else if (newlines_before > 0 && !state.at_line_start) {
            format_token_state_newline(&state);
        }

        format_emit_token_comments_before(
            &state, &trivia, &comment_index, i, comment_continuation_indent);

        if (in_interpolated_string && kind == TK_RBrace &&
            interp_multiline_depth > 0 && newlines_before > 0) {
            if (state.indent_level > 0) {
                state.indent_level--;
            }
            interp_multiline_depth--;
        } else if (!in_interpolated_string &&
                   (kind == TK_RBrace ||
                    (kind == TK_RBracket && multiline_bracket_depth > 0))) {
            if (!state.at_line_start) {
                format_token_state_newline(&state);
            }
            if (state.indent_level > 0) {
                state.indent_level--;
            }
            if (kind == TK_RBracket) {
                multiline_bracket_depth--;
            }
        }

        if (state.at_line_start) {
            format_emit_indent(state.sb, state.indent_level);
            if (for_continuation_indent > 0) {
                format_emit_indent(state.sb, for_continuation_indent);
                for_continuation_indent = 0;
            } else if (comment_continuation_indent > 0) {
                format_emit_indent(state.sb, comment_continuation_indent);
            } else if (paren_depth > 0 &&
                       (kind == TK_String || kind == TK_CString ||
                        kind == TK_StringContinuationStart)) {
                format_emit_indent(state.sb, 1);
            } else if ((kind == TK_String || kind == TK_CString ||
                        kind == TK_StringContinuationStart) &&
                       next_kind != TK_FatArrow &&
                       (previous_kind == TK_String ||
                        previous_kind == TK_CString ||
                        previous_kind == TK_InterpolatedStringEnd)) {
                format_emit_indent(state.sb, 1);
            }
            state.at_line_start = false;
        }

        bool needs_space =
            format_token_needs_space_between(previous_kind, kind, next_kind);
        bool current_plus_continues_string =
            kind == TK_Plus && next_kind == TK_String &&
            (previous_kind == TK_String ||
             previous_kind == TK_InterpolatedStringEnd);
        if (in_interpolated_string ||
            previous_kind == TK_InterpolatedStringStart ||
            previous_kind == TK_StringContinuationStart ||
            kind == TK_InterpolatedStringEnd ||
            (previous_plus_continues_string && kind == TK_String)) {
            needs_space = false;
        }
        if (kind == TK_StringContinuationStart &&
            (previous_kind == TK_String ||
             previous_kind == TK_InterpolatedStringEnd)) {
            needs_space = true;
        }
        if (!needs_space && previous_kind != TK_EOF &&
            format_token_had_space_between(&lexer, i - 1, i)) {
            needs_space = true;
        }
        // The same token spells a spaced recovery operator and an adjacent
        // result type separator. Source whitespace must not blur that boundary.
        if (kind == TK_Backslash || previous_kind == TK_Backslash) {
            needs_space =
                !((kind == TK_Backslash && result_type_tokens[i]) ||
                  (previous_kind == TK_Backslash && result_type_tokens[i - 1]));
        }

        if (needs_space && sb->size > 0 && sb->data[sb->size - 1] != ' ' &&
            sb->data[sb->size - 1] != '\n') {
            sb_append_char(sb, ' ');
        }

        if (kind == TK_InterpolatedStringStart ||
            kind == TK_StringContinuationStart) {
            sb_append_string(sb, format_token_text(&lexer, i));
            interpolation_braces[interpolation_depth++] = 0;
            in_interpolated_string                      = true;
        } else if (kind == TK_InterpolatedStringEnd) {
            sb_append_string(sb, format_token_text(&lexer, i));
            if (interpolation_depth > 0) {
                interpolation_depth--;
            }
            in_interpolated_string = interpolation_depth > 0;
        } else if (in_interpolated_string && kind == TK_String &&
                   interpolation_braces[interpolation_depth - 1] == 0) {
            u32 string_index = format_token_string_index(&lexer, i);
            if (string_index < array_count(lexer.strings)) {
                format_emit_interpolated_string_text(
                    sb, lexer.strings[string_index]);
            } else {
                sb_append_string(sb, format_token_text(&lexer, i));
            }
        } else if (kind == TK_String || kind == TK_CString) {
            u32 string_index = format_token_string_index(&lexer, i);
            if (string_index < array_count(lexer.strings)) {
                u32  saved_indent          = g_format_expr_indent_level;
                bool saved_suppress_wrap   = g_format_suppress_string_wrap;
                g_format_expr_indent_level = state.indent_level;
                // Fallback formatting must preserve declaration-name tokens
                // too.
                if (kind == TK_String && i > 0 &&
                    i + 1 < array_count(lexer.tokens) &&
                    lexer.tokens[i - 1].kind == TK_Symbol &&
                    string_eq(format_token_text(&lexer, i - 1), s("test")) &&
                    lexer.tokens[i + 1].kind == TK_LBrace) {
                    g_format_suppress_string_wrap = true;
                }
                format_emit_string_literal(
                    sb, lexer.strings[string_index], kind == TK_CString);
                g_format_expr_indent_level    = saved_indent;
                g_format_suppress_string_wrap = saved_suppress_wrap;
            } else {
                sb_append_string(sb, format_token_text(&lexer, i));
            }
        } else {
            sb_append_string(sb, format_token_text(&lexer, i));
        }

        // Literal text chunks share TK_String with quoted expression values.
        // Track each nested interpolation separately to preserve both forms.
        if (interpolation_depth > 0) {
            u32* braces = &interpolation_braces[interpolation_depth - 1];
            if (kind == TK_LBrace) {
                (*braces)++;
            } else if (kind == TK_RBrace && *braces > 0) {
                (*braces)--;
            }
        }

        u32  trailing_comment     = U32_MAX;
        bool has_trailing_comment = format_trivia_trailing_comment_after_token(
            &trivia, i, &trailing_comment);

        if (kind == TK_on) {
            in_on_header = true;
        } else if (in_on_header &&
                   (kind == TK_LBrace || kind == TK_FatArrow ||
                    kind == TK_Semicolon || kind == TK_RBrace)) {
            in_on_header = false;
        }

        if (!in_interpolated_string && kind == TK_LBrace) {
            state.indent_level++;
            format_token_state_newline(&state);
        } else if (in_interpolated_string && kind == TK_LBrace &&
                   next_newlines > 0) {
            state.indent_level++;
            interp_multiline_depth++;
        } else if (kind == TK_LParen) {
            paren_depth++;
        } else if (kind == TK_RParen) {
            if (paren_depth > 0) {
                paren_depth--;
            }
        } else if (kind == TK_LBracket &&
                   (next_newlines > 0 || next_has_comments)) {
            state.indent_level++;
            multiline_bracket_depth++;
            format_token_state_newline(&state);
        } else if (!in_interpolated_string &&
                   ((kind == TK_RBrace && next_kind != TK_else &&
                     next_kind != TK_RParen && next_kind != TK_Bang &&
                     next_kind != TK_Question) ||
                    kind == TK_Semicolon)) {
            format_token_state_newline(&state);
        } else if (kind == TK_RBracket && multiline_bracket_depth == 0 &&
                   next_newlines > 0 &&
                   !format_token_starts_extract_binder_block(&lexer, i + 1)) {
            format_token_state_newline(&state);
        } else if (kind == TK_Comma) {
            if (!has_trailing_comment && next_newlines == 0 &&
                !next_has_comments) {
                sb_append_char(sb, ' ');
            }
        } else if (wrapped_for_body_token != U32_MAX &&
                   i < wrapped_for_body_token &&
                   (kind == TK_AmpAmp || kind == TK_PipePipe) &&
                   !has_trailing_comment) {
            for_continuation_indent = 1 + paren_depth;
            format_token_state_newline(&state);
        }

        if (has_trailing_comment) {
            format_emit_trailing_comment_by_index(
                sb, &lexer, &comment_index, trailing_comment);
            state.at_line_start = true;
        }

        previous_kind                  = kind;
        previous_plus_continues_string = current_plus_continues_string;
        if (i == wrapped_for_body_token) {
            wrapped_for_token      = U32_MAX;
            wrapped_for_body_token = U32_MAX;
        }
    }

    while (comment_index < array_count(lexer.comments)) {
        format_emit_line_comment(
            sb, state.indent_level, lexer.comments[comment_index].text);
        state.at_line_start = true;
        comment_index++;
    }

    if (sb->size > 0 && sb->data[sb->size - 1] != '\n') {
        sb_append_char(sb, '\n');
    }

    format_trivia_done(&trivia);
    lex_done(&lexer);
    return true;
}

//------------------------------------------------------------------------------
// Recover at balanced, line-leading top-level declarations. A syntax error in
// one declaration must not send its valid neighbours through token formatting.
internal bool format_token_starts_top_level_item(const Lexer* lexer, u32 index)
{
    TokenKind kind = lexer->tokens[index].kind;
    switch (kind) {
    case TK_pub:
    case TK_use:
    case TK_ffi:
    case TK_intrinsic:
    case TK_on:
    case TK_assert:
    case TK_pragma:
    case TK_impl:
        return true;
    case TK_Symbol:
        return index + 1 < array_count(lexer->tokens) &&
               (lexer->tokens[index + 1].kind == TK_Colon ||
                (lexer->tokens[index + 1].kind == TK_LBrace &&
                 string_eq(format_token_text(lexer, index), s("build"))) ||
                (lexer->tokens[index + 1].kind == TK_String &&
                 string_eq(format_token_text(lexer, index), s("test"))));
    default:
        return false;
    }
}

internal bool format_emit_recovered_code_block(StringBuilder* sb,
                                               NerdSource     source)
{
    Lexer lexer = {0};
    if (!lex_with_config(
            source, &(LexerConfig){.mode = LEXER_MODE_FORMAT}, &lexer)) {
        return false;
    }
    Array(usize) boundaries = NULL;
    array_push(boundaries, 0);
    u32 cursor = 0;
    i32 depth  = 0;
    for (u32 i = 0; i < array_count(lexer.tokens); ++i) {
        Token token = lexer.tokens[i];
        format_advance_delimiter_depth(&lexer, &cursor, token.offset, &depth);
        if (i == 0 || depth != 0 ||
            !format_token_starts_top_level_item(&lexer, i)) {
            continue;
        }
        TokenKind previous = lexer.tokens[i - 1].kind;
        if (previous == TK_pub || previous == TK_Colon || previous == TK_else ||
            format_token_kind_is_binary_operator(previous)) {
            continue;
        }
        usize line_start = token.offset;
        while (line_start > 0 && (source.source.data[line_start - 1] == ' ' ||
                                  source.source.data[line_start - 1] == '\t' ||
                                  source.source.data[line_start - 1] == '\r')) {
            --line_start;
        }
        if (line_start > 0 && source.source.data[line_start - 1] == '\n') {
            array_push(boundaries, line_start);
        }
    }
    array_push(boundaries, source.source.count);
    lex_done(&lexer);
    if (array_count(boundaries) == 2) {
        array_free(boundaries);
        return format_emit_token_stream_block(sb, source);
    }

    // Keep consecutive valid declarations together: import sorting and column
    // alignment must still operate across an unaffected group of declarations.
    usize run_start = 0;
    bool  ok        = true;
    for (usize i = 0; i + 1 < array_count(boundaries); ++i) {
        usize      start = boundaries[i];
        usize      end   = boundaries[i + 1];
        NerdSource part  = source;
        part.source      = string_from(source.source.data + start, end - start);
        Arena probe_arena = {0};
        arena_init(&probe_arena);
        StringBuilder probe = {0};
        sb_init(&probe, &probe_arena);
        bool valid = format_emit_code_block(&probe, part);
        arena_done(&probe_arena);
        if (valid && i + 2 < array_count(boundaries)) {
            continue;
        }
        usize run_end = valid ? end : start;
        if (run_end > run_start) {
            NerdSource run = source;
            run.source     = string_from(source.source.data + run_start,
                                         run_end - run_start);
            ok             = format_emit_code_block(sb, run);
            if (!ok) {
                ok = format_emit_token_stream_block(sb, run);
            }
        }
        if (ok && !valid) {
            if (run_end > run_start) {
                sb_append_char(sb, '\n');
            }
            ok = format_emit_token_stream_block(sb, part);
        }
        if (!ok) {
            break;
        }
        if (end < source.source.count) {
            sb_append_char(sb, '\n');
        }
        run_start = end;
    }
    array_free(boundaries);
    return ok;
}

//------------------------------------------------------------------------------
// Format source text, reflowing comments and normalising code blocks.

bool format_source(NerdSource source, Arena* arena, string* out_text)
{
    MemoryStats memory_before = compiler_memory_profile_begin();
    Lexer       lexer         = {0};
    if (!lex_with_config(
            source, &(LexerConfig){.mode = LEXER_MODE_FORMAT}, &lexer)) {
        compiler_memory_profile_end(COMPILER_STAGE_FORMATTER,
                                    COMPILER_PHASE_FORMAT_SOURCE,
                                    memory_before);
        return false;
    }

    FormatTrivia trivia = {0};
    format_trivia_build(&lexer, &trivia);
    format_trivia_validate(&lexer, &trivia);

    StringBuilder sb = {0};
    sb_init(&sb, arena);

    const string text                    = source.source;
    const usize  wrap_width              = FORMAT_WRAP_WIDTH;
    usize        offset                  = 0;
    bool         just_emitted_blank_line = false;

    while (offset < text.count) {
        usize line_end = offset;
        while (line_end < text.count && text.data[line_end] != '\n') {
            line_end++;
        }

        bool has_newline = line_end < text.count && text.data[line_end] == '\n';
        string line      = string_from(text.data + offset, line_end - offset);
        if (format_is_blank_line(line)) {
            if (sb.size > 0 && !just_emitted_blank_line) {
                sb_append_char(&sb, '\n');
                just_emitted_blank_line = true;
            }
            offset = has_newline ? line_end + 1 : line_end;
            continue;
        }

        string indent       = {0};
        string comment_body = {0};
        if (!format_parse_comment_line(line, &indent, &comment_body)) {
            usize block_start     = offset;
            usize block_end       = has_newline ? line_end + 1 : line_end;
            u32   token_index     = 0;
            i32   delimiter_depth = 0;

            while (token_index < array_count(lexer.tokens) &&
                   lexer.tokens[token_index].offset < block_start) {
                token_index++;
            }
            format_advance_delimiter_depth(
                &lexer, &token_index, block_end, &delimiter_depth);

            while (block_end < text.count) {
                usize next_line_end = block_end;
                while (next_line_end < text.count &&
                       text.data[next_line_end] != '\n') {
                    next_line_end++;
                }

                bool   next_has_newline = next_line_end < text.count &&
                                          text.data[next_line_end] == '\n';
                string next_line   = string_from(text.data + block_end,
                                                 next_line_end - block_end);
                string next_indent = {0};
                string next_body   = {0};

                if (format_parse_comment_line(
                        next_line, &next_indent, &next_body) &&
                    delimiter_depth == 0) {
                    break;
                }

                block_end =
                    next_has_newline ? next_line_end + 1 : next_line_end;
                format_advance_delimiter_depth(
                    &lexer, &token_index, block_end, &delimiter_depth);
            }

            string block_text =
                string_from(text.data + block_start, block_end - block_start);
            bool ok =
                format_emit_code_block(&sb,
                                       (NerdSource){
                                           .source      = block_text,
                                           .source_path = source.source_path,
                                       });
            if (!ok) {
                ok = format_emit_recovered_code_block(
                    &sb,
                    (NerdSource){
                        .source      = block_text,
                        .source_path = source.source_path,
                    });
            }
            if (!ok) {
                format_trivia_done(&trivia);
                lex_done(&lexer);
                compiler_memory_profile_end(COMPILER_STAGE_FORMATTER,
                                            COMPILER_PHASE_FORMAT_SOURCE,
                                            memory_before);
                return false;
            }
            offset                  = block_end;
            just_emitted_blank_line = false;
            continue;
        }

        Arena paragraph_arena = {0};
        arena_init(&paragraph_arena);
        string paragraph = {0};
        if (indent.count == 0 && sb.size > 0 && !just_emitted_blank_line) {
            sb_append_char(&sb, '\n');
            just_emitted_blank_line = true;
        }

        while (true) {
            if (format_comment_body_is_protected(comment_body)) {
                if (paragraph.count > 0) {
                    format_emit_comment_paragraph(
                        &sb, indent, paragraph, wrap_width);
                    paragraph = (string){0};
                }
                sb_append_string(&sb, indent);
                sb_append_cstr(&sb, "--");
                sb_append_string(&sb, comment_body);
                sb_append_char(&sb, '\n');
                just_emitted_blank_line = false;
            } else {
                string body = format_trim_ascii(comment_body);
                if (body.count == 0) {
                    if (paragraph.count > 0) {
                        format_emit_comment_paragraph(
                            &sb, indent, paragraph, wrap_width);
                        paragraph = (string){0};
                    }
                    sb_append_string(&sb, indent);
                    sb_append_cstr(&sb, "--");
                    sb_append_char(&sb, '\n');
                    just_emitted_blank_line = false;
                } else if (paragraph.count == 0) {
                    paragraph =
                        string_format(&paragraph_arena, STRINGP, STRINGV(body));
                } else {
                    paragraph = string_format(&paragraph_arena,
                                              STRINGP " " STRINGP,
                                              STRINGV(paragraph),
                                              STRINGV(body));
                }
            }

            offset = has_newline ? line_end + 1 : line_end;
            if (offset >= text.count) {
                break;
            }

            line_end = offset;
            while (line_end < text.count && text.data[line_end] != '\n') {
                line_end++;
            }
            has_newline = line_end < text.count && text.data[line_end] == '\n';
            line        = string_from(text.data + offset, line_end - offset);

            string next_indent = {0};
            string next_body   = {0};
            if (!format_parse_comment_line(line, &next_indent, &next_body) ||
                !string_eq(indent, next_indent)) {
                break;
            }

            comment_body = next_body;
        }

        if (paragraph.count > 0) {
            format_emit_comment_paragraph(&sb, indent, paragraph, wrap_width);
        }

        arena_done(&paragraph_arena);
        just_emitted_blank_line = false;
    }

    if (sb.size > 0 && sb.data[sb.size - 1] != '\n') {
        sb_append_char(&sb, '\n');
    }

    *out_text = sb_to_string(&sb);
    format_trivia_done(&trivia);
    lex_done(&lexer);
    compiler_memory_profile_end(
        COMPILER_STAGE_FORMATTER, COMPILER_PHASE_FORMAT_SOURCE, memory_before);
    return true;
}

//------------------------------------------------------------------------------
// Format one source file into an arena-owned string.

bool format_file_to_string(cstr input_path, Arena* arena, string* out_text)
{
    FileMap map  = {0};
    string  text = filemap_load(input_path, &map);
    if (text.data == NULL) {
        return false;
    }

    bool ok = format_source(
        (NerdSource){
            .source      = text,
            .source_path = s(input_path),
        },
        arena,
        out_text);

    filemap_unload(&map);
    return ok;
}

//------------------------------------------------------------------------------
// Format one source file and save the result to the given output path.

bool format_file(cstr input_path, cstr output_path)
{
    Arena arena = {0};
    arena_init(&arena);

    string rendered = {0};
    bool   ok       = format_file_to_string(input_path, &arena, &rendered);
    if (!ok) {
        arena_done(&arena);
        return false;
    }

    FILE* file = fopen(output_path, "wb");
    if (!file) {
        arena_done(&arena);
        return error_runtime("Failed to open file for writing: %s",
                             output_path);
    }

    usize written      = fwrite(rendered.data, 1, rendered.count, file);
    bool  close_failed = fclose(file) != 0;
    if (written != rendered.count || close_failed) {
        arena_done(&arena);
        return error_runtime("Failed to write formatted file: %s", output_path);
    }

    arena_done(&arena);
    return true;
}

//------------------------------------------------------------------------------
