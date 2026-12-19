//------------------------------------------------------------------------------
// Lexical Analysis API implementation
//
// Copyright (C)2026 Matt Davies, all rights reserved
//------------------------------------------------------------------------------

#include <compiler/error/error.h>
#include <compiler/lexer/lexer.h>
#include <errno.h>

#define LEXER_ARRAY_INIT_CAPACITY 256

internal bool
lexer_emit_string_token(Lexer* lexer, usize offset, const u8* text, usize count)
{
    if (lexer->string_arena.data == NULL) {
        arena_init(&lexer->string_arena);
    }

    u8* buffer = (u8*)arena_alloc(&lexer->string_arena, count);
    if (count > 0) {
        memcpy(buffer, text, count);
    }

    array_push(lexer->tokens,
               (Token){.kind = TK_String, .offset = (u32)offset});
    array_push(lexer->strings, string_from(buffer, count));
    return true;
}

internal bool lexer_lex_one_token(NerdSource source,
                                  string     source_code,
                                  usize*     io_index,
                                  Lexer*     lexer,
                                  bool       allow_interpolation_start);
internal u8 lexer_decode_escape(string source_code, usize* io_index, u8 quote);

internal bool lexer_is_decimal_digit(u8 c) { return c >= '0' && c <= '9'; }

internal bool lexer_is_ascii_letter(u8 c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

internal bool lexer_is_number_tail(u8 c)
{
    return lexer_is_decimal_digit(c) || lexer_is_ascii_letter(c) || c == '_';
}

internal bool lexer_digit_value(u8 c, u32 base, u32* out_digit)
{
    u32 digit;
    if (c >= '0' && c <= '9') {
        digit = (u32)(c - '0');
    } else if (c >= 'a' && c <= 'f') {
        digit = 10 + (u32)(c - 'a');
    } else if (c >= 'A' && c <= 'F') {
        digit = 10 + (u32)(c - 'A');
    } else {
        return false;
    }

    if (digit >= base) {
        return false;
    }

    *out_digit = digit;
    return true;
}

internal bool lexer_lex_integer_digits(NerdSource source,
                                       string     source_code,
                                       usize      start,
                                       usize*     io_index,
                                       u32        base,
                                       u64*       out_value,
                                       bool*      out_had_separator)
{
    usize i                  = *io_index;
    u64   total              = 0;
    bool  has_digit          = false;
    bool  last_was_separator = false;
    bool  had_separator      = false;

    while (i < source_code.count) {
        if (source_code.data[i] == '_') {
            if (!has_digit || last_was_separator) {
                return error_0103_invalid_number_literal(
                    source, (ErrorSpan){.start = start, .end = i + 1}, '_');
            }
            i++;
            last_was_separator = true;
            had_separator      = true;
            continue;
        }

        u32 digit;
        if (!lexer_digit_value(source_code.data[i], base, &digit)) {
            if (lexer_is_number_tail(source_code.data[i])) {
                return error_0103_invalid_number_literal(
                    source,
                    (ErrorSpan){.start = start, .end = i + 1},
                    source_code.data[i]);
            }
            break;
        }

        if (total > (U64_MAX - digit) / base) {
            return error_0101_integer_literal_too_large(
                source, (ErrorSpan){.start = start, .end = i + 1});
        }

        total = total * base + digit;
        i++;
        has_digit          = true;
        last_was_separator = false;
    }

    if (!has_digit || last_was_separator) {
        char invalid_char = last_was_separator ? '_' : source_code.data[i - 1];
        return error_0103_invalid_number_literal(
            source, (ErrorSpan){.start = start, .end = i}, invalid_char);
    }

    *io_index          = i;
    *out_value         = total;
    *out_had_separator = had_separator;
    return true;
}

internal bool lexer_lex_decimal_separator_digits(NerdSource source,
                                                 string     source_code,
                                                 usize      start,
                                                 usize*     io_index)
{
    usize i                  = *io_index;
    bool  has_digit          = false;
    bool  last_was_separator = false;

    while (i < source_code.count) {
        if (source_code.data[i] == '_') {
            if (!has_digit || last_was_separator) {
                return error_0103_invalid_number_literal(
                    source, (ErrorSpan){.start = start, .end = i + 1}, '_');
            }
            i++;
            last_was_separator = true;
            continue;
        }

        if (!lexer_is_decimal_digit(source_code.data[i])) {
            if (source_code.data[i] != 'e' && source_code.data[i] != 'E' &&
                lexer_is_number_tail(source_code.data[i])) {
                return error_0103_invalid_number_literal(
                    source,
                    (ErrorSpan){.start = start, .end = i + 1},
                    source_code.data[i]);
            }
            break;
        }

        i++;
        has_digit          = true;
        last_was_separator = false;
    }

    if (!has_digit || last_was_separator) {
        char invalid_char = last_was_separator ? '_' : source_code.data[i - 1];
        return error_0103_invalid_number_literal(
            source, (ErrorSpan){.start = start, .end = i}, invalid_char);
    }

    *io_index = i;
    return true;
}

internal bool lexer_lex_string_literal(NerdSource source,
                                       string     source_code,
                                       usize*     io_index,
                                       Lexer*     lexer,
                                       TokenKind  token_kind,
                                       usize      token_offset)
{
    usize start = *io_index;
    usize i     = start + 1;

    if (lexer->string_arena.data == NULL) {
        arena_init(&lexer->string_arena);
    }

    usize capacity = source_code.count - start;
    u8*   buffer   = (u8*)arena_alloc(&lexer->string_arena, capacity);
    usize length   = 0;
    bool  closed   = false;

    while (i < source_code.count) {
        u8 ch = source_code.data[i++];
        if (ch == '"') {
            closed = true;
            break;
        }

        if (ch == '\\' && i < source_code.count) {
            u8 escaped = source_code.data[i++];
            switch (escaped) {
            case '"':
                ch = '"';
                break;
            case '\\':
                ch = '\\';
                break;
            case 'n':
                ch = '\n';
                break;
            case 'r':
                ch = '\r';
                break;
            case 't':
                ch = '\t';
                break;
            case '0':
                ch = '\0';
                break;
            case 'a':
                ch = '\a';
                break;
            case 'b':
                ch = '\b';
                break;
            case 'f':
                ch = '\f';
                break;
            case 'v':
                ch = '\v';
                break;
            case 'x':
                {
                    u8  value  = 0;
                    u32 digits = 0;
                    while (i < source_code.count && digits < 2) {
                        u8 hex    = source_code.data[i];
                        u8 nibble = 0;
                        if (hex >= '0' && hex <= '9') {
                            nibble = (u8)(hex - '0');
                        } else if (hex >= 'a' && hex <= 'f') {
                            nibble = (u8)(10 + (hex - 'a'));
                        } else if (hex >= 'A' && hex <= 'F') {
                            nibble = (u8)(10 + (hex - 'A'));
                        } else {
                            break;
                        }
                        value = (u8)((value << 4) | nibble);
                        ++digits;
                        ++i;
                    }
                    ch = digits == 0 ? 'x' : value;
                }
                break;
            default:
                ch = escaped;
                break;
            }
        }

        buffer[length++] = ch;
    }

    if (!closed) {
        return error_0106_unterminated_string_literal(
            source, (ErrorSpan){.start = start, .end = i});
    }

    array_push(lexer->tokens,
               (Token){.kind = token_kind, .offset = (u32)token_offset});
    array_push(lexer->strings, string_from(buffer, length));
    *io_index = i;
    return true;
}

internal bool
lexer_source_starts_with(string source_code, usize offset, cstr prefix)
{
    usize length = strlen(prefix);
    return offset + length <= source_code.count &&
           memcmp(source_code.data + offset, prefix, length) == 0;
}

internal bool lexer_is_line_whitespace(u8 ch)
{
    return ch == ' ' || ch == '\t';
}

internal usize lexer_line_start_before(string source_code, usize offset)
{
    usize line_start = offset;
    while (line_start > 0 && source_code.data[line_start - 1] != '\n' &&
           source_code.data[line_start - 1] != '\r') {
        line_start--;
    }
    return line_start;
}

internal bool
lexer_span_is_line_whitespace(string source_code, usize start, usize end)
{
    for (usize i = start; i < end && i < source_code.count; ++i) {
        if (!lexer_is_line_whitespace(source_code.data[i])) {
            return false;
        }
    }
    return true;
}

internal bool
lexer_line_is_blank_until_newline(string source_code, usize start, usize end)
{
    for (usize i = start; i < end && i < source_code.count; ++i) {
        u8 ch = source_code.data[i];
        if (ch == '\n' || ch == '\r') {
            return true;
        }
        if (!lexer_is_line_whitespace(ch)) {
            return false;
        }
    }
    return true;
}

internal usize lexer_skip_triple_string_line_indent(string source_code,
                                                    usize  line_start,
                                                    usize  line_end,
                                                    string indent)
{
    if (indent.count == 0) {
        return line_start;
    }

    if (line_start + indent.count <= line_end &&
        memcmp(source_code.data + line_start, indent.data, indent.count) == 0) {
        return line_start + indent.count;
    }

    if (lexer_line_is_blank_until_newline(source_code, line_start, line_end)) {
        usize cursor = line_start;
        usize count  = 0;
        while (cursor < line_end && count < indent.count &&
               lexer_is_line_whitespace(source_code.data[cursor])) {
            cursor++;
            count++;
        }
        return cursor;
    }

    return line_start;
}

internal bool lexer_lex_triple_string_literal(NerdSource source,
                                              string     source_code,
                                              usize*     io_index,
                                              Lexer*     lexer,
                                              usize      token_offset)
{
    usize start  = *io_index;
    usize i      = start + 3;
    bool  closed = false;

    while (i < source_code.count) {
        if (source_code.data[i] == '\\') {
            i += i + 1 < source_code.count ? 2 : 1;
            continue;
        }
        if (lexer_source_starts_with(source_code, i, "\"\"\"")) {
            closed = true;
            break;
        }
        i++;
    }

    if (!closed) {
        return error_0106_unterminated_string_literal(
            source, (ErrorSpan){.start = start, .end = i});
    }

    usize body_start = start + 3;
    usize body_end   = i;
    if (body_start < body_end && source_code.data[body_start] == '\r' &&
        body_start + 1 < body_end && source_code.data[body_start + 1] == '\n') {
        body_start += 2;
    } else if (body_start < body_end &&
               (source_code.data[body_start] == '\n' ||
                source_code.data[body_start] == '\r')) {
        body_start += 1;
    }

    usize  close_line_start = lexer_line_start_before(source_code, body_end);
    string indent           = {0};
    if (lexer_span_is_line_whitespace(
            source_code, close_line_start, body_end)) {
        indent = string_from(source_code.data + close_line_start,
                             body_end - close_line_start);
        if (body_start > close_line_start) {
            body_start = body_end;
        }
    }

    if (lexer->string_arena.data == NULL) {
        arena_init(&lexer->string_arena);
    }

    usize capacity   = body_end >= body_start ? body_end - body_start : 0;
    u8*   buffer     = (u8*)arena_alloc(&lexer->string_arena, capacity);
    usize length     = 0;
    usize line_start = body_start;
    while (line_start < body_end) {
        usize line_end = line_start;
        while (line_end < body_end && source_code.data[line_end] != '\n' &&
               source_code.data[line_end] != '\r') {
            line_end++;
        }

        usize cursor = lexer_skip_triple_string_line_indent(
            source_code, line_start, line_end, indent);
        while (cursor < line_end) {
            u8 ch = source_code.data[cursor++];
            if (ch == '\\' && cursor < line_end) {
                ch = lexer_decode_escape(source_code, &cursor, '"');
            }
            buffer[length++] = ch;
        }

        if (line_end < body_end) {
            if (source_code.data[line_end] == '\r' && line_end + 1 < body_end &&
                source_code.data[line_end + 1] == '\n') {
                line_end += 2;
            } else {
                line_end += 1;
            }
            buffer[length++] = '\n';
        }
        line_start = line_end;
    }

    array_push(lexer->tokens,
               (Token){.kind = TK_String, .offset = (u32)token_offset});
    array_push(lexer->strings, string_from(buffer, length));
    *io_index = body_end + 3;
    return true;
}

internal bool lexer_hex_nibble(u8 ch, u8* out_nibble)
{
    if (ch >= '0' && ch <= '9') {
        *out_nibble = (u8)(ch - '0');
        return true;
    }
    if (ch >= 'a' && ch <= 'f') {
        *out_nibble = (u8)(10 + (ch - 'a'));
        return true;
    }
    if (ch >= 'A' && ch <= 'F') {
        *out_nibble = (u8)(10 + (ch - 'A'));
        return true;
    }
    return false;
}

internal u8 lexer_decode_escape(string source_code, usize* io_index, u8 quote)
{
    u8 escaped = source_code.data[(*io_index)++];
    switch (escaped) {
    case '\\':
        return '\\';
    case 'n':
        return '\n';
    case 'r':
        return '\r';
    case 't':
        return '\t';
    case '0':
        return '\0';
    case 'a':
        return '\a';
    case 'b':
        return '\b';
    case 'f':
        return '\f';
    case 'v':
        return '\v';
    case '{':
        return '{';
    case '}':
        return '}';
    case 'x':
        {
            u8  value  = 0;
            u32 digits = 0;
            while (*io_index < source_code.count && digits < 2) {
                u8 nibble = 0;
                if (!lexer_hex_nibble(source_code.data[*io_index], &nibble)) {
                    break;
                }
                value = (u8)((value << 4) | nibble);
                ++digits;
                ++(*io_index);
            }
            return digits == 0 ? 'x' : value;
        }
    default:
        return escaped == quote ? quote : escaped;
    }
}

internal usize lexer_decode_utf8_first(const u8* data, usize count, u32* out_cp)
{
    if (count == 0) {
        return 0;
    }

    u8 b0 = data[0];
    if (b0 < 0x80) {
        *out_cp = b0;
        return 1;
    }
    if ((b0 & 0xE0) == 0xC0) {
        if (count < 2 || (data[1] & 0xC0) != 0x80) {
            return 0;
        }
        u32 cp = ((u32)(b0 & 0x1F) << 6) | (u32)(data[1] & 0x3F);
        if (cp < 0x80) {
            return 0;
        }
        *out_cp = cp;
        return 2;
    }
    if ((b0 & 0xF0) == 0xE0) {
        if (count < 3 || (data[1] & 0xC0) != 0x80 || (data[2] & 0xC0) != 0x80) {
            return 0;
        }
        u32 cp = ((u32)(b0 & 0x0F) << 12) | ((u32)(data[1] & 0x3F) << 6) |
                 (u32)(data[2] & 0x3F);
        if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) {
            return 0;
        }
        *out_cp = cp;
        return 3;
    }
    if ((b0 & 0xF8) == 0xF0) {
        if (count < 4 || (data[1] & 0xC0) != 0x80 || (data[2] & 0xC0) != 0x80 ||
            (data[3] & 0xC0) != 0x80) {
            return 0;
        }
        u32 cp = ((u32)(b0 & 0x07) << 18) | ((u32)(data[1] & 0x3F) << 12) |
                 ((u32)(data[2] & 0x3F) << 6) | (u32)(data[3] & 0x3F);
        if (cp < 0x10000 || cp > 0x10FFFF) {
            return 0;
        }
        *out_cp = cp;
        return 4;
    }
    return 0;
}

internal bool lexer_lex_packed_integer_literal(NerdSource source,
                                               string     source_code,
                                               usize*     io_index,
                                               Lexer*     lexer)
{
    usize start = *io_index;
    usize i     = start + 1;
    u8    data[8];
    u32   bytes  = 0;
    bool  closed = false;

    while (i < source_code.count) {
        u8 ch = source_code.data[i++];
        if (ch == '\'') {
            closed = true;
            break;
        }
        if (ch == '\n' || ch == '\r') {
            break;
        }
        if (ch == '\\' && i < source_code.count) {
            ch = lexer_decode_escape(source_code, &i, '\'');
        }

        if (bytes >= 8) {
            return error_0108_packed_integer_literal_too_large(
                source, (ErrorSpan){.start = start, .end = i});
        }

        data[bytes] = ch;
        bytes++;
    }

    if (!closed) {
        return error_0107_unterminated_packed_integer_literal(
            source, (ErrorSpan){.start = start, .end = i});
    }

    u64   value    = 0;
    u32   cp       = 0;
    usize consumed = lexer_decode_utf8_first(data, bytes, &cp);
    if (bytes > 0 && consumed == bytes) {
        value = cp;
    } else {
        for (u32 byte = 0; byte < bytes; ++byte) {
            value = (value << 8) | data[byte];
        }
    }

    array_push(lexer->tokens,
               (Token){.kind = TK_Integer, .offset = (u32)start});
    array_push(lexer->integers, value);
    *io_index = i;
    return true;
}

internal bool lexer_lex_interpolated_text(NerdSource source,
                                          string     source_code,
                                          usize      interpolation_start,
                                          usize*     io_index,
                                          Lexer*     lexer);

internal bool lexer_lex_interpolated_expr(NerdSource source,
                                          string     source_code,
                                          usize      interpolation_start,
                                          usize*     io_index,
                                          Lexer*     lexer,
                                          u32        brace_depth)
{
    usize i                = *io_index;
    usize expression_start = i - 1;
    u32   depth            = brace_depth;
    u32   parentheses = 0, brackets = 0;
    usize parentheses_start = 0, brackets_start = 0;
    usize possible_quote = source_code.count, possible_delimiter = 0;
    char  possible_closer = 0;

    while (i < source_code.count) {
        if (depth == 1 && source_code.data[i] == '"' &&
            array_count(lexer->tokens) > 0) {
            TokenKind previous =
                lexer->tokens[array_count(lexer->tokens) - 1].kind;
            bool ends_expression = false;
            switch (previous) {
            case TK_Integer:
            case TK_Float:
            case TK_String:
            case TK_CString:
            case TK_InterpolatedStringEnd:
            case TK_InterpolationFormat:
            case TK_Symbol:
            case TK_RParen:
            case TK_RBracket:
            case TK_RBrace:
            case TK_yes:
            case TK_no:
            case TK_nil:
            case TK_undefined:
                ends_expression = true;
                break;
            default:
                break;
            }
            // A quoted operand is legal inside interpolation (calls, matches,
            // nested strings). A quote after a complete operand at the outer
            // brace level instead indicates a missing interpolation closer.
            if (ends_expression) {
                usize delimiter =
                    parentheses ? parentheses_start : brackets_start;
                char closer = parentheses ? ')' : brackets ? ']' : 0;
                if (possible_quote < source_code.count) {
                    delimiter = possible_delimiter;
                    closer    = possible_closer;
                }
                return error_0110_unterminated_interpolation(
                    source,
                    (ErrorSpan){.start = expression_start,
                                .end   = expression_start + 1},
                    (ErrorSpan){.start = delimiter, .end = delimiter + 1},
                    closer,
                    possible_quote < source_code.count ? possible_quote : i);
            }
        }
        if (depth == 1 && parentheses == 0 && brackets == 0 &&
            source_code.data[i] == ':') {
            usize start = i++;
            while (i < source_code.count && source_code.data[i] != '}' &&
                   source_code.data[i] != '"' && source_code.data[i] != '\n' &&
                   source_code.data[i] != '\r') {
                ++i;
            }
            array_push(
                lexer->tokens,
                (Token){.kind = TK_InterpolationFormat, .offset = (u32)start});
            continue;
        }
        if (source_code.data[i] == '{') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_LBrace, .offset = (u32)i});
            ++depth;
            ++i;
            continue;
        }

        if (source_code.data[i] == '}') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_RBrace, .offset = (u32)i});
            --depth;
            ++i;
            if (depth == 0) {
                *io_index = i;
                return lexer_lex_interpolated_text(
                    source, source_code, interpolation_start, io_index, lexer);
            }
            continue;
        }

        u8 delimiter = source_code.data[i];
        if (delimiter == '(') {
            if (!parentheses) {
                parentheses_start = i;
            }
            ++parentheses;
        }
        if (delimiter == ')' && parentheses) {
            --parentheses;
        }
        if (delimiter == '[') {
            if (!brackets) {
                brackets_start = i;
            }
            ++brackets;
        }
        if (delimiter == ']' && brackets) {
            --brackets;
        }
        *io_index = i;
        if (!lexer_lex_one_token(source, source_code, io_index, lexer, true)) {
            return false;
        }
        // A missing '}' can make the outer closing quote consume later source
        // as a multiline nested literal. Keep its origin for a later error,
        // without rejecting valid multiline strings inside interpolation.
        if (depth == 1 && delimiter == '"' &&
            possible_quote == source_code.count &&
            (memchr(source_code.data + i, '\n', *io_index - i) != NULL ||
             memchr(source_code.data + i, '\r', *io_index - i) != NULL)) {
            possible_quote = i;
            possible_delimiter =
                parentheses ? parentheses_start : brackets_start;
            possible_closer = parentheses ? ')' : brackets ? ']' : 0;
        }
        i = *io_index;
    }

    usize delimiter = parentheses ? parentheses_start : brackets_start;
    char  closer    = parentheses ? ')' : brackets ? ']' : 0;
    if (possible_quote < source_code.count) {
        delimiter = possible_delimiter;
        closer    = possible_closer;
    }
    return error_0110_unterminated_interpolation(
        source,
        (ErrorSpan){.start = expression_start, .end = expression_start + 1},
        (ErrorSpan){.start = delimiter, .end = delimiter + 1},
        closer,
        possible_quote);
}

internal bool lexer_lex_interpolated_text(NerdSource source,
                                          string     source_code,
                                          usize      interpolation_start,
                                          usize*     io_index,
                                          Lexer*     lexer)
{
    usize chunk_start = *io_index;
    usize i           = *io_index;

    if (lexer->string_arena.data == NULL) {
        arena_init(&lexer->string_arena);
    }

    // Size the scratch buffer to this text chunk only: it ends at the closing
    // quote or the next '{'. Each escape decodes to one byte, so the source
    // span is an upper bound.
    usize chunk_end = chunk_start;
    while (chunk_end < source_code.count) {
        u8 c = source_code.data[chunk_end];
        if (c == '"' || c == '{') {
            break;
        }
        chunk_end += (c == '\\' && chunk_end + 1 < source_code.count) ? 2 : 1;
    }
    usize capacity = chunk_end - chunk_start;
    u8*   buffer   = (u8*)arena_alloc(&lexer->string_arena, capacity);
    usize length   = 0;

    while (i < source_code.count) {
        u8 ch = source_code.data[i++];

        if (ch == '"') {
            if (length > 0) {
                lexer_emit_string_token(lexer, chunk_start, buffer, length);
            }
            array_push(lexer->tokens,
                       (Token){.kind   = TK_InterpolatedStringEnd,
                               .offset = (u32)(i - 1)});
            *io_index = i;
            return true;
        }

        if (ch == '{') {
            if (length > 0) {
                lexer_emit_string_token(lexer, chunk_start, buffer, length);
            }
            array_push(lexer->tokens,
                       (Token){.kind = TK_LBrace, .offset = (u32)(i - 1)});
            *io_index = i;
            return lexer_lex_interpolated_expr(
                source, source_code, interpolation_start, io_index, lexer, 1);
        }

        if (ch == '\\' && i < source_code.count) {
            ch = lexer_decode_escape(source_code, &i, '"');
        }

        buffer[length++] = ch;
    }

    return error_0106_unterminated_string_literal(
        source,
        (ErrorSpan){.start = interpolation_start, .end = source_code.count});
}

internal bool lexer_lex_one_token(NerdSource source,
                                  string     source_code,
                                  usize*     io_index,
                                  Lexer*     lexer,
                                  bool       allow_interpolation_start)
{
    usize i = *io_index;
    u8    c = source_code.data[i];

    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
        *io_index = i + 1;
        return true;
    }

    if (c == '-' && i + 1 < source_code.count &&
        source_code.data[i + 1] == '-') {
        usize start = i;
        i += 2;
        while (i < source_code.count && source_code.data[i] != '\n') {
            i++;
        }
        if (lexer->mode == LEXER_MODE_FORMAT) {
            if (lexer->comment_arena.data == NULL) {
                arena_init(&lexer->comment_arena);
            }

            string comment_text =
                string_from(source_code.data + start + 2, i - start - 2);
            u8* copied =
                (u8*)arena_alloc(&lexer->comment_arena, comment_text.count);
            if (comment_text.count > 0) {
                memcpy(copied, comment_text.data, comment_text.count);
            }

            array_push(lexer->comment_indices, array_count(lexer->comments));
            array_push(lexer->comments,
                       (LexerComment){
                           .offset      = (u32)start,
                           .end_offset  = (u32)i,
                           .token_index = (u32)array_count(lexer->tokens),
                           .text = string_from(copied, comment_text.count),
                       });
        }
        *io_index = i;
        return true;
    }

    if (c == 0xc2 && i + 1 < source_code.count &&
        source_code.data[i + 1] == 0xac) {
        lexer->source.source = string_from(source_code.data, i);
        *io_index            = source_code.count;
        return true;
    }

    if (allow_interpolation_start && c == '$' && i + 1 < source_code.count &&
        source_code.data[i + 1] == '"') {
        array_push(
            lexer->tokens,
            (Token){.kind = TK_InterpolatedStringStart, .offset = (u32)i});
        i += 2;
        *io_index = i;
        return lexer_lex_interpolated_text(
            source, source_code, i - 2, io_index, lexer);
    }

    if (c == '+' && i + 1 < source_code.count &&
        source_code.data[i + 1] == '"') {
        array_push(
            lexer->tokens,
            (Token){.kind = TK_StringContinuationStart, .offset = (u32)i});
        i += 2;
        *io_index = i;
        return lexer_lex_interpolated_text(
            source, source_code, i - 2, io_index, lexer);
    }

    if (lexer_is_decimal_digit(c)) {
        usize start         = i;
        u64   total         = 0;
        u32   base          = 10;
        bool  had_separator = false;

        if (c == '0' && i + 1 < source_code.count) {
            if (source_code.data[i + 1] == 'x') {
                base = 16;
                i += 2;
            } else if (source_code.data[i + 1] == 'b') {
                base = 2;
                i += 2;
            } else if (source_code.data[i + 1] == 'o') {
                base = 8;
                i += 2;
            }
        }

        bool tuple_field =
            array_count(lexer->tokens) > 0 &&
            lexer->tokens[array_count(lexer->tokens) - 1].kind == TK_Dot;
        usize probe = i;
        while (probe < source_code.count &&
               (lexer_is_decimal_digit(source_code.data[probe]) ||
                source_code.data[probe] == '_')) {
            probe++;
        }
        bool decimal_float =
            !tuple_field && base == 10 && probe < source_code.count &&
            (source_code.data[probe] == 'e' || source_code.data[probe] == 'E' ||
             (source_code.data[probe] == '.' && probe + 1 < source_code.count &&
              (lexer_is_decimal_digit(source_code.data[probe + 1]) ||
               source_code.data[probe + 1] == '_')));
        if (decimal_float) {
            if (!lexer_lex_decimal_separator_digits(
                    source, source_code, start, &i)) {
                return false;
            }
        } else if (!lexer_lex_integer_digits(source,
                                             source_code,
                                             start,
                                             &i,
                                             base,
                                             &total,
                                             &had_separator)) {
            return false;
        }

        UNUSED(had_separator);

        bool is_float = !tuple_field && base == 10 &&
                        i + 1 < source_code.count &&
                        source_code.data[i] == '.' &&
                        (lexer_is_decimal_digit(source_code.data[i + 1]) ||
                         source_code.data[i + 1] == '_');
        if (is_float) {
            i++;
            if (!lexer_lex_decimal_separator_digits(
                    source, source_code, start, &i)) {
                return false;
            }
        }
        if (!tuple_field && base == 10 && i < source_code.count &&
            (source_code.data[i] == 'e' || source_code.data[i] == 'E')) {
            is_float       = true;
            usize exponent = i++;
            if (i < source_code.count &&
                (source_code.data[i] == '+' || source_code.data[i] == '-')) {
                i++;
            }
            if (i >= source_code.count ||
                !lexer_is_decimal_digit(source_code.data[i])) {
                return error_0109_invalid_exponent(
                    source,
                    (ErrorSpan){.start = exponent,
                                .end   = i < source_code.count ? i + 1 : i});
            }
            if (!lexer_lex_decimal_separator_digits(
                    source, source_code, start, &i)) {
                return false;
            }
        }
        if (is_float) {
            usize literal_len = i - start;
            if (lexer->string_arena.data == NULL) {
                arena_init(&lexer->string_arena);
            }

            char* buffer =
                (char*)arena_alloc(&lexer->string_arena, literal_len + 1);
            usize sanitized_len = 0;
            for (usize j = start; j < i; ++j) {
                if (source_code.data[j] != '_') {
                    buffer[sanitized_len++] = (char)source_code.data[j];
                }
            }
            buffer[sanitized_len] = '\0';

            errno                 = 0;
            f64 value             = strtod(buffer, NULL);
            if (errno == ERANGE) {
                return error_0103_invalid_number_literal(
                    source,
                    (ErrorSpan){.start = start, .end = i},
                    buffer[sanitized_len - 1]);
            }

            array_push(lexer->tokens,
                       (Token){.kind = TK_Float, .offset = (u32)start});
            array_push(lexer->floats, value);
        } else {
            array_push(lexer->tokens,
                       (Token){.kind = TK_Integer, .offset = (u32)start});
            array_push(lexer->integers, total);
        }

        if (i < source_code.count &&
            lexer_is_number_tail(source_code.data[i])) {
            return error_0103_invalid_number_literal(
                source,
                (ErrorSpan){.start = start, .end = i + 1},
                source_code.data[i]);
        }

        *io_index = i;
        return true;
    }

    if (c == '"') {
        if (lexer_source_starts_with(source_code, *io_index, "\"\"\"")) {
            return lexer_lex_triple_string_literal(
                source, source_code, io_index, lexer, *io_index);
        }
        return lexer_lex_string_literal(
            source, source_code, io_index, lexer, TK_String, *io_index);
    }

    if (c == 'c' && i + 1 < source_code.count &&
        source_code.data[i + 1] == '"') {
        *io_index = i + 1;
        return lexer_lex_string_literal(
            source, source_code, io_index, lexer, TK_CString, i);
    }

    if (c == '\'') {
        return lexer_lex_packed_integer_literal(
            source, source_code, io_index, lexer);
    }

    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') {
        usize start = i;
        while (i < source_code.count &&
               ((source_code.data[i] >= 'a' && source_code.data[i] <= 'z') ||
                (source_code.data[i] >= 'A' && source_code.data[i] <= 'Z') ||
                (source_code.data[i] >= '0' && source_code.data[i] <= '9') ||
                source_code.data[i] == '_')) {
            i++;
        }
        string str = string_from(source_code.data + start, i - start);

        struct {
            cstr      name;
            u8        length;
            TokenKind kind;
        } keywords[] = {
            {"fn", 2, TK_fn},
            {"for", 3, TK_for},
            {"on", 2, TK_on},
            {"else", 4, TK_else},
            {"defer", 5, TK_defer},
            {"undo", 4, TK_undo},
            {"assert", 6, TK_assert},
            {"break", 5, TK_break},
            {"again", 5, TK_again},
            {"return", 6, TK_return},
            {"plex", 4, TK_plex},
            {"union", 5, TK_union},
            {"enum", 4, TK_enum},
            {"ffi", 3, TK_ffi},
            {"intrinsic", 9, TK_intrinsic},
            {"use", 3, TK_use},
            {"pub", 3, TK_pub},
            {"impl", 4, TK_impl},
            {"trait", 5, TK_trait},
            {"where", 5, TK_where},
            {"pragma", 6, TK_pragma},
            {"with", 4, TK_with},
            {"in", 2, TK_in},
            {"as", 2, TK_as},
            {"yes", 3, TK_yes},
            {"no", 2, TK_no},
            {"nil", 3, TK_nil},
            {"undefined", 9, TK_undefined},
            {NULL, 0, 0},
        };

        bool is_keyword = false;
        for (usize k = 0; keywords[k].name != NULL; k++) {
            if (str.count == keywords[k].length &&
                memcmp(str.data, keywords[k].name, str.count) == 0) {
                array_push(
                    lexer->tokens,
                    (Token){.kind = keywords[k].kind, .offset = (u32)start});
                is_keyword = true;
                break;
            }
        }
        if (!is_keyword) {
            InternAddResult added_result;
            u32             handle = lex_add_symbol(lexer, str, &added_result);
            switch (added_result) {
            case INTERN_ADD_IS_NEW:
            case INTERN_ADD_ALREADY_EXISTS:
                break;
            case INTERN_ADD_TOO_MANY_STRINGS:
                return error_0105_too_many_symbols(source);
            case INTERN_ADD_STRING_TOO_LONG:
                return error_0104_symbol_too_long(
                    source, (ErrorSpan){.start = start, .end = i});
            }

            array_push(lexer->symbol_handles, handle);
            array_push(lexer->tokens,
                       (Token){.kind = TK_Symbol, .offset = (u32)start});
        }

        *io_index = i;
        return true;
    }

    if (c == '+') {
        if (i + 1 < source_code.count && source_code.data[i + 1] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_PlusEqual, .offset = (u32)i});
            *io_index = i + 2;
        } else {
            array_push(lexer->tokens,
                       (Token){.kind = TK_Plus, .offset = (u32)i});
            *io_index = i + 1;
        }
        return true;
    }

    if (c == '=') {
        if (i + 1 < source_code.count && source_code.data[i + 1] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_EqualEqual, .offset = (u32)i});
            *io_index = i + 2;
        } else if (i + 1 < source_code.count &&
                   source_code.data[i + 1] == '>') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_FatArrow, .offset = (u32)i});
            *io_index = i + 2;
        } else {
            array_push(lexer->tokens,
                       (Token){.kind = TK_Equal, .offset = (u32)i});
            *io_index = i + 1;
        }
        return true;
    }

    if (c == '!') {
        if (i + 1 < source_code.count && source_code.data[i + 1] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_BangEqual, .offset = (u32)i});
            *io_index = i + 2;
        } else {
            array_push(lexer->tokens,
                       (Token){.kind = TK_Bang, .offset = (u32)i});
            *io_index = i + 1;
        }
        return true;
    }

    if (c == '-') {
        if (i + 1 < source_code.count && source_code.data[i + 1] == '>') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_ThinArrow, .offset = (u32)i});
            *io_index = i + 2;
        } else if (i + 1 < source_code.count &&
                   source_code.data[i + 1] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_MinusEqual, .offset = (u32)i});
            *io_index = i + 2;
        } else {
            array_push(lexer->tokens,
                       (Token){.kind = TK_Minus, .offset = (u32)i});
            *io_index = i + 1;
        }
        return true;
    }

    if (c == '*') {
        if (i + 1 < source_code.count && source_code.data[i + 1] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_StarEqual, .offset = (u32)i});
            *io_index = i + 2;
        } else {
            array_push(lexer->tokens,
                       (Token){.kind = TK_Star, .offset = (u32)i});
            *io_index = i + 1;
        }
        return true;
    }

    if (c == '/') {
        if (i + 1 < source_code.count && source_code.data[i + 1] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_SlashEqual, .offset = (u32)i});
            *io_index = i + 2;
        } else {
            array_push(lexer->tokens,
                       (Token){.kind = TK_Slash, .offset = (u32)i});
            *io_index = i + 1;
        }
        return true;
    }

    if (c == '%') {
        if (i + 1 < source_code.count && source_code.data[i + 1] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_PercentEqual, .offset = (u32)i});
            *io_index = i + 2;
        } else {
            array_push(lexer->tokens,
                       (Token){.kind = TK_Percent, .offset = (u32)i});
            *io_index = i + 1;
        }
        return true;
    }

    if (c == '.') {
        if (i + 2 < source_code.count && source_code.data[i + 1] == '.' &&
            source_code.data[i + 2] == '.') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_Ellipsis, .offset = (u32)i});
            *io_index = i + 3;
        } else if (i + 2 < source_code.count &&
                   source_code.data[i + 1] == '.' &&
                   source_code.data[i + 2] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_RangeInclusive, .offset = (u32)i});
            *io_index = i + 3;
        } else if (i + 1 < source_code.count &&
                   source_code.data[i + 1] == '.') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_Range, .offset = (u32)i});
            *io_index = i + 2;
        } else {
            array_push(lexer->tokens,
                       (Token){.kind = TK_Dot, .offset = (u32)i});
            *io_index = i + 1;
        }
        return true;
    }

    if (c == '&') {
        if (i + 2 < source_code.count && source_code.data[i + 1] == '&' &&
            source_code.data[i + 2] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_AmpAmpEqual, .offset = (u32)i});
            *io_index = i + 3;
        } else if (i + 1 < source_code.count &&
                   source_code.data[i + 1] == '&') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_AmpAmp, .offset = (u32)i});
            *io_index = i + 2;
        } else if (i + 1 < source_code.count &&
                   source_code.data[i + 1] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_AmpEqual, .offset = (u32)i});
            *io_index = i + 2;
        } else {
            array_push(lexer->tokens,
                       (Token){.kind = TK_Amp, .offset = (u32)i});
            *io_index = i + 1;
        }
        return true;
    }

    if (c == '|') {
        if (i + 2 < source_code.count && source_code.data[i + 1] == '|' &&
            source_code.data[i + 2] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_PipePipeEqual, .offset = (u32)i});
            *io_index = i + 3;
        } else if (i + 1 < source_code.count &&
                   source_code.data[i + 1] == '|') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_PipePipe, .offset = (u32)i});
            *io_index = i + 2;
        } else if (i + 1 < source_code.count &&
                   source_code.data[i + 1] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_PipeEqual, .offset = (u32)i});
            *io_index = i + 2;
        } else {
            array_push(lexer->tokens,
                       (Token){.kind = TK_Pipe, .offset = (u32)i});
            *io_index = i + 1;
        }
        return true;
    }

    if (c == '~' && i + 1 < source_code.count &&
        source_code.data[i + 1] == '=') {
        array_push(lexer->tokens,
                   (Token){.kind = TK_TildeEqual, .offset = (u32)i});
        *io_index = i + 2;
        return true;
    }

    if (c == '<') {
        if (i + 2 < source_code.count && source_code.data[i + 1] == '<' &&
            source_code.data[i + 2] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_ShiftLeftEqual, .offset = (u32)i});
            *io_index = i + 3;
        } else if (i + 1 < source_code.count &&
                   source_code.data[i + 1] == '<') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_ShiftLeft, .offset = (u32)i});
            *io_index = i + 2;
        } else if (i + 1 < source_code.count &&
                   source_code.data[i + 1] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_LessEqual, .offset = (u32)i});
            *io_index = i + 2;
        } else {
            array_push(lexer->tokens,
                       (Token){.kind = TK_Less, .offset = (u32)i});
            *io_index = i + 1;
        }
        return true;
    }

    if (c == '>') {
        if (i + 2 < source_code.count && source_code.data[i + 1] == '>' &&
            source_code.data[i + 2] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_ShiftRightEqual, .offset = (u32)i});
            *io_index = i + 3;
        } else if (i + 1 < source_code.count &&
                   source_code.data[i + 1] == '>') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_ShiftRight, .offset = (u32)i});
            *io_index = i + 2;
        } else if (i + 1 < source_code.count &&
                   source_code.data[i + 1] == '=') {
            array_push(lexer->tokens,
                       (Token){.kind = TK_GreaterEqual, .offset = (u32)i});
            *io_index = i + 2;
        } else {
            array_push(lexer->tokens,
                       (Token){.kind = TK_Greater, .offset = (u32)i});
            *io_index = i + 1;
        }
        return true;
    }

#if COMPILER_CLANG || COMPILER_GCC
#    pragma GCC diagnostic push
#    pragma GCC diagnostic ignored "-Winitializer-overrides"
#endif
    static TokenKind token_lookup[128] = {
        [0 ... 127] = TK_EOF, ['+'] = TK_Plus,       ['-'] = TK_Minus,
        ['*'] = TK_Star,      ['/'] = TK_Slash,      ['%'] = TK_Percent,
        ['('] = TK_LParen,    [')'] = TK_RParen,     ['['] = TK_LBracket,
        [']'] = TK_RBracket,  [','] = TK_Comma,      [';'] = TK_Semicolon,
        ['{'] = TK_LBrace,    ['}'] = TK_RBrace,     ['.'] = TK_Dot,
        ['@'] = TK_At,        ['$'] = TK_Dollar,     ['#'] = TK_Hash,
        [':'] = TK_Colon,     ['='] = TK_Equal,      ['!'] = TK_Bang,
        ['?'] = TK_Question,  ['\\'] = TK_Backslash, ['&'] = TK_Amp,
        ['|'] = TK_Pipe,      ['^'] = TK_Caret,      ['~'] = TK_Tilde,
        ['<'] = TK_Less,      ['>'] = TK_Greater,
    };
#if COMPILER_CLANG || COMPILER_GCC
#    pragma GCC diagnostic pop
#endif

    if (c >= 128 || token_lookup[c] == TK_EOF) {
        return error_0100_unexpected_character(source, i, (char)c);
    }

    array_push(lexer->tokens,
               (Token){.kind = token_lookup[c], .offset = (u32)i});
    *io_index = i + 1;
    return true;
}

internal void lex_add_line_index(Array(LexerLineIndex) * indexes, string source)
{
    for (usize i = 0; i < array_count(*indexes); ++i) {
        string indexed = (*indexes)[i].source;
        if (indexed.data == source.data && indexed.count == source.count) {
            return;
        }
    }
    // Tokens use 32-bit offsets; unusually large external fragments fall back
    // to scanning instead of truncating their line starts.
    if (source.count > U32_MAX) {
        return;
    }
    LexerLineIndex index = {.source = source};
    array_push(index.starts, (u32)0);
    for (usize i = 0; i < source.count; ++i) {
        if (source.data[i] == '\n') {
            array_push(index.starts, (u32)(i + 1));
        }
    }
    array_push(*indexes, index);
}

void lex_prepare_line_indexes(Array(LexerLineIndex) * indexes,
                              NerdSource source)
{
    lex_add_line_index(indexes, source.source);
    for (usize i = 0; i < array_count(source.fragments); ++i) {
        lex_add_line_index(indexes, source.fragments[i].source);
    }
}

void lex_line_indexes_done(Array(LexerLineIndex) * indexes)
{
    for (usize i = 0; i < array_count(*indexes); ++i) {
        array_free((*indexes)[i].starts);
    }
    array_free(*indexes);
}

bool lex_with_config(NerdSource source, const LexerConfig* config, Lexer* lexer)
{
    string source_code = source.source;

    *lexer             = (Lexer){0};
    lexer->source      = source;
    lexer->mode        = config ? config->mode : LEXER_MODE_NORMAL;

    if (source_code.count >= (1u << 24)) {
        return error_0102_file_too_large(source);
    }

    for (usize i = 0; i < source_code.count;) {
        if (!lexer_lex_one_token(source, source_code, &i, lexer, true)) {
            lex_done(lexer);
            return false;
        }
    }
    return true;
}

//------------------------------------------------------------------------------

bool lex(NerdSource source, Lexer* lexer)
{
    return lex_with_config(
        source, &(LexerConfig){.mode = LEXER_MODE_NORMAL}, lexer);
}

//------------------------------------------------------------------------------

void lex_done(Lexer* lexer)
{
    array_free(lexer->tokens);
    array_free(lexer->integers);
    array_free(lexer->floats);
    array_free(lexer->strings);
    array_free(lexer->symbol_handles);
    array_free(lexer->comments);
    array_free(lexer->comment_indices);
    if (lexer->string_arena.data != NULL) {
        arena_done(&lexer->string_arena);
    }
    if (lexer->comment_arena.data != NULL) {
        arena_done(&lexer->comment_arena);
    }
    if (lexer->symbols.intern_arena.data != NULL) {
        intern_done(&lexer->symbols);
    }
}

//------------------------------------------------------------------------------

usize lex_token_end_offset(const Lexer* lexer, const Token* token)
{
    switch (token->kind) {
    case TK_Integer:
        {
            if (lexer->source.source.count > token->offset &&
                lexer->source.source.data[token->offset] == '\'') {
                usize index = token->offset + 1;
                while (index < lexer->source.source.count) {
                    if (lexer->source.source.data[index] == '\\') {
                        index += 2;
                        continue;
                    }
                    if (lexer->source.source.data[index] == '\'') {
                        return index + 1;
                    }
                    index++;
                }
                return index;
            }

            usize index = token->offset;
            u32   base  = 10;
            if (index + 1 < lexer->source.source.count &&
                lexer->source.source.data[index] == '0') {
                if (lexer->source.source.data[index + 1] == 'x') {
                    base = 16;
                    index += 2;
                } else if (lexer->source.source.data[index + 1] == 'b') {
                    base = 2;
                    index += 2;
                } else if (lexer->source.source.data[index + 1] == 'o') {
                    base = 8;
                    index += 2;
                }
            }

            while (index < lexer->source.source.count) {
                if (lexer->source.source.data[index] == '_') {
                    index++;
                    continue;
                }

                u32 digit;
                if (!lexer_digit_value(
                        lexer->source.source.data[index], base, &digit)) {
                    break;
                }
                index++;
            }
            return index;
        }
    case TK_Float:
        {
            usize index = token->offset;
            while (index < lexer->source.source.count &&
                   ((lexer->source.source.data[index] >= '0' &&
                     lexer->source.source.data[index] <= '9') ||
                    lexer->source.source.data[index] == '_')) {
                index++;
            }
            if (index < lexer->source.source.count &&
                lexer->source.source.data[index] == '.') {
                index++;
                while (index < lexer->source.source.count &&
                       ((lexer->source.source.data[index] >= '0' &&
                         lexer->source.source.data[index] <= '9') ||
                        lexer->source.source.data[index] == '_')) {
                    index++;
                }
            }
            if (index < lexer->source.source.count &&
                (lexer->source.source.data[index] == 'e' ||
                 lexer->source.source.data[index] == 'E')) {
                index++;
                if (index < lexer->source.source.count &&
                    (lexer->source.source.data[index] == '+' ||
                     lexer->source.source.data[index] == '-')) {
                    index++;
                }
                while (
                    index < lexer->source.source.count &&
                    (lexer_is_decimal_digit(lexer->source.source.data[index]) ||
                     lexer->source.source.data[index] == '_')) {
                    index++;
                }
            }
            return index;
        }
    case TK_String:
    case TK_CString:
        {
            bool  triple = token->kind == TK_String &&
                           lexer_source_starts_with(
                               lexer->source.source, token->offset, "\"\"\"");
            usize index  = token->offset + (token->kind == TK_CString ? 2
                                            : triple                  ? 3
                                                                      : 1);
            while (index < lexer->source.source.count) {
                if (lexer->source.source.data[index] == '\\') {
                    index += 2;
                    continue;
                }
                if (triple) {
                    if (lexer_source_starts_with(
                            lexer->source.source, index, "\"\"\"")) {
                        return index + 3;
                    }
                } else if (lexer->source.source.data[index] == '"') {
                    return index + 1;
                }
                if (!triple && lexer->source.source.data[index] == '{') {
                    return index;
                }
                index++;
            }
            return index;
        }
    case TK_InterpolatedStringStart:
    case TK_StringContinuationStart:
        return token->offset + 2;
    case TK_InterpolatedStringEnd:
        return token->offset + 1;
    case TK_InterpolationFormat:
        {
            usize  end    = token->offset + 1;
            string source = lexer->source.source;
            while (end < source.count && source.data[end] != '}' &&
                   source.data[end] != '"' && source.data[end] != '\n' &&
                   source.data[end] != '\r') {
                ++end;
            }
            return end;
        }
    case TK_Symbol:
        {
            usize index = token->offset;
            while (index < lexer->source.source.count &&
                   ((lexer->source.source.data[index] >= 'a' &&
                     lexer->source.source.data[index] <= 'z') ||
                    (lexer->source.source.data[index] >= 'A' &&
                     lexer->source.source.data[index] <= 'Z') ||
                    (lexer->source.source.data[index] >= '0' &&
                     lexer->source.source.data[index] <= '9') ||
                    lexer->source.source.data[index] == '_')) {
                index++;
            }
            return index;
        }
    case TK_FatArrow:
    case TK_ThinArrow:
    case TK_EqualEqual:
    case TK_BangEqual:
    case TK_PlusEqual:
    case TK_MinusEqual:
    case TK_StarEqual:
    case TK_SlashEqual:
    case TK_PercentEqual:
    case TK_AmpEqual:
    case TK_PipeEqual:
    case TK_TildeEqual:
    case TK_AmpAmp:
    case TK_PipePipe:
    case TK_LessEqual:
    case TK_GreaterEqual:
    case TK_ShiftLeft:
    case TK_ShiftRight:
    case TK_Range:
        return token->offset + 2;
    case TK_AmpAmpEqual:
    case TK_PipePipeEqual:
    case TK_ShiftLeftEqual:
    case TK_ShiftRightEqual:
    case TK_Ellipsis:
    case TK_RangeInclusive:
        return token->offset + 3;
    case TK_fn:
    case TK_on:
    case TK_in:
    case TK_as:
        return token->offset + 2;
    case TK_for:
    case TK_ffi:
    case TK_use:
    case TK_pub:
    case TK_yes:
    case TK_nil:
        return token->offset + 3;

    case TK_intrinsic:
        return token->offset + 9;
    case TK_else:
    case TK_plex:
    case TK_enum:
    case TK_impl:
    case TK_with:
    case TK_undo:
        return token->offset + 4;
    case TK_defer:
        return token->offset + 5;
    case TK_assert:
    case TK_pragma:
        return token->offset + 6;
    case TK_union:
    case TK_break:
    case TK_trait:
    case TK_where:
        return token->offset + 5;
    case TK_no:
        return token->offset + 2;

    case TK_return:
        return token->offset + 6;
    case TK_again:
        return token->offset + 5;
    case TK_undefined:
        return token->offset + 9;
    default:
        return token->offset + 1;
    }
}

//------------------------------------------------------------------------------

Token* lex_find(const Lexer* lexer, usize offset, u32* token_end)
{
    for (u32 i = 0; i < array_count(lexer->tokens); ++i) {
        Token* token = &lexer->tokens[i];
        usize  end   = lex_token_end_offset(lexer, token);
        if (offset >= token->offset && offset < end) {
            if (token_end) {
                *token_end = (u32)end;
            }
            return token;
        }
    }

    return NULL;
}

//------------------------------------------------------------------------------

bool lex_indexed_offset_to_line_col(const LexerLineIndex* indexes,
                                    NerdSource            source,
                                    usize                 offset,
                                    u32*                  out_line,
                                    u32*                  out_col)
{
    if (offset > source.source.count) {
        return false;
    }
    if (indexes != NULL) {
        for (usize i = 0; i < array_count(indexes); ++i) {
            const LexerLineIndex* index = &indexes[i];
            if (index->source.data != source.source.data ||
                index->source.count != source.source.count) {
                continue;
            }
            // Upper bound: the last start at or before offset owns the byte.
            usize low = 0, high = array_count(index->starts);
            while (low < high) {
                usize mid = low + (high - low) / 2;
                if (index->starts[mid] <= offset) {
                    low = mid + 1;
                } else {
                    high = mid;
                }
            }
            usize line = low - 1;
            *out_line  = (u32)line;
            *out_col   = (u32)(offset - index->starts[line]);
            return true;
        }
    }
    return lex_offset_to_line_col(source, offset, out_line, out_col);
}

bool lex_offset_to_line_col(NerdSource source,
                            usize      offset,
                            u32*       out_line,
                            u32*       out_col)
{
    if (offset > source.source.count) {
        return false;
    }

    u32 line = 0;
    u32 col  = 0;
    for (usize i = 0; i < offset; ++i) {
        if (source.source.data[i] == '\n') {
            line++;
            col = 0;
        } else {
            col++;
        }
    }

    *out_line = line;
    *out_col  = col;
    return true;
}

bool lex_line_col_to_offset(NerdSource source,
                            u32        line,
                            u32        col,
                            usize*     out_offset)
{
    u32 current_line = 0;
    u32 current_col  = 0;
    for (usize i = 0; i < source.source.count; ++i) {
        if (current_line == line && current_col == col) {
            *out_offset = i;
            return true;
        }

        if (source.source.data[i] == '\n') {
            current_line++;
            current_col = 0;
        } else {
            current_col++;
        }
    }

    if (current_line == line && current_col == col) {
        *out_offset = source.source.count;
        return true;
    }

    return false;
}

u32 lex_utf16_length(string source)
{
    u32 units = 0;
    for (usize offset = 0; offset < source.count;) {
        u32   cp   = 0;
        usize size = lexer_decode_utf8_first(
            source.data + offset, source.count - offset, &cp);
        // Diagnostics must remain usable on malformed, partially typed UTF-8.
        if (size == 0) {
            size = 1;
        }
        units += cp > 0xffff ? 2 : 1;
        offset += size;
    }
    return units;
}

bool lex_offset_to_utf16(NerdSource source,
                         usize      offset,
                         u32*       out_line,
                         u32*       out_col)
{
    if (offset > source.source.count) {
        return false;
    }
    u32 line = 0, col = 0;
    for (usize i = 0; i < offset;) {
        u32   cp   = 0;
        usize size = lexer_decode_utf8_first(
            source.source.data + i, source.source.count - i, &cp);
        if (size == 0) {
            size = 1;
        }
        if (i + size > offset) {
            break;
        }
        if (cp == '\n') {
            line++;
            col = 0;
        } else {
            col += cp > 0xffff ? 2 : 1;
        }
        i += size;
    }
    *out_line = line;
    *out_col  = col;
    return true;
}

bool lex_utf16_to_offset(NerdSource source,
                         u32        line,
                         u32        col,
                         usize*     out_offset)
{
    u32   current_line = 0, current_col = 0;
    usize i = 0;
    while (i < source.source.count) {
        if (current_line == line && current_col == col) {
            *out_offset = i;
            return true;
        }
        u32   cp   = 0;
        usize size = lexer_decode_utf8_first(
            source.source.data + i, source.source.count - i, &cp);
        if (size == 0) {
            size = 1;
        }
        if (cp == '\n') {
            if (current_line == line) {
                return false;
            }
            current_line++;
            current_col = 0;
        } else {
            current_col += cp > 0xffff ? 2 : 1;
            if (current_line == line && current_col > col) {
                return false;
            }
        }
        i += size;
    }
    if (current_line == line && current_col == col) {
        *out_offset = i;
        return true;
    }
    return false;
}

bool lex_line_index_self_test(void)
{
    Array(LexerLineIndex) indexes = NULL;
    string sources[]              = {s(""),
                                     s("// one"),
                                     s("// tab\t\r\n\n// utf8: \xc3\xa9\n"),
                                     s("// last\r")};
    for (usize i = 0; i < sizeof(sources) / sizeof(sources[0]); ++i) {
        lex_add_line_index(&indexes, sources[i]);
        lex_add_line_index(&indexes,
                           sources[i]); // Same buffer is indexed once.
    }
    bool   ok       = array_count(indexes) == 4;
    // Include a source without an index to exercise the scan fallback.
    string fallback = s("// fallback\n\tend");
    for (usize i = 0; i < 5; ++i) {
        NerdSource source = {.source = i < 4 ? sources[i] : fallback};
        for (usize offset = 0; offset <= source.source.count + 1; ++offset) {
            u32  a = U32_MAX, b = U32_MAX, c = U32_MAX, d = U32_MAX;
            bool scanned = lex_offset_to_line_col(source, offset, &a, &b);
            bool indexed =
                lex_indexed_offset_to_line_col(indexes, source, offset, &c, &d);
            ok = ok && scanned == indexed && a == c && b == d;
        }
    }
    lex_line_indexes_done(&indexes);
    // Verify explicit preparation indexes mapped buffers and is idempotent.
    NerdSource source = {.source = s("// combined\n")};
    array_push(source.fragments, ((NerdSourceFragment){.source = sources[2]}));
    ok = ok && array_count(indexes) == 0;
    lex_prepare_line_indexes(&indexes, source);
    lex_prepare_line_indexes(&indexes, source);
    ok = ok && array_count(indexes) == 2;
    lex_line_indexes_done(&indexes);
    array_free(source.fragments);
    if (ok) {
        prn("lexer-line-index ok");
    }
    return ok;
}

// Parse the source-preserving format token without growing token payloads.
u32 lex_interpolation_format(const Lexer* lexer, const Token* token)
{
    string source = lexer->source.source;
    usize  i = token->offset + 1, end = lex_token_end_offset(lexer, token);
    if (i == end) {
        return 0;
    }
    bool zero  = source.data[i] == '0';
    u32  width = 0;
    while (i < end && source.data[i] >= '0' && source.data[i] <= '9') {
        width = width * 10 + source.data[i++] - '0';
        if (width > 1024) {
            return 0;
        }
    }
    u32 kind = 'd';
    if (i < end) {
        kind = source.data[i++];
    }
    if (i != end || (kind != 'd' && kind != 'b' && kind != 'o' && kind != 'x' &&
                     kind != 'X')) {
        return 0;
    }
    return kind | (width << 8) | ((u32)zero << 19);
}
