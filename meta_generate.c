// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(META_GENERATE_C)
#define META_GENERATE_C

#if !defined(TESTING_meta_generate)
#if defined(__INCLUDE_LEVEL__) && (__INCLUDE_LEVEL__ == 0)
#define TESTING_meta_generate 1
#else
#define TESTING_meta_generate 0
#endif
#endif

#include "cbase.h"
#include "meta.h"

String
c_string_literal(char *value, int32 value_len) {
    String out = {0};

    STR_APPEND(&out, "\"");
    for (int32 i = 0; i < value_len; i += 1) {
        uint8 c = (uint8)value[i];

        switch (c) {
        case '\a':
            STR_APPEND(&out, "\\a");
            break;
        case '\b':
            STR_APPEND(&out, "\\b");
            break;
        case '\f':
            STR_APPEND(&out, "\\f");
            break;
        case '\n':
            STR_APPEND(&out, "\\n");
            break;
        case '\r':
            STR_APPEND(&out, "\\r");
            break;
        case '\t':
            STR_APPEND(&out, "\\t");
            break;
        case '\v':
            STR_APPEND(&out, "\\v");
            break;
        case '\\':
        case '"':
            str_append_byte(&out, '\\');
            str_append_byte(&out, (char)c);
            break;
        default:
            if ((c < 0x20) || (c >= 0x7f)) {
                str_printf(&out, "\\%03o", (uint32)c);
            } else {
                str_append_byte(&out, (char)c);
            }
            break;
        }
    }
    STR_APPEND(&out, "\"");

    if (out.cap != out.len + 1) {
        out.data = realloc2(out.data,
                            out.cap, out.len + 1, SIZEOF(out.data[0]));
        out.cap = out.len + 1;
    }

    return out;
}

static uint32
c_hex_digit_value(char c) {
    if ((c >= '0') && (c <= '9')) {
        return (uint32)(c - '0');
    }
    if ((c >= 'a') && (c <= 'f')) {
        return (uint32)(c - 'a' + 10);
    }
    return (uint32)(c - 'A' + 10);
}

bool
c_string_literal_unescape(char *literal, int32 literal_len, String *out) {
    int32 saved_len;
    int32 i;

    if ((literal == NULL) || (out == NULL) || (literal_len < 2)
        || (literal[0] != '"') || (literal[literal_len - 1] != '"')) {
        return false;
    }

    saved_len = out->len;
    i = 1;
    while (i < literal_len - 1) {
        char c = literal[i];

        if ((c == '"') || (c == '\n') || (c == '\r')) {
            goto fail;
        }
        if (c != '\\') {
            str_append_byte(out, c);
            i += 1;
            continue;
        }
        i += 1;
        if (i >= literal_len - 1) {
            goto fail;
        }
        switch (literal[i]) {
        case '\n':
            i += 1;
            break;
        case '\r':
            if (((i + 1) >= (literal_len - 1)) || (literal[i + 1] != '\n')) {
                goto fail;
            }
            i += 2;
            break;
        case '\'':
            str_append_byte(out, '\'');
            i += 1;
            break;
        case '"':
            str_append_byte(out, '"');
            i += 1;
            break;
        case '?':
            str_append_byte(out, '?');
            i += 1;
            break;
        case '\\':
            str_append_byte(out, '\\');
            i += 1;
            break;
        case 'a':
            str_append_byte(out, '\a');
            i += 1;
            break;
        case 'b':
            str_append_byte(out, '\b');
            i += 1;
            break;
        case 'f':
            str_append_byte(out, '\f');
            i += 1;
            break;
        case 'n':
            str_append_byte(out, '\n');
            i += 1;
            break;
        case 'r':
            str_append_byte(out, '\r');
            i += 1;
            break;
        case 't':
            str_append_byte(out, '\t');
            i += 1;
            break;
        case 'v':
            str_append_byte(out, '\v');
            i += 1;
            break;
        case '0':
        case '1':
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
        case '7': {
            uint32 value = 0;
            int32 digits = 0;
            char byte;

            while ((i < literal_len - 1) && (digits < 3)
                   && (literal[i] >= '0') && (literal[i] <= '7')) {
                value = (value << 3) | (uint32)(literal[i] - '0');
                i += 1;
                digits += 1;
            }
            if (value > 0xffU) {
                goto fail;
            }
            byte = (char)value;
            STR_APPEND(out, &byte, 1);
            break;
        }
        case 'x': {
            uint32 value = 0;
            int32 digits = 0;
            char byte;

            i += 1;
            while ((i < literal_len - 1) && is_xdigit((uint8)literal[i])) {
                value = (value << 4) | c_hex_digit_value(literal[i]);
                if (value > 0xffU) {
                    goto fail;
                }
                i += 1;
                digits += 1;
            }
            if (digits == 0) {
                goto fail;
            }
            byte = (char)value;
            STR_APPEND(out, &byte, 1);
            break;
        }
        default:
            goto fail;
        }
    }
    return true;

fail:
    out->len = saved_len;
    if (out->data != NULL) {
        out->data[saved_len] = '\0';
    }
    return false;
}

bool
c_string_range_unescape(Tokenization *tokens, TokenRange range, String *out) {
    int32 saved_len;
    bool found = false;

    if ((tokens == NULL) || (out == NULL)
        || !token_range_is_valid(tokens, range)) {
        return false;
    }

    saved_len = out->len;
    for (int32 i = range.first; i < range.end; i += 1) {
        Token *token = &tokens->tokens[i];

        if (token_is_trivia(token)
            || c_preprocessor_token_is_line_splice(tokens, i)) {
            continue;
        }
        if ((token->kind != TOKEN_LITERAL)
            || !c_string_literal_unescape(token->text, token->len, out)) {
            out->len = saved_len;
            if (out->data != NULL) {
                out->data[saved_len] = '\0';
            }
            return false;
        }

        found = true;
    }
    if (!found) {
        out->len = saved_len;
        if (out->data != NULL) {
            out->data[saved_len] = '\0';
        }
        return false;
    }
    return true;
}

bool
c_identifier_is_keyword(char *identifier) {
    enum CKeyword keyword;

    keyword = C_KEYWORD_parse(identifier, strlen32(identifier));
    if (keyword) {
        return true;
    }
    return false;
}

String
c_identifier(char *value, int32 value_len) {
    String out = {0};

    for (int32 i = 0; i < value_len; i += 1) {
        char c;
        if (is_alnum(value[i]) || value[i] == '_') {
            c = value[i];
        } else {
            c = '_';
        }
        STR_APPEND(&out, &c, 1);
    }

    {
        bool needs_prefix = false;

        if (!out.len) {
            needs_prefix = true;
        } else if (is_digit(out.data[0])) {
            needs_prefix = true;
        } else if (out.data[0] == '_') {
            needs_prefix = true;
        } else if (c_identifier_is_keyword(out.data)) {
            needs_prefix = true;
        }

        if (needs_prefix) {
            String pref = {0};

            STR_APPEND(&pref, "c_");
            if (out.data) {
                STR_APPEND(&pref, out.data, out.len);
                free2(out.data, out.cap);
            }
            out = pref;
        }
    }

    if (out.cap != out.len + 1) {
        out.data = realloc2(out.data,
                            out.cap, out.len + 1, SIZEOF(out.data[0]));
        out.cap = out.len + 1;
    }

    return out;
}

void
emit_string_array_init(String *out, char *field,
                       char **values, int32 *value_lens, int32 count,
                       char *fallback_prefix) {
    if (count <= 0) {
        return;
    }

    str_printf(out, "    .%s = {\n", field);

    for (int32 i = 0; i < count; i += 1) {
        char fb[32];
        char *value;
        int32 value_len;
        String cs;

        if (values[i]) {
            value = values[i];
            value_len = value_lens[i];
        } else {
            int32 fb_len = SNPRINTF(fb, "%s%d", fallback_prefix, i);
            value = fb;
            value_len = fb_len;
        }

        cs = c_string_literal(value, value_len);
        str_printf(out, "        %s,\n", cs.data);
        free2(cs.data, cs.cap);
    }

    STR_APPEND(out, "    },\n");
    return;
}

void
emit_lens_init(String *out, char *field,
               char **values, int32 *value_lens, int32 count,
               char *fallback_prefix) {
    if (count <= 0) {
        return;
    }

    str_printf(out, "    .%s = { ", field);
    for (int32 i = 0; i < count; i += 1) {
        char fb[32];
        int32 value_len;

        if (i > 0) {
            STR_APPEND(out, ", ");
        }

        if (values[i]) {
            value_len = value_lens[i];
        } else {
            int32 fb_len = SNPRINTF(fb, "%s%d", fallback_prefix, i);
            value_len = fb_len;
        }

        str_itoa(out, value_len);
    }
    STR_APPEND(out, " },\n");

    return;
}

void
emit_int_array_init(String *out, char *field, int32 *values, int32 count) {
    if (count <= 0) {
        return;
    }

    str_printf(out, "    .%s = { ", field);
    for (int32 i = 0; i < count; i += 1) {
        if (i) {
            STR_APPEND(out, ", ");
        }
        str_itoa(out, values[i]);
    }
    STR_APPEND(out, " },\n");

    return;
}

void
emit_u64_array_init(String *out, char *field, uint64 *values, int32 count) {
    if (count <= 0) {
        return;
    }

    str_printf(out, "    .%s = { ", field);
    for (int32 i = 0; i < count; i += 1) {
        if (i) {
            STR_APPEND(out, ", ");
        }
        str_printf(out, "UINT64_C(0x%w64x)", values[i]);
    }

    STR_APPEND(out, " },\n");
}

void
c_emit_wrapped_expr(String *out, char *indent, char *prefix, char *expr,
                    char *suffix) {
    int32 prefix_len = strlen32(prefix);

    STR_APPEND(out, indent, strlen32(indent));
    STR_APPEND(out, prefix, strlen32(prefix));
    for (int32 i = 0; expr[i] != '\0'; i += 1) {
        STR_APPEND(out, expr + i, 1);
        if (expr[i] == '(' || expr[i] == ',') {
            str_append_byte(out, '\n');
            STR_APPEND(out, indent, strlen32(indent));
            for (int32 j = 0; j < prefix_len; j += 1) {
                STR_APPEND(out, " ");
            }
        }
    }
    STR_APPEND(out, suffix, strlen32(suffix));
    str_append_byte(out, '\n');
}

#if 0 == TESTING_meta_generate
static inline void
meta_generate_sink(void) {
    (void)c_emit_wrapped_expr;
    (void)c_identifier;
    (void)c_string_literal_unescape;
    (void)c_string_range_unescape;
    (void)emit_int_array_init;
    (void)emit_lens_init;
    (void)emit_string_array_init;
    (void)emit_u64_array_init;
}
#endif

#if TESTING_meta_generate
#define CBASE_IMPLEMENT
#include "cbase.h"
#define CMETA_IMPLEMENT
#include "meta.h"

static void
test_c_string_literal(void) {
    char control_bytes[] = {
        'a',
        '\n',
        '\0',
        '\x1f',
        '9',
        '\t',
        '\\',
        '"',
        '\x7f',
    };
    String literal;

    literal = c_string_literal(SL("a\\b\"c"));
    ASSERT_EQ(literal.data, "\"a\\\\b\\\"c\"");
    ASSERT_EQ(literal.len, strlen32(literal.data));
    ASSERT_EQ(literal.cap, literal.len + 1);
    free2(literal.data, literal.cap);

    literal = c_string_literal(control_bytes, LENGTH(control_bytes));
    ASSERT_EQ(literal.data, "\"a\\n\\000\\0379\\t\\\\\\\"\\177\"");
    ASSERT_EQ(literal.cap, literal.len + 1);
    free2(literal.data, literal.cap);
    return;
}

static void
test_c_identifier(void) {
    String identifier;

    identifier = c_identifier(SL("1 bad-name"));
    ASSERT_EQ(identifier.data, "c_1_bad_name");
    ASSERT_EQ(identifier.len, strlen32(identifier.data));
    ASSERT_EQ(identifier.cap, identifier.len + 1);
    free2(identifier.data, identifier.cap);

    identifier = c_identifier(SL("already_ok_2"));
    ASSERT_EQ(identifier.data, "already_ok_2");
    free2(identifier.data, identifier.cap);

    identifier = c_identifier(SL("int"));
    ASSERT_EQ(identifier.data, "c_int");
    free2(identifier.data, identifier.cap);

    identifier = c_identifier(SL("IF"));
    ASSERT_EQ(identifier.data, "IF");
    free2(identifier.data, identifier.cap);

    identifier = c_identifier(SL("_private"));
    ASSERT_EQ(identifier.data, "c__private");
    free2(identifier.data, identifier.cap);

    identifier = c_identifier("", 0);
    ASSERT_EQ(identifier.data, "c_");
    free2(identifier.data, identifier.cap);
    return;
}

static void
test_emit_string_and_lens_inits(void) {
    String out = {0};
    char *values[3] = {"alpha", NULL, "quo\"te"};
    int32 lens[3] = {5, 0, 6};

    emit_string_array_init(&out, "names", values, lens, 3, "v");
    ASSERT_EQ(out.data, "    .names = {\n"
                        "        \"alpha\",\n"
                        "        \"v1\",\n"
                        "        \"quo\\\"te\",\n"
                        "    },\n");

    str_free(&out);
    emit_lens_init(&out, "name_lens", values, lens, 3, "v");
    ASSERT_EQ(out.data, "    .name_lens = { 5, 2, 6 },\n");
    free2(out.data, out.cap);
    return;
}

static void
test_emit_number_inits(void) {
    String out = {0};
    int32 ints[3] = {-1, 0, 42};
    uint64 u64s[2] = {UINT64_C(0x1234), UINT64_C(0)};

    emit_int_array_init(&out, "ints", ints, 3);
    ASSERT_EQ(out.data, "    .ints = { -1, 0, 42 },\n");

    str_free(&out);
    emit_u64_array_init(&out, "bits", u64s, 2);
    ASSERT_EQ(out.data, "    .bits = { UINT64_C(0x1234), UINT64_C(0x0) },\n");
    free2(out.data, out.cap);
    return;
}

static void
test_emit_wrapped_expr(void) {
    String out = {0};

    c_emit_wrapped_expr(&out, "  ", "return ", "f(a,b)", ";");
    ASSERT_EQ(out.data, "  return f(\n         a,\n         b);\n");
    free2(out.data, out.cap);
    return;
}

static void
test_c_string_literal_unescape(void) {
    char control_bytes[] = {
        'a',
        '\n',
        '\0',
        '\x1f',
        '9',
        '\t',
        '\\',
        '"',
        '\x7f',
    };
    String literal;
    String decoded = {0};
    Tokenization tokens;
    char *adj = "\"hello \" /* note */ \"world\\n\"";
    char *spliced = "\"ab\" \\\n \"cd\"";
    char *mixed = "\"a\" + \"b\"";

    literal = c_string_literal(control_bytes, LENGTH(control_bytes));
    ASSERT(c_string_literal_unescape(literal.data, literal.len, &decoded));
    ASSERT_EQ(decoded.len, LENGTH(control_bytes));
    ASSERT_EQ(memcmp64(decoded.data, control_bytes, decoded.len), 0);
    free2(literal.data, literal.cap);
    str_free(&decoded);

    {
        char *escapes = "\"\\'\\\"\\?\\\\\\a\\b\\f\\n\\r\\t\\v\"";
        ASSERT(c_string_literal_unescape(escapes, strlen32(escapes), &decoded));
    }
    ASSERT_EQ(decoded.len, 11);
    ASSERT_EQ(memcmp64(decoded.data, "'\"?\\\a\b\f\n\r\t\v", 11), 0);
    str_free(&decoded);

    ASSERT(c_string_literal_unescape(SL("\"\\x41\\x0042\\103\\0\\377\\xff\""),
                                     &decoded));
    ASSERT_EQ(decoded.len, 6);
    ASSERT_EQ(decoded.data[0], 'A');
    ASSERT_EQ(decoded.data[1], 'B');
    ASSERT_EQ(decoded.data[2], 'C');
    ASSERT_EQ(decoded.data[3], '\0');
    ASSERT_EQ((uint8)decoded.data[4], 0xffU);
    ASSERT_EQ((uint8)decoded.data[5], 0xffU);
    str_free(&decoded);

    ASSERT(c_string_literal_unescape(SL("\"hel\\\nlo\\\r\n!\""), &decoded));
    ASSERT_EQ(decoded.data, "hello!");
    str_free(&decoded);

    ASSERT(c_string_literal_unescape(SL("\"\""), &decoded));
    ASSERT_EQ(decoded.len, 0);

    STR_APPEND(&decoded, "keep");
    ASSERT(!c_string_literal_unescape(SL("unquoted"), &decoded));
    ASSERT(!c_string_literal_unescape(SL("\"bad\\q\""), &decoded));
    ASSERT(!c_string_literal_unescape(SL("\"\\x\""), &decoded));
    ASSERT(!c_string_literal_unescape(SL("\"\\x100\""), &decoded));
    ASSERT(!c_string_literal_unescape(SL("\"\\400\""), &decoded));
    ASSERT(!c_string_literal_unescape(SL("\"a\"b\""), &decoded));
    ASSERT(!c_string_literal_unescape(SL("\"abc\\"), &decoded));
    ASSERT_EQ(decoded.data, "keep");
    ASSERT_EQ(decoded.len, 4);
    str_free(&decoded);

    tokens = tokenize(adj, strlen32(adj));
    ASSERT(c_string_range_unescape(&tokens,
                                   (TokenRange){0, ARRAY_LEN(tokens.tokens)},
                                   &decoded));
    ASSERT_EQ(decoded.data, "hello world\n");
    free_tokenization(&tokens);
    str_free(&decoded);

    tokens = tokenize(spliced, strlen32(spliced));
    ASSERT(c_string_range_unescape(&tokens,
                                   (TokenRange){0, ARRAY_LEN(tokens.tokens)},
                                   &decoded));
    ASSERT_EQ(decoded.data, "abcd");
    free_tokenization(&tokens);
    str_free(&decoded);

    STR_APPEND(&decoded, "stay");
    tokens = tokenize(mixed, strlen32(mixed));
    ASSERT(!c_string_range_unescape(&tokens,
                                    (TokenRange){0, ARRAY_LEN(tokens.tokens)},
                                    &decoded));
    ASSERT(!c_string_range_unescape(&tokens, (TokenRange){0, 0}, &decoded));
    ASSERT_EQ(decoded.data, "stay");
    ASSERT_EQ(decoded.len, 4);
    free_tokenization(&tokens);
    str_free(&decoded);
    return;
}

int
main(void) {
    test_c_string_literal();
    test_c_string_literal_unescape();
    test_c_identifier();
    test_emit_string_and_lens_inits();
    test_emit_number_inits();
    test_emit_wrapped_expr();
    return 0;
}

#endif /* TESTING_meta_generate */

#endif /* META_GENERATE_C */
