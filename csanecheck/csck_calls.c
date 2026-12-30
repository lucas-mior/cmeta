// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSANECHECK_CALLS_C)
#define CSANECHECK_CALLS_C

#include "cbase.h"
#include "csck.h"
#include "csck_tokens.h"
#include "csck_regions.h"

#define HASH_KEY_TYPE char
#define HASH_TYPE strlen_names
#include "hash.c"

#define HASH_KEY_TYPE char
#define HASH_VALUE_TYPE int32
#define HASH_TYPE snprintf_names
#include "hash.c"

static StrFlex16 *csane_call_keywords[] = {
    SFLIT16("if"), SFLIT16("for"), SFLIT16("while"),
    SFLIT16("switch"), SFLIT16("return"), SFLIT16("sizeof"),
    SFLIT16("_Alignof"), SFLIT16("_Generic"), SFLIT16("_Static_assert"),
};

void
csane_calls_strlen_check(CsaneFile *file) {
    Tokenization *tokens = file->tokens;

    for (int32 i = 0; i < ARRAY_LEN(file->toplevel->items); i += 1) {
        CsaneTopItem *item = &file->toplevel->items[i];
        CsaneTokenView body;
        struct Hash_strlen_names names;
        struct Hash_snprintf_names formatted;
        int32 destination = -1;

        if (item->kind != CSANE_TOP_FUNCTION_DEFINITION
            || !csane_tokens_view(&body, tokens, item->body)) {
            continue;
        }
        hash_init_strlen_names(&names, 16, "strlen_names");
        hash_init_snprintf_names(&formatted, 16, "snprintf_names");
        for (int32 j = csane_tokens_next(&body, item->body.first);
             j < item->body.end; j = csane_tokens_next(&body, j)) {
            Token *callee = &tokens->tokens[j];
            TokenRange args[1];
            TokenRange argument;
            int32 open;
            int32 first;
            Token *name;
            int32 formatted_end = -1;

            if (file->preprocessor->token_roles
                && file->preprocessor->token_roles[j] != C_PP_TOKEN_CODE) {
                continue;
            }
            if (callee->kind == TOKEN_IDENT
                && (hash_lookup_strlen_names(&names,
                                             callee->text, callee->len)
                    || hash_lookup_snprintf_names(&formatted,
                                                  callee->text, callee->len,
                                                  &formatted_end))) {
                int32 next = csane_tokens_next(&body, j);
                int32 previous = csane_tokens_previous(&body, j);
                bool changed = false;
                int32 call_end = -1;

                if (previous >= body.range.first
                    && (TOKEN_IS(&tokens->tokens[previous], ".")
                        || TOKEN_IS(&tokens->tokens[previous], "->"))) {
                    continue;
                }
                while (next < body.range.end
                       && TOKEN_IS(&tokens->tokens[next], ")")) {
                    next = csane_tokens_next(&body, next);
                }
                while (next < body.range.end
                       && TOKEN_IS(&tokens->tokens[next], "[")) {
                    int32 close = csane_tokens_match(&body, next);

                    if (close < 0) {
                        break;
                    }
                    next = csane_tokens_next(&body, close);
                }
                changed = next < body.range.end
                          && (c_token_assign_op(&tokens->tokens[next])
                              || TOKEN_IS(&tokens->tokens[next], "++")
                              || TOKEN_IS(&tokens->tokens[next], "--"));
                changed |= previous >= body.range.first
                           && (TOKEN_IS(&tokens->tokens[previous], "++")
                               || TOKEN_IS(&tokens->tokens[previous], "--"));
                /* Find the innermost enclosing call. Grouping parentheses
                 * and control conditions do not pass the identifier. */
                for (int32 k = previous; !changed && k >= body.range.first;
                     k = csane_tokens_previous(&body, k)) {
                    Token *part = &tokens->tokens[k];
                    int32 caller;
                    bool keyword = false;

                    if (TOKEN_IS(part, ";") || TOKEN_IS(part, "{")
                        || TOKEN_IS(part, "}")) {
                        break;
                    }
                    if (TOKEN_IS(part, ")") || TOKEN_IS(part, "]")) {
                        k = token_range_matching_delimiter_reverse(tokens,
                                                                   item->body,
                                                                   k);
                        if (k < 0) {
                            break;
                        }
                        continue;
                    }
                    if (!TOKEN_IS(part, "(")) {
                        continue;
                    }
                    caller = csane_tokens_previous(&body, k);
                    if (caller < body.range.first) {
                        continue;
                    }
                    part = &tokens->tokens[caller];
                    if (TOKEN_IS(part, ")") || TOKEN_IS(part, "]")) {
                        changed = !csane_layout_cast(file, &body, caller);
                        call_end = csane_tokens_match(&body, k);
                        break;
                    }
                    if (part->kind != TOKEN_IDENT) {
                        continue;
                    }
                    for (int32 m = 0; m < LENGTH(csane_call_keywords); m += 1) {
                        StrFlex16 *word = csane_call_keywords[m];
                        keyword |= TOKEN_IS(part, word->data, word->len);
                    }
                    if (keyword) {
                        continue;
                    }
                    changed = !TOKEN_IS(part, "strlen32")
                              && !TOKEN_IS(part, "opt_strlen32");
                    call_end = csane_tokens_match(&body, k);
                    caller = csane_tokens_previous(&body, caller);
                    changed |= caller >= body.range.first
                               && (TOKEN_IS(&tokens->tokens[caller], ".")
                                   || TOKEN_IS(&tokens->tokens[caller], "->"));
                    break;
                }
                if (changed) {
                    (void)hash_remove_strlen_names(&names, callee->text,
                                                   callee->len);
                    /* Arguments are evaluated before the enclosing call
                     * can change the buffer. Keep its length available to
                     * sibling arguments, including strlen32(name). */
                    if (call_end >= 0) {
                        int32 end;

                        if (hash_lookup_snprintf_names(&formatted,
                                                       callee->text,
                                                       callee->len, &end)) {
                            end = MIN(end, call_end);
                            (void)hash_overwrite_snprintf_names(&formatted,
                                                                callee->text,
                                                                callee->len,
                                                                end);
                        }
                    } else {
                        (void)hash_remove_snprintf_names(&formatted,
                                                         callee->text,
                                                         callee->len);
                    }
                }
            }
            if (j == destination) {
                (void)hash_overwrite_snprintf_names(&formatted, callee->text,
                                                    callee->len,
                                                    item->body.end);
                destination = -1;
            }
            if ((TOKEN_IS(callee, "SNPRINTF")
                 || TOKEN_IS(callee, "fmt_sprintf")
                 || TOKEN_IS(callee, "fmt_snprintf")
                 || TOKEN_IS(callee, "fmt_vsprintf")
                 || TOKEN_IS(callee, "fmt_vsnprintf"))
                && csane_api_classify(file, j) == CSANE_API_DIRECT_CALL) {
                TokenRange content;
                CsaneTokenView arguments;
                int32 comma;

                open = csane_tokens_next(&body, j);
                if (!csane_tokens_group(&body, open, &content, NULL)
                    || !csane_tokens_subview(&arguments, &body, content)) {
                    continue;
                }
                comma = csane_tokens_top_level(&arguments, content.first,
                                               SL(","));
                if (comma < 0 || comma >= content.end) {
                    continue;
                }
                argument = (TokenRange){content.first, comma};
                argument = csane_tokens_unwrap(&body, argument);
                first = token_range_next_significant(tokens, argument,
                                                     argument.first - 1);
                if (first < argument.end
                    && tokens->tokens[first].kind == TOKEN_IDENT
                    && token_range_next_significant(tokens, argument, first)
                       >= argument.end) {
                    destination = first;
                }
                continue;
            }
            if ((!TOKEN_IS(callee, "strlen32")
                 && !TOKEN_IS(callee, "opt_strlen32"))
                || csane_api_classify(file, j) != CSANE_API_DIRECT_CALL) {
                continue;
            }
            open = csane_tokens_next(&body, j);
            if (csane_tokens_arguments(&body, open, args, 1) != 1) {
                continue;
            }
            argument = csane_tokens_unwrap(&body, args[0]);
            first = token_range_next_significant(tokens, argument,
                                                 argument.first - 1);
            if (first >= argument.end
                || tokens->tokens[first].kind != TOKEN_IDENT
                || token_range_next_significant(tokens, argument, first)
                   < argument.end) {
                continue;
            }
            name = &tokens->tokens[first];
            if (TOKEN_IS(callee, "strlen32")
                && hash_lookup_snprintf_names(&formatted, name->text,
                                              name->len, &formatted_end)
                && j < formatted_end) {
                csane_rule_issue(file, callee->offset,
                                 SL("STYLE-STRLEN32-SNPRINTF"),
                                 "reuse the formatter's returned length "
                                 "instead of calling strlen32 on its buffer");
            }
            if (!hash_insert_strlen_names(&names, name->text, name->len)) {
                csane_rule_issue(file, callee->offset,
                                 SL("STYLE-STRLEN32-REPEAT"),
                                 "reuse the length instead of calling "
                                 "strlen32 or opt_strlen32 on the same "
                                 "identifier without an intervening "
                                 "assignment or argument use");
            }
        }
        hash_deinit_strlen_names(&names);
        hash_deinit_snprintf_names(&formatted);
    }
}

/* All offsets refer to the original tokenization. Neither argument text nor
 * whitespace is reconstructed, and unparsed regions produce no AST claims. */
bool
csane_calls_code(CsaneFile *file, int32 index) {
    if (index < 0 || index >= ARRAY_LEN(file->tokens->tokens)) {
        return false;
    }
    return !file->preprocessor->token_roles
           || file->preprocessor->token_roles[index] == C_PP_TOKEN_CODE
           || file->preprocessor->token_roles[index]
              == C_PP_TOKEN_MACRO_REPLACEMENT;
}

bool
csane_calls_generated(char *path, int32 path_len) {
    return ENDS_WITH(path, path_len, ".meta.h");
}

SourceLocation
csane_calls_location(CsaneFile *file, int32 index) {
    return tokenization_source_location(file->tokens,
                                        file->tokens->tokens[index].offset);
}

static bool
csane_calls_line_break(CsaneFile *file, int32 before, int32 after) {
    return csane_calls_location(file, before).line
           < csane_calls_location(file, after).line;
}

static bool
csane_calls_equal_token(Tokenization *tokens, int32 left, int32 right) {
    Token *a = &tokens->tokens[left];
    Token *b = &tokens->tokens[right];
    return a->kind == b->kind && a->len == b->len
           && !memcmp64(a->text, b->text, a->len);
}

/* Match names equal except for one word in a and another one in b, such as
 * body_start and body_stop. */
static bool
csane_calls_word_pair(Token *a, Token *b,
                      char *word_a, int32 word_a_len,
                      char *word_b, int32 word_b_len) {
    if (a->len - word_a_len != b->len - word_b_len) {
        return false;
    }

    for (int32 i = 0; i + word_a_len <= a->len; i += 1) {
        int32 suffix = i + word_a_len;

        if ((i == 0 || a->text[i - 1] == '_')
            && (suffix == a->len || a->text[suffix] == '_')
            && STREQUAL(a->text + i, word_a_len, word_a, word_a_len)
            && STREQUAL(b->text + i, word_b_len, word_b, word_b_len)
            && !memcmp64(a->text, b->text, i)
            && !memcmp64(a->text + suffix, b->text + i + word_b_len,
                         a->len - suffix)) {
            return true;
        }
    }
    return false;
}

static bool
csane_calls_related(Token *a, Token *b) {
    int32 prefix;

    if (b->len == a->len + 4
        && !memcmp64(b->text, a->text, a->len)
        && ENDS_WITH(b->text, b->len, "_len")) {
        return true;
    }
    if (a->len > 0 && b->len == a->len + 1
        && b->text[0] == 'n'
        && !memcmp64(b->text + 1, a->text, a->len)) {
        return true;
    }

    if (a->len >= 1 && a->text[a->len - 1] == 'x') {
        prefix = a->len - 1;
        if ((prefix == 0 || a->text[prefix - 1] == '_')
            && b->len == prefix + 1
            && !memcmp64(a->text, b->text, prefix)
            && b->text[prefix] == 'y') {
            return true;
        }
    }
    if (ENDS_WITH(a->text, a->len, "width")) {
        prefix = a->len - 5;
        if ((prefix == 0 || a->text[prefix - 1] == '_')
            && b->len == prefix + 6
            && !memcmp64(a->text, b->text, prefix)
            && ENDS_WITH(b->text, b->len, "height")) {
            return true;
        }
    }
    if (a->len == b->len) {
        int32 word_len = SFLIT16("upper")->len;
        int32 suffix;

        prefix = 0;
        while (prefix < a->len && a->text[prefix] == b->text[prefix]) {
            prefix += 1;
        }
        suffix = prefix + word_len;
        if (suffix <= a->len
            && (prefix == 0 || a->text[prefix - 1] == '_')
            && (suffix == a->len || a->text[suffix] == '_')
            && !memcmp64(a->text + suffix, b->text + suffix, a->len - suffix)
            && ((STREQUAL(a->text + prefix, word_len, "upper")
                 && STREQUAL(b->text + prefix, word_len, "lower"))
                || (STREQUAL(a->text + prefix, word_len, "lower")
                    && STREQUAL(b->text + prefix, word_len, "upper")))) {
            return true;
        }
    }
    return csane_calls_word_pair(a, b, SL("start"), SL("stop"))
           || csane_calls_word_pair(a, b, SL("start"), SL("end"))
           || csane_calls_word_pair(a, b, SL("num"), SL("den"))
           || csane_calls_word_pair(a, b, SL("numerator"), SL("denominator"))
           || csane_calls_word_pair(a, b, SL("rtol"), SL("atol"))
           || csane_calls_word_pair(a, b, SL("nrows"), SL("ncols"));
}

/* Call-layout and contextual rules use original token ranges rather than
 * requiring an AST for the containing translation unit. */
static int32
csane_call_next(CsaneFile *file, TokenRange range, int32 after) {
    int32 result;

    result = token_range_next_significant(file->tokens, range, after);
    while (result < range.end
           && c_preprocessor_token_is_line_splice(file->tokens, result)) {
        result = token_range_next_significant(file->tokens, range, result);
    }
    return result;
}

static int32
csane_call_previous(CsaneFile *file, TokenRange range, int32 before) {
    int32 result;

    result = token_range_previous_significant(file->tokens, range, before);
    while (result >= range.first
           && c_preprocessor_token_is_line_splice(file->tokens, result)) {
        result = token_range_previous_significant(file->tokens, range, result);
    }
    return result;
}

static bool
csane_call_declaration_word(Token *token) {
    return token->kind == TOKEN_IDENT
           && !TOKEN_IS(token, "return") && !TOKEN_IS(token, "else")
           && !TOKEN_IS(token, "do") && !TOKEN_IS(token, "case")
           && !TOKEN_IS(token, "goto") && !TOKEN_IS(token, "sizeof");
}

/* Compiler builtins and upper case names, which are probably macros. All pieces
 * of a pasted name count, so run_##KIND is not upper case. */
static bool
csane_call_may_break_first(CsaneFile *file, TokenRange range, int32 name) {
    Token *tokens = file->tokens->tokens;

    while (name >= range.first) {
        int32 paste = csane_call_previous(file, range, name);

        if (BEGINS_WITH(tokens[name].text, tokens[name].len, "__builtin_")) {
            return true;
        }
        if (csane_name_kind(&tokens[name]) != CSANE_NAME_MACRO) {
            return false;
        }
        if (paste < range.first || !TOKEN_IS(&tokens[paste], "##")) {
            return true;
        }
        name = csane_call_previous(file, range, paste);
    }
    return false;
}

/* Function headers in a macro replacement are not top-level items. There, a
 * name, possibly pasted, is declared if a type comes before it. */
static bool
csane_call_macro_declarator(CsaneFile *file, TokenRange range, int32 name) {
    Token *tokens = file->tokens->tokens;
    int32 before = csane_call_previous(file, range, name);
    int32 type;

    while (before >= range.first && TOKEN_IS(&tokens[before], "##")) {
        before = csane_call_previous(file, range, before);
        before = csane_call_previous(file, range, before);
    }
    type = before;
    while (type >= range.first && TOKEN_IS(&tokens[type], "*")) {
        type = csane_call_previous(file, range, type);
    }
    if (type < range.first || !csane_call_declaration_word(&tokens[type])) {
        return false;
    }
    if (type == before || csane_type_name(&tokens[type])) {
        return true;
    }

    /* Distinguish 'T *name(' from the product 'x = a*name('. */
    before = csane_call_previous(file, range, type);
    return before < range.first
           || csane_call_declaration_word(&tokens[before])
           || TOKEN_IS(&tokens[before], ";")
           || TOKEN_IS(&tokens[before], "{")
           || TOKEN_IS(&tokens[before], "}");
}

static bool
csane_call_string(Token *token) {
    int32 quote;

    if (token->kind != TOKEN_LITERAL) {
        return false;
    }

    quote = literal_quote_idx(token->text, token->len, 0);
    return quote >= 0 && token->text[quote] == '"';
}

/* A string-literal argument may contain adjacent literals or redundant
 * parentheses, but no other expression tokens. */
static bool
csane_call_literal_argument(CsaneFile *file, CsaneTokenView *view,
                            TokenRange range) {
    CsaneTokenView argument;
    int32 index;
    bool found = false;

    range = csane_tokens_unwrap(view, range);
    if (!csane_tokens_subview(&argument, view, range)) {
        return false;
    }

    index = csane_tokens_next(&argument, range.first - 1);
    while (index < range.end) {
        if (c_preprocessor_token_is_line_splice(file->tokens, index)) {
            index = csane_tokens_next(&argument, index);
            continue;
        }
        if (!csane_call_string(&file->tokens->tokens[index])) {
            return false;
        }

        found = true;
        index = csane_tokens_next(&argument, index);
    }
    return found;
}

static bool
csane_call_format(CsaneFile *file, TokenRange range) {
    for (int32 i = range.first; i < range.end; i += 1) {
        Token *token = &file->tokens->tokens[i];
        int32 quote;
        int32 end;

        if (!csane_call_string(token)) {
            continue;
        }
        quote = literal_quote_idx(token->text, token->len, 0);
        end = quote + 1;
        while (end < token->len) {
            if (token->text[end] == '\\') {
                end += 2;
            } else if (token->text[end] == '"') {
                break;
            } else {
                end += 1;
            }
        }
        for (int32 j = quote + 1; j < end; j += 1) {
            if (token->text[j] == '\\') {
                j += 1;
            } else if (token->text[j] == '%' && j + 1 < end) {
                return true;
            }
        }
    }
    return false;
}

static bool
csane_call_macro_fragments(CsaneFile *file, TokenRange range) {
    for (int32 i = range.first; i < range.end; i += 1) {
        Token *token = &file->tokens->tokens[i];
        if (token->kind == TOKEN_IDENT
            && csane_name_kind(token) == CSANE_NAME_MACRO) {
            return true;
        }
    }
    return false;
}

/* Macro parameters need not be uppercase. Read the corresponding
 * definition rather than guessing their spelling from identifier case. */

/* Literal alignment applies only to adjacent literals at the start of
 * one argument. A nested call owns its literals; the enclosing call must not
 * report them a second time. Perl likewise ignores literals buried in an
 * expression or separated by comments/other tokens. */
static void
csane_call_literals(CsaneFile *file, TokenRange range) {
    int32 first;
    int32 previous;

    if (csane_call_macro_fragments(file, range)) {
        return;
    }

    first = token_range_first_significant(file->tokens, range);
    if (first >= range.end
        || !csane_call_string(&file->tokens->tokens[first])) {
        return;
    }

    previous = first;
    for (int32 i = first + 1; i < range.end; i += 1) {
        Token *token = &file->tokens->tokens[i];
        if (token->kind == TOKEN_COMMENT) {
            return;
        }

        if (token_is_trivia(token)) {
            continue;
        }
        if (!csane_call_string(token)) {
            return;
        }
        if (csane_calls_line_break(file, previous, i)
            && csane_calls_location(file, first).column
               != csane_calls_location(file, i).column) {
            csane_rule_issue(file, token->offset, SL("FMT-LITERAL-ALIGN"),
                             "call string literal is not aligned "
                             "with first literal");
            return;
        }

        previous = i;
    }
}

/* Local argument information is independent of expression parsing. */
typedef struct CsaneCallArgument {
    int32 first;
    int32 last;
    bool format;
} CsaneCallArgument;

static int32
csane_call_arguments(CsaneFile *file, CsaneTokenView *view,
                     CsaneCallArgument *args, int32 capacity) {
    TokenRange ranges[256];
    int32 parts;
    int32 count = 0;

    if (!BETWEEN(capacity, 0, 256)) {
        return -1;
    }

    parts = csane_tokens_split(view, SL(","), ranges, capacity);
    if (!BETWEEN(parts, 0, capacity)) {
        return -1;
    }

    for (int32 i = 0; i < parts; i += 1) {
        TokenRange range = ranges[i];
        int32 first = csane_call_next(file, range, range.first - 1);
        int32 last = csane_call_previous(file, range, range.end);
        if (first >= range.end) {
            continue;
        }
        args[count].first = first;
        args[count].last = last;
        args[count].format = csane_call_format(file, range);
        count += 1;
    }
    return count;
}

enum CsaneCallLiteralKind {
    CSANE_CALL_LITERAL_OTHER = 1,
    CSANE_CALL_LITERAL_NULL,
    CSANE_CALL_LITERAL_INTEGER,
    CSANE_CALL_LITERAL_FLOAT,
};

static enum CsaneCallLiteralKind
csane_call_literal_kind(CsaneFile *file, CsaneTokenView *view,
                        CsaneCallArgument *arg) {
    TokenRange range = {arg->first, arg->last + 1};
    int32 first;
    bool hex;
    Token *token;

    range = csane_tokens_unwrap(view, range);
    first = csane_call_next(file, range, range.first - 1);
    if (first >= range.end) {
        return CSANE_CALL_LITERAL_OTHER;
    }

    token = &file->tokens->tokens[first];
    if (TOKEN_IS(token, "NULL")
        && csane_call_next(file, range, first) == range.end) {
        return CSANE_CALL_LITERAL_NULL;
    }

    if (TOKEN_IS(token, "+") || TOKEN_IS(token, "-")) {
        first = csane_call_next(file, range, first);
        if (first >= range.end) {
            return CSANE_CALL_LITERAL_OTHER;
        }

        token = &file->tokens->tokens[first];
    }
    if (!token_is_number(token)
        || csane_call_next(file, range, first) != range.end) {
        return CSANE_CALL_LITERAL_OTHER;
    }

    /* Hexadecimal digits can contain e/E, but hex floats use p/P. */
    hex = token->len >= 2 && token->text[0] == '0'
          && (token->text[1] == 'x' || token->text[1] == 'X');
    for (int32 i = 0; i < token->len; i += 1) {
        char c = token->text[i];
        if (c == '.' || (hex && (c == 'p' || c == 'P'))
            || (!hex && (c == 'e' || c == 'E'))) {
            return CSANE_CALL_LITERAL_FLOAT;
        }
    }
    return CSANE_CALL_LITERAL_INTEGER;
}

/* Infer a pair only from an isolated run of two literals of the same kind,
 * preceded by NULL or a numeric literal of the opposite kind. */
static bool
csane_call_numeric_pair(CsaneFile *file, CsaneTokenView *view,
                        CsaneCallArgument *args, int32 count,
                        int32 index) {
    enum CsaneCallLiteralKind kind;
    enum CsaneCallLiteralKind previous;

    if (index == 0 || index + 1 >= count) {
        return false;
    }

    kind = csane_call_literal_kind(file, view, &args[index]);
    if (kind != CSANE_CALL_LITERAL_INTEGER
        && kind != CSANE_CALL_LITERAL_FLOAT) {
        return false;
    }

    previous = csane_call_literal_kind(file, view, &args[index - 1]);
    if (previous == kind || previous == CSANE_CALL_LITERAL_OTHER) {
        return false;
    }
    return csane_call_literal_kind(file, view, &args[index + 1]) == kind
           && (index + 2 == count
               || csane_call_literal_kind(file, view, &args[index + 2])
                  != kind);
}

/* A value and LENGTH(value), opt_strlen32(value), or strlen32(value) are
 * related only when the complete expression is identical on both sides.
 * Ignore whitespace and comments, but not extra operations or arguments to
 * the length call. */
static bool
csane_call_matching_length(CsaneFile *file, CsaneTokenView *view,
                           CsaneCallArgument *array,
                           CsaneCallArgument *length) {
    Tokenization *tokens = file->tokens;
    TokenRange array_range = {array->first, array->last + 1};
    TokenRange length_range = {length->first, length->last + 1};
    TokenRange operand;
    int32 open;
    int32 left;
    int32 right;

    if (tokens->tokens[array->first].kind != TOKEN_IDENT
        || (!TOKEN_IS(&tokens->tokens[length->first], "LENGTH")
            && !TOKEN_IS(&tokens->tokens[length->first], "opt_strlen32")
            && !TOKEN_IS(&tokens->tokens[length->first], "strlen32"))) {
        return false;
    }

    open = csane_call_next(file, length_range, length->first);
    if (open >= length_range.end
        || !TOKEN_IS(&tokens->tokens[open], "(")
        || csane_tokens_match(view, open) != length->last) {
        return false;
    }

    operand = (TokenRange){open + 1, length->last};
    array_range = csane_tokens_unwrap(view, array_range);
    operand = csane_tokens_unwrap(view, operand);
    left = csane_call_next(file, array_range, array_range.first - 1);
    right = csane_call_next(file, operand, operand.first - 1);
    while (left < array_range.end && right < operand.end) {
        Token *a = &tokens->tokens[left];
        Token *b = &tokens->tokens[right];
        if (a->kind != b->kind || a->len != b->len
            || memcmp64(a->text, b->text, a->len)) {
            return false;
        }

        left = csane_call_next(file, array_range, left);
        right = csane_call_next(file, operand, right);
    }
    return left == array_range.end && right == operand.end;
}

/* Compare expression tokens, ignoring comments and whitespace but not
 * operators, suffixes or index structure. */
static bool
csane_call_equal_tokens(CsaneFile *file, TokenRange a, TokenRange b) {
    Tokenization *tokens = file->tokens;
    int32 left = csane_call_next(file, a, a.first - 1);
    int32 right = csane_call_next(file, b, b.first - 1);

    while (left < a.end && right < b.end) {
        Token *x = &tokens->tokens[left];
        Token *y = &tokens->tokens[right];
        if (x->kind != y->kind || x->len != y->len
            || memcmp64(x->text, y->text, x->len)) {
            return false;
        }

        left = csane_call_next(file, a, left);
        right = csane_call_next(file, b, right);
    }
    return left == a.end && right == b.end;
}

/* Match array[MACRO] or &array[MACRO]. Generated names, such as
 * CY_INPUT_SLOT_qs, only have an uppercase first word. */
static bool
csane_call_macro_element(CsaneFile *file, CsaneTokenView *view,
                         CsaneCallArgument *arg, TokenRange *array) {
    Tokenization *tokens = file->tokens;
    TokenRange range = {arg->first, arg->last + 1};
    Token *macro;
    int32 open = arg->first;
    int32 index;
    int32 word_len = 0;

    if (TOKEN_IS(&tokens->tokens[open], "&")) {
        open = csane_call_next(file, range, open);
        range.first = open;
    }
    while (open < range.end) {
        if (TOKEN_IS(&tokens->tokens[open], "[")) {
            int32 close = csane_tokens_match(view, open);

            if (close == arg->last) {
                break;
            }
            if (close < 0) {
                return false;
            }

            open = close;
        }
        open = csane_call_next(file, range, open);
    }
    if (open >= range.end) {
        return false;
    }

    index = csane_call_next(file, range, open);
    macro = &tokens->tokens[index];
    if (csane_call_next(file, range, index) != arg->last
        || macro->kind != TOKEN_IDENT) {
        return false;
    }

    while (word_len < macro->len
           && (BETWEEN(macro->text[word_len], 'A', 'Z')
               || (word_len > 0
                   && BETWEEN(macro->text[word_len], '0', '9')))) {
        word_len += 1;
    }
    if (!csane_token_macro_name(macro)
        && (word_len < 2 || macro->text[word_len] != '_')) {
        return false;
    }

    *array = (TokenRange){range.first, open};
    return csane_bounds_value_expression(file, *array);
}

/* Two consecutive elements of the same array are related. Longer runs are
 * lists, not pairs. */
static bool
csane_call_array_pair(CsaneFile *file, CsaneTokenView *view,
                      CsaneCallArgument *args, int32 count, int32 index) {
    TokenRange array;

    if (index + 1 >= count
        || !csane_call_macro_element(file, view, &args[index], &array)) {
        return false;
    }

    for (int32 i = index - 1; i <= index + 2; i += 1) {
        TokenRange other;
        bool same;

        if (i == index || !BETWEEN(i, 0, count - 1)) {
            continue;
        }

        same = csane_call_macro_element(file, view, &args[i], &other)
               && csane_call_equal_tokens(file, array, other);
        if (same != (i == index + 1)) {
            return false;
        }
    }
    return true;
}

/* Related member names must share the same owner path. Accept optional
 * address-of operators as for standalone names, not arbitrary expressions. */
static bool
csane_call_related_names(CsaneFile *file, CsaneCallArgument *a,
                         CsaneCallArgument *b, bool declaration) {
    Token *tokens = file->tokens->tokens;
    TokenRange arange = {a->first, a->last + 1};
    TokenRange brange = {b->first, b->last + 1};
    int32 left = a->first;
    int32 right = b->first;

    if (tokens[a->last].kind != TOKEN_IDENT
        || tokens[b->last].kind != TOKEN_IDENT
        || !csane_calls_related(&tokens[a->last], &tokens[b->last])) {
        return false;
    }
    if (declaration) {
        return true;
    }

    if (TOKEN_IS(&tokens[left], "&")) {
        left = csane_call_next(file, arange, left);
    }
    if (TOKEN_IS(&tokens[right], "&")) {
        right = csane_call_next(file, brange, right);
    }
    while (left < a->last && right < b->last) {
        if (tokens[left].kind != TOKEN_IDENT
            || !csane_calls_equal_token(file->tokens, left, right)) {
            return false;
        }

        left = csane_call_next(file, arange, left);
        right = csane_call_next(file, brange, right);
        if (left >= a->last || right >= b->last
            || (!TOKEN_IS(&tokens[left], ".")
                && !TOKEN_IS(&tokens[left], "->"))
            || !csane_calls_equal_token(file->tokens, left, right)) {
            return false;
        }

        left = csane_call_next(file, arange, left);
        right = csane_call_next(file, brange, right);
    }
    return left == a->last && right == b->last;
}

/* SP(array, index) replaces matching array_lens[index], array[index]
 * arguments, whether standalone variables or struct members. The owner path
 * is empty for standalone arrays. Require identical paths and indices so a
 * merely similar name or index cannot trigger a replacement suggestion. */
static bool
csane_call_sp_pair(CsaneFile *file, CsaneTokenView *view,
                   CsaneCallArgument *length, CsaneCallArgument *string) {
    Tokenization *tokens = file->tokens;
    TokenRange lrange = {length->first, length->last + 1};
    TokenRange srange = {string->first, string->last + 1};
    int32 lopen;
    int32 sopen;
    int32 lname;
    int32 sname;
    Token *length_token = NULL;
    Token *string_token = NULL;

    if (!TOKEN_IS(&tokens->tokens[length->last], "]")
        || !TOKEN_IS(&tokens->tokens[string->last], "]")) {
        return false;
    }

    lopen = csane_tokens_match(view, length->last);
    sopen = csane_tokens_match(view, string->last);
    if (lopen < 0 || sopen < 0) {
        return false;
    }

    lname = csane_call_previous(file, lrange, lopen);
    sname = csane_call_previous(file, srange, sopen);
    if (lname < length->first || sname < string->first) {
        return false;
    }

    length_token = &tokens->tokens[lname];
    string_token = &tokens->tokens[sname];
    if (length_token->kind != TOKEN_IDENT || string_token->kind != TOKEN_IDENT
        || string_token->len < 1
        || string_token->text[string_token->len - 1] != 's'
        || length_token->len != string_token->len + 5
        || memcmp64(length_token->text, string_token->text, string_token->len)
        || !ENDS_WITH(length_token->text, length_token->len, "_lens")) {
        return false;
    }
    return csane_call_equal_tokens(file,
                                   (TokenRange){length->first, lname},
                                   (TokenRange){string->first, sname})
           && csane_call_equal_tokens(file,
                                      (TokenRange){lopen + 1, length->last},
                                      (TokenRange){sopen + 1, string->last});
}

/* Follow format conversions to find the two arguments consumed by %.*s.
 * The existing format-string recognition chooses the format argument; this
 * parser only handles literal formats, without guessing dynamic expressions. */
static void
csane_call_sp_format(CsaneFile *file, CsaneTokenView *view,
                     CsaneCallArgument *args, int32 count, int32 format) {
    Tokenization *tokens = file->tokens;
    TokenRange range = {args[format].first, args[format].last + 1};
    int32 next_arg = format + 1;

    for (int32 i = csane_call_next(file, range, range.first - 1);
         i < range.end; i = csane_call_next(file, range, i)) {
        Token *literal = &tokens->tokens[i];
        int32 quote;
        int32 end;

        if (!csane_call_string(literal)) {
            return;
        }

        quote = literal_quote_idx(literal->text, literal->len, 0);
        end = literal->len - 1;
        for (int32 j = quote + 1; j < end;) {
            int32 start;
            int32 stars = 0;
            char conversion;

            if (literal->text[j] == '\\') {
                j += 2;
                continue;
            }
            if (literal->text[j] != '%') {
                j += 1;
                continue;
            }
            start = j;
            j += 1;
            if (j < end && literal->text[j] == '%') {
                j += 1;
                continue;
            }
            while (j < end && (literal->text[j] == '-'
                               || literal->text[j] == '+'
                               || literal->text[j] == ' '
                               || literal->text[j] == '#'
                               || literal->text[j] == '0'
                               || literal->text[j] == '\'')) {
                j += 1;
            }
            if (j < end && literal->text[j] == '*') {
                stars += 1;
                j += 1;
            } else {
                while (j < end && literal->text[j] >= '0'
                       && literal->text[j] <= '9') {
                    j += 1;
                }
            }
            if (j < end && literal->text[j] == '.') {
                j += 1;
                if (j < end && literal->text[j] == '*') {
                    stars += 1;
                    j += 1;
                } else {
                    while (j < end && literal->text[j] >= '0'
                           && literal->text[j] <= '9') {
                        j += 1;
                    }
                }
            }
            if (j < end && (literal->text[j] == 'h'
                            || literal->text[j] == 'l')) {
                char modifier = literal->text[j];
                j += 1;
                if (j < end && literal->text[j] == modifier) {
                    j += 1;
                }
            } else if (j < end && (literal->text[j] == 'j'
                                   || literal->text[j] == 'z'
                                   || literal->text[j] == 't'
                                   || literal->text[j] == 'L')) {
                j += 1;
            } else if (j < end && literal->text[j] == 'w') {
                j += 1;
                while (j < end && literal->text[j] >= '0'
                       && literal->text[j] <= '9') {
                    j += 1;
                }
            }
            if (j >= end) {
                return;
            }

            conversion = literal->text[j];
            if (conversion != 'd' && conversion != 'i'
                && conversion != 'u' && conversion != 'o'
                && conversion != 'x' && conversion != 'X'
                && conversion != 'f' && conversion != 'F'
                && conversion != 'e' && conversion != 'E'
                && conversion != 'g' && conversion != 'G'
                && conversion != 'a' && conversion != 'A'
                && conversion != 'c' && conversion != 's'
                && conversion != 'p' && conversion != 'n') {
                return;
            }

            if (j == start + 3 && conversion == 's'
                && literal->text[start + 1] == '.'
                && literal->text[start + 2] == '*'
                && next_arg + 1 < count
                && csane_call_sp_pair(file, view, &args[next_arg],
                                      &args[next_arg + 1])) {
                csane_rule_issue(file,
                                 tokens->tokens[args[next_arg].first].offset,
                                 SL("STYLE-SP-SOA"),
                                 "use SP(array, index) for %.*s with "
                                 "parallel string arrays");
            }
            next_arg += 1 + stars;
            j += 1;
        }
    }
}

static int32
csane_call_count_on_line(CsaneFile *file, CsaneCallArgument *args,
                         int32 count, int32 line) {
    int32 result = 0;
    for (int32 i = 0; i < count; i += 1) {
        if (csane_calls_location(file, args[i].first).line == line) {
            result += 1;
        }
    }
    return result;
}

static void
csane_calls_check_related(CsaneFile *file, CsaneTokenView *view,
                          CsaneCallArgument *args, int32 count,
                          bool declaration) {
    Tokenization *tokens = file->tokens;

    for (int32 i = 0; i + 1 < count; i += 1) {
        int32 a = args[i].last;
        int32 b = args[i + 1].last;
        int32 line_a;
        int32 line_b;
        SourceLocation first;
        int32 end;
        int32 width;
        bool related = csane_call_related_names(file, &args[i], &args[i + 1],
                                                declaration);

        if (!related && !declaration) {
            related = csane_call_matching_length(file, view, &args[i],
                                                 &args[i + 1])
                      || csane_call_numeric_pair(file, view, args, count, i)
                      || csane_call_array_pair(file, view, args, count, i);
        }
        if (!related) {
            continue;
        }
        line_a = csane_calls_location(file, a).line;
        line_b = csane_calls_location(file, b).line;
        if (line_a == line_b) {
            continue;
        }
        if (csane_call_count_on_line(file, args, count, line_a) != 1
            || csane_call_count_on_line(file, args, count, line_b) != 1) {
            csane_rule_issue(file, tokens->tokens[b].offset,
                             SL("FMT-RELATED-ARGS"),
                             "related arguments must either be on the same line"
                             ", or have a line for each without other args.");
            break;
        }
        if (file->column_limit <= 0
            || !csane_wrap_safe(file, args[i].first, b, false)) {
            continue;
        }
        first = csane_calls_location(file, args[i].first);
        end = tokenization_physical_line_end_offset(tokens, line_b);
        if (tokens->text[end - 1] == '\n') {
            end -= 1;
        }
        width = csane_wrap_flat_length(tokens->text,
                                       first.offset - first.column, end,
                                       file->column_limit);
        if (BETWEEN(width, 0, file->column_limit)) {
            csane_rule_issue(file, tokens->tokens[b].offset,
                             SL("FMT-RELATED-ARGS"),
                             "related arguments fit on one line but are "
                             "split across multiple lines");
            break;
        }
    }
}

/* Whether joining the lines of a call, and the code around it, fits. */
static bool
csane_calls_fits_one_line(CsaneFile *file, int32 name, int32 close) {
    Tokenization *tokens = file->tokens;
    SourceLocation first = csane_calls_location(file, name);
    int32 line = csane_calls_location(file, close).line;
    int32 end;
    int32 width;

    if (!csane_wrap_safe(file, name, close, false)) {
        return false;
    }

    end = tokenization_physical_line_end_offset(tokens, line);
    if (tokens->text[end - 1] == '\n') {
        end -= 1;
    }
    width = csane_wrap_flat_length(tokens->text, first.offset - first.column,
                                   end, file->column_limit);
    return width >= 0
           && (file->column_limit <= 0 || width <= file->column_limit);
}

/* A wrapped CLAMP keeps its bounds together: on a line after the value, on a
 * line for each, or with the upper bound below the lower bound. */
static void
csane_calls_check_clamp(CsaneFile *file, int32 name, int32 close,
                        CsaneCallArgument *args) {
    Tokenization *tokens = file->tokens;
    SourceLocation lower = csane_calls_location(file, args[1].first);
    SourceLocation upper = csane_calls_location(file, args[2].first);

    if (csane_calls_fits_one_line(file, name, close)) {
        csane_rule_issue(file, tokens->tokens[name].offset,
                         SL("FMT-CLAMP-ARGS"),
                         "CLAMP fits on one line but is split across "
                         "multiple lines");
        return;
    }

    if (!csane_calls_line_break(file, args[0].last, args[1].first)
        && csane_calls_line_break(file, args[1].last, args[2].first)
        && lower.column != upper.column) {
        csane_rule_issue(file, tokens->tokens[args[2].first].offset,
                         SL("FMT-CLAMP-ARGS"),
                         "align the upper bound of CLAMP with the lower bound, "
                         "or break the line before the lower bound");
    }
    return;
}

/* A wrapped ASSERT_CLOSE(a, b, tol) keeps the compared values together, or has
 * a line for each argument. */
static void
csane_calls_check_assert_close(CsaneFile *file, int32 name, int32 close,
                               CsaneCallArgument *args) {
    Tokenization *tokens = file->tokens;

    if (csane_calls_fits_one_line(file, name, close)) {
        csane_rule_issue(file, tokens->tokens[name].offset,
                         SL("FMT-ASSERT-CLOSE-ARGS"),
                         "ASSERT_CLOSE fits on one line but is split across "
                         "multiple lines");
        return;
    }

    if (csane_calls_line_break(file, args[0].last, args[1].first)
        && !csane_calls_line_break(file, args[1].last, args[2].first)) {
        csane_rule_issue(file, tokens->tokens[args[2].first].offset,
                         SL("FMT-ASSERT-CLOSE-ARGS"),
                         "put the first two arguments of ASSERT_CLOSE on the "
                         "same line, or each argument on its own line");
    }
    return;
}

/* Recognized file-scope macro invocations have their own first-argument
 * rule; arbitrary file-scope expressions are not classified as macros. */

/* A free2 size computed with strlen32(pointer) cannot be evaluated when
 * pointer is NULL, even though free2 itself accepts NULL. Match complete
 * argument expressions rather than similarly named variables. */
static bool
csane_call_free2_strlen_operand(CsaneFile *file, CsaneTokenView *view,
                                TokenRange pointer, TokenRange operand) {
    Tokenization *tokens = file->tokens;
    CsaneTokenView expression;
    TokenRange argument;
    int32 name;
    int32 open;
    int32 close;

    operand = csane_tokens_unwrap(view, operand);
    if (!csane_tokens_subview(&expression, view, operand)) {
        return false;
    }

    name = csane_call_next(file, operand, operand.first - 1);
    if (name >= operand.end
        || !TOKEN_IS(&tokens->tokens[name], "strlen32")) {
        return false;
    }

    open = csane_call_next(file, operand, name);
    if (open >= operand.end || !TOKEN_IS(&tokens->tokens[open], "(")) {
        return false;
    }

    close = csane_tokens_match(&expression, open);
    if (close < 0 || csane_call_next(file, operand, close) < operand.end) {
        return false;
    }

    argument = (TokenRange){open + 1, close};
    argument = csane_tokens_unwrap(&expression, argument);
    return csane_call_equal_tokens(file, pointer, argument);
}

static bool
csane_call_free2_strlen_size(CsaneFile *file, CsaneTokenView *view,
                             TokenRange pointer, TokenRange size) {
    Tokenization *tokens = file->tokens;
    CsaneTokenView expression;
    TokenRange first;
    TokenRange second;
    int32 plus;
    int32 one;

    size = csane_tokens_unwrap(view, size);
    if (!csane_tokens_subview(&expression, view, size)) {
        return false;
    }

    plus = csane_tokens_top_level(&expression, size.first - 1, SL("+"));
    if (plus < size.first || plus >= size.end) {
        return false;
    }

    first = csane_tokens_unwrap(&expression,
                                (TokenRange){size.first, plus});
    second = csane_tokens_unwrap(&expression,
                                 (TokenRange){plus + 1, size.end});
    one = csane_call_next(file, second, second.first - 1);
    if (one < second.end && TOKEN_IS(&tokens->tokens[one], "1")
        && csane_call_next(file, second, one) >= second.end) {
        return csane_call_free2_strlen_operand(file, &expression,
                                               pointer, first);
    }

    one = csane_call_next(file, first, first.first - 1);
    return one < first.end && TOKEN_IS(&tokens->tokens[one], "1")
           && csane_call_next(file, first, one) >= first.end
           && csane_call_free2_strlen_operand(file, &expression,
                                              pointer, second);
}

/* Match ARRAY_LEN(array), optionally parenthesized or after a cast. */
static bool
csane_call_is_array_len(CsaneFile *file, CsaneTokenView *view,
                        TokenRange array, TokenRange factor) {
    Tokenization *tokens = file->tokens;
    TokenRange args[1];
    int32 name;
    int32 open;
    int32 close;

    factor = csane_tokens_unwrap(view, factor);
    name = csane_call_next(file, factor, factor.first - 1);
    if (name < factor.end && TOKEN_IS(&tokens->tokens[name], "(")) {
        close = csane_tokens_match(view, name);
        if (close < 0) {
            return false;
        }

        name = csane_call_next(file, factor, close);
    }
    if (name >= factor.end || !TOKEN_IS(&tokens->tokens[name], "ARRAY_LEN")) {
        return false;
    }

    open = csane_call_next(file, factor, name);
    if (open >= factor.end
        || csane_tokens_arguments(view, open, args, LENGTH(args)) != 1) {
        return false;
    }

    close = csane_tokens_match(view, open);
    return csane_call_next(file, factor, close) >= factor.end
           && csane_call_equal_tokens(file, array,
                                      csane_tokens_unwrap(view, args[0]));
}

/* The size must be a plain product with ARRAY_LEN(array) as a factor. */
static bool
csane_call_array_zero_size(CsaneFile *file, CsaneTokenView *view,
                           TokenRange array, TokenRange size) {
    char *operators[] = {
        "+", "-", "/", "%", "<<", ">>", "?",
    };
    CsaneTokenView product;
    TokenRange factors[8];
    int32 count;

    size = csane_tokens_unwrap(view, size);
    if (!csane_tokens_subview(&product, view, size)) {
        return false;
    }

    for (int32 i = 0; i < LENGTH(operators); i += 1) {
        char *operator = operators[i];

        if (csane_tokens_top_level(&product, size.first - 1,
                                   operator, strlen32(operator)) != size.end) {
            return false;
        }
    }

    count = csane_tokens_split(&product, SL("*"), factors, LENGTH(factors));
    if (!BETWEEN(count, 2, LENGTH(factors))) {
        return false;
    }

    for (int32 i = 0; i < count; i += 1) {
        if (csane_call_is_array_len(file, &product, array, factors[i])) {
            return true;
        }
    }
    return false;
}

/* ARRAY_ZERO itself is defined with the call it replaces. */
static bool
csane_call_in_array_zero_macro(CsaneFile *file, int32 name) {
    CPreprocAnalysis *pp = file->preprocessor;
    CPreprocDefine define = {0};
    int32 directive;

    if (pp->token_roles == NULL
        || pp->token_roles[name] != C_PP_TOKEN_MACRO_REPLACEMENT) {
        return false;
    }

    directive = pp->token_directives[name];
    return directive >= 0 && directive < ARRAY_LEN(pp->directives)
           && c_preprocessor_define_info(file->tokens,
                                         &pp->directives[directive], &define)
           && TOKEN_IS(&file->tokens->tokens[define.name_token], "ARRAY_ZERO");
}

static void
csane_calls_check_format_wrap(CsaneFile *file, CsaneTokenView *view,
                              CsaneCallArgument *args, int32 count, int32 fmt_i,
                              bool on_line) {
    Tokenization *tokens = file->tokens;
    SourceLocation first_location;
    int32 start;
    int32 close_i;
    int32 close_end;
    SourceLocation close_location;
    int32 end;
    int32 max_width;
    int32 width;
    bool split = false;

    if (on_line || fmt_i + 2 >= count) {
        return;
    }

    first_location = csane_calls_location(file, args[fmt_i + 1].first);
    for (int32 i = fmt_i + 1; i < count; i += 1) {
        SourceLocation first = csane_calls_location(file, args[i].first);
        SourceLocation last = csane_calls_location(file, args[i].last);

        if (first.line != last.line) {
            return;
        }

        if (first.line != first_location.line) {
            split = true;
        }
    }
    if (!split) {
        return;
    }

    start = tokens->tokens[args[fmt_i + 1].first].offset;
    close_i = view->range.end;
    close_end = tokens->tokens[close_i].offset + tokens->tokens[close_i].len;
    close_location = csane_calls_location(file, close_i);
    end = tokenization_physical_line_end_offset(tokens, close_location.line);
    max_width = file->column_limit;

    if (end > close_end && tokens->text[end - 1] == '\n') {
        end -= 1;
    }
    while (end > close_end
           && (tokens->text[end - 1] == ' ' || tokens->text[end - 1] == '\t'
               || tokens->text[end - 1] == '\r')) {
        end -= 1;
    }
    if (max_width > 0) {
        int32 suffix = end - close_end;
        max_width -= first_location.column + suffix;
        if (max_width <= 0) {
            return;
        }
    }
    width = csane_wrap_flat_length(tokens->text, start, close_end, max_width);
    if (width < 0 || (max_width > 0 && width > max_width)) {
        return;
    }

    for (int32 i = args[fmt_i + 1].first; i <= close_i; i += 1) {
        if (tokens->tokens[i].kind == TOKEN_COMMENT) {
            return;
        }
    }
    csane_rule_issue(file, start, SL("FMT-FORMAT-ARGS-WRAP"),
                     "format arguments fit on one line but are split "
                     "across multiple lines");
    return;
}

static void
csane_calls_check_string_pair(CsaneFile *file, CsaneCallArgument *args,
                              int32 count, int32 string_count,
                              int32 first_string, int32 second_string) {
    Tokenization *tokens = file->tokens;
    int32 first_line;
    int32 second_line;

    if (string_count != 2 || second_string != first_string + 1) {
        return;
    }

    first_line = csane_calls_location(file, args[first_string].first).line;
    second_line = csane_calls_location(file, args[second_string].first).line;
    if (first_line == second_line) {
        return;
    }

    for (int32 i = 0; i < count; i += 1) {
        int32 begin;
        int32 end;

        if (i == first_string || i == second_string) {
            continue;
        }
        begin = csane_calls_location(file, args[i].first).line;
        end = csane_calls_location(file, args[i].last).line;
        if (BETWEEN(first_line, begin, end)
            || BETWEEN(second_line, begin, end)) {
            int32 tok_i = args[second_string].first;

            csane_rule_issue(file, tokens->tokens[tok_i].offset,
                             SL("FMT-STRING-PAIR"),
                             "related string arguments must share a line "
                             "or each be on its own line");
            break;
        }
    }
    return;
}

void
csane_calls_token_check(CsaneFile *file) {
    Tokenization *tokens = file->tokens;
    CsaneTokenView view = csane_tokens_full(tokens);

    if (csane_calls_generated(file->path, file->path_len)) {
        return;
    }

    for (int32 call_i = 0; call_i < ARRAY_LEN(tokens->tokens); call_i += 1) {
        bool _i10_predicate;
        bool _i11_predicate;
        Token *token = &tokens->tokens[call_i];
        CsaneTokenView local;
        int32 region;
        enum CsaneRegionKind region_kind;
        int32 replacement;
        int32 branch;
        int32 name;
        TokenRange range;
        int32 before;
        enum CsaneLocalKind kind;
        int32 close;
        bool macro;

        if (!TOKEN_IS(token, "(") || !csane_calls_code(file, call_i)) {
            continue;
        }
        local = view;
        region = csane_regions_at_token(file->regions, call_i);
        region_kind = CSANE_REGION_MACRO_REPLACEMENT;
        replacement = csane_regions_enclosing(file->regions, region,
                                              region_kind);
        region_kind = CSANE_REGION_CONDITIONAL_BRANCH;
        branch = csane_regions_enclosing(file->regions, region, region_kind);
        if (replacement >= 0) {
            if (!csane_tokens_view(&local, tokens,
                                   file->regions->items[replacement].tokens)) {
                continue;
            }
        } else if (branch >= 0) {
            CsaneTokenView candidate;
            if (csane_tokens_view(&candidate, tokens,
                                  file->regions->items[branch].tokens)
                && csane_tokens_match(&candidate, call_i) >= 0) {
                local = candidate;
            }
        }
        name = csane_tokens_previous(&local, call_i);
        _i11_predicate = name < 0;
        if (!_i11_predicate) {
            _i11_predicate = tokens->tokens[name].kind != TOKEN_IDENT;
        }
        if (!_i11_predicate) {
            _i11_predicate = !csane_calls_code(file, name);
        }
        if (!_i11_predicate) {
            bool _i11_result;
            do {
                Token *_i11_token = &tokens->tokens[name];

                int32 count = LENGTH(csane_call_keywords);
                for (int32 i = 0; i < count; i += 1) {
                    StrFlex16 *word = csane_call_keywords[i];
                    if (TOKEN_IS(_i11_token, word->data, word->len)) {
                        _i11_result = true;
                        goto _i11_done;
                    }
                }
                _i11_result = false;
                goto _i11_done;
                _i11_done: ;
            } while (false);
            _i11_predicate = _i11_result;
        }
        if (!_i11_predicate) {
            bool _i12_result;
            do {
                CsaneTopLevels *top = file->toplevel;
                if (top == NULL) {
                    _i12_result = false;
                    goto _i12_done;
                }
                for (int32 i = 0; i < ARRAY_LEN(top->items); i += 1) {
                    CsaneTopItem *item = &top->items[i];
                    if (item->name_token == name
                        && (item->kind == CSANE_TOP_FUNCTION_DECLARATION
                            || item->kind == CSANE_TOP_FUNCTION_DEFINITION)) {
                        _i12_result = true;
                        goto _i12_done;
                    }
                }
                _i12_result = false;
                goto _i12_done;
                _i12_done: ;
            } while (false);
            _i11_predicate = _i12_result;
        }
        if (_i11_predicate) {
            continue;
        }
        range = (TokenRange){0, ARRAY_LEN(tokens->tokens)};
        before = csane_tokens_previous(&local, name);
        if (before >= 0
            && (csane_type_name(&tokens->tokens[before])
                || TOKEN_IS(&tokens->tokens[before], "*"))) {
            continue;
        }
        kind = csane_classify_invocation(tokens, range, name);
        if (kind != CSANE_LOCAL_CALL && kind != CSANE_LOCAL_MACRO_INVOCATION) {
            continue;
        }
        _i10_predicate = kind == CSANE_LOCAL_CALL;
        if (_i10_predicate) {
            bool _i10_result;
            do {
                Token *_i10_name = &tokens->tokens[name];
                Token *_i10_open = token;

                char *text = file->tokens->text;
                int32 start = _i10_name->offset + _i10_name->len;
                for (int32 i = start; i < _i10_open->offset; i += 1) {
                    if (text[i] != ' ' && text[i] != '\t'
                        && text[i] != '\r' && text[i] != '\n') {
                        _i10_result = false;
                        goto _i10_done;
                    }
                }
                _i10_result = start < _i10_open->offset;
                goto _i10_done;
                _i10_done: ;
            } while (false);
            _i10_predicate = _i10_result;
        }
        if (_i10_predicate) {
            csane_rule_issue(file, token->offset, SL("FMT-CALL-SPACING"),
                             "no whitespace before call parenthesis");
        }
        close = csane_tokens_match(&local, call_i);
        if (close < 0) {
            continue;
        }
        if (TOKEN_IS(&tokens->tokens[name], "CY_RUN")
            && (before < 0
                || (!TOKEN_IS(&tokens->tokens[before], ".")
                    && !TOKEN_IS(&tokens->tokens[before], "->")))) {
            TokenRange content = {call_i + 1, close};
            CsaneTokenView argument;
            bool found = false;

            if (csane_tokens_subview(&argument, &local, content)) {
                for (int32 i = csane_call_next(file, content, call_i);
                     i < close; i = csane_call_next(file, content, i)) {
                    Token *part = &tokens->tokens[i];
                    int32 callee;
                    bool keyword = false;

                    if (!TOKEN_IS(part, "(") || !csane_calls_code(file, i)) {
                        continue;
                    }
                    callee = csane_call_previous(file, content, i);
                    if (callee < content.first) {
                        continue;
                    }
                    part = &tokens->tokens[callee];
                    if (TOKEN_IS(part, "]")
                        || (TOKEN_IS(part, ")")
                            && !csane_layout_cast(file, &argument, callee))) {
                        found = true;
                        break;
                    }
                    for (int32 j = 0; j < LENGTH(csane_call_keywords); j += 1) {
                        StrFlex16 *word = csane_call_keywords[j];
                        keyword |= TOKEN_IS(part, word->data, word->len);
                    }
                    if (!keyword && !TOKEN_IS(part, "SIZEOF")
                        && !TOKEN_IS(part, "typeof")
                        && !TOKEN_IS(part, "__typeof__")
                        && csane_classify_invocation(tokens, content, callee)
                           != CSANE_LOCAL_UNKNOWN) {
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    csane_rule_issue(file, tokens->tokens[name].offset,
                                     SL("STYLE-CY-RUN-CALL"),
                                     "CY_RUN requires a function call");
                }
            }
        }
        if (TOKEN_IS(&tokens->tokens[name], "strlen32")
            && (before < 0
                || (!TOKEN_IS(&tokens->tokens[before], ".")
                    && !TOKEN_IS(&tokens->tokens[before], "->")))) {
            TokenRange args[1];
            if (csane_tokens_arguments(&local, call_i, args, 1) == 1) {
                if (csane_call_literal_argument(file, &local, args[0])) {
                    csane_rule_issue(file, tokens->tokens[name].offset,
                                     SL("STYLE-STRLEN32-LITERAL"),
                                     "do not call strlen32 directly on a "
                                     "string literal");
                }
                do {
                    TokenRange argument;
                    int32 true_first = name;
                    int32 true_last = close;
                    int32 question;
                    int32 colon;
                    int32 zero;
                    int32 after;
                    int32 left;
                    int32 right;
                    int32 before_condition = -1;
                    bool same = false;
                    bool boundary;

                    for (;;) {
                        int32 open = csane_tokens_previous(&local, true_first);
                        int32 wrapper_close;
                        if (open < local.range.first
                            || !TOKEN_IS(&tokens->tokens[open], "(")) {
                            break;
                        }
                        wrapper_close = csane_tokens_match(&local, open);
                        if (wrapper_close < 0
                            || wrapper_close
                               != csane_tokens_next(&local, true_last)) {
                            break;
                        }
                        true_first = open;
                        true_last = wrapper_close;
                    }
                    question = csane_tokens_previous(&local, true_first);
                    colon = csane_tokens_next(&local, true_last);
                    if (question < local.range.first
                        || colon >= local.range.end
                        || !TOKEN_IS(&tokens->tokens[question], "?")
                        || !TOKEN_IS(&tokens->tokens[colon], ":")) {
                        break;
                    }
                    zero = csane_tokens_next(&local, colon);
                    if (zero >= local.range.end
                        || !TOKEN_IS(&tokens->tokens[zero], "0")) {
                        break;
                    }
                    after = csane_tokens_next(&local, zero);
                    if (after < local.range.end
                        && !TOKEN_IS(&tokens->tokens[after], ")")
                        && !TOKEN_IS(&tokens->tokens[after], "]")
                        && !TOKEN_IS(&tokens->tokens[after], "}")
                        && !TOKEN_IS(&tokens->tokens[after], ",")
                        && !TOKEN_IS(&tokens->tokens[after], ";")
                        && !TOKEN_IS(&tokens->tokens[after], ":")) {
                        break;
                    }
                    argument = csane_tokens_unwrap(&local, args[0]);
                    right = csane_tokens_previous(&local, question);
                    if (right >= local.range.first
                        && TOKEN_IS(&tokens->tokens[right], ")")) {
                        int32 open = csane_tokens_match(&local, right);
                        if (open >= local.range.first) {
                            TokenRange condition_range = {open, question};
                            TokenRange condition =
                                csane_tokens_unwrap(&local, condition_range);
                            same = csane_call_equal_tokens(file, argument,
                                                           condition);
                        }
                        if (same) {
                            before_condition = csane_tokens_previous(&local,
                                                                     open);
                        }
                    }
                    if (!same) {
                        left = csane_tokens_previous(&local, argument.end);
                        while (left >= argument.first
                               && right >= local.range.first
                               && csane_calls_equal_token(tokens, left,
                                                          right)) {
                            left = csane_tokens_previous(&local, left);
                            before_condition = csane_tokens_previous(&local,
                                                                     right);
                            right = before_condition;
                        }
                        same = left < argument.first;
                    }
                    if (!same) {
                        break;
                    }
                    boundary = before_condition < local.range.first;
                    if (!boundary) {
                        Token *token_before = &tokens->tokens[before_condition];
                        boundary = TOKEN_IS(token_before, "=")
                                   || TOKEN_IS(token_before, "+=")
                                   || TOKEN_IS(token_before, "-=")
                                   || TOKEN_IS(token_before, "*=")
                                   || TOKEN_IS(token_before, "/=")
                                   || TOKEN_IS(token_before, "%=")
                                   || TOKEN_IS(token_before, "<<=")
                                   || TOKEN_IS(token_before, ">>=")
                                   || TOKEN_IS(token_before, "&=")
                                   || TOKEN_IS(token_before, "^=")
                                   || TOKEN_IS(token_before, "|=")
                                   || TOKEN_IS(token_before, "(")
                                   || TOKEN_IS(token_before, "[")
                                   || TOKEN_IS(token_before, "{")
                                   || TOKEN_IS(token_before, ",")
                                   || TOKEN_IS(token_before, ";")
                                   || TOKEN_IS(token_before, "?")
                                   || TOKEN_IS(token_before, ":")
                                   || TOKEN_IS(token_before, "return");
                    }
                    if (boundary) {
                        csane_rule_issue(file, tokens->tokens[name].offset,
                                         SL("STYLE-OPT-STRLEN32"),
                                         "use opt_strlen32 for nullable "
                                         "strings");
                    }
                } while (false);
            }
        }
        do {
            CsaneFile *in_file = file;
            CsaneTokenView *in_view = &local;
            int32 in_open = call_i;

            TokenRange args[2];
            int32 count;

            if (!TOKEN_IS(&in_file->tokens->tokens[name], "free2")) {
                break;
            }
            count = csane_tokens_arguments(in_view, in_open,
                                           args, LENGTH(args));
            if (count != 2) {
                break;
            }
            args[0] = csane_tokens_unwrap(in_view, args[0]);
            if (!csane_call_free2_strlen_size(in_file, in_view,
                                              args[0], args[1])) {
                break;
            }
            csane_rule_issue(in_file, in_file->tokens->tokens[name].offset,
                             SL("STYLE-FREE2-STRLEN"),
                             "use opt_strlen32(pointer) in the free2 size "
                             "argument");
        } while (false);
        if (TOKEN_IS(&tokens->tokens[name], "memset64")) {
            TokenRange args[3];
            TokenRange value;
            int32 zero;

            if (csane_tokens_arguments(&local, call_i, args, LENGTH(args))
                == LENGTH(args)) {
                args[0] = csane_tokens_unwrap(&local, args[0]);
                value = csane_tokens_unwrap(&local, args[1]);
                zero = csane_call_next(file, value, value.first - 1);
                if (zero < value.end && TOKEN_IS(&tokens->tokens[zero], "0")
                    && csane_call_next(file, value, zero) >= value.end
                    && csane_call_array_zero_size(file, &local,
                                                  args[0], args[2])
                    && !csane_call_in_array_zero_macro(file, name)) {
                    csane_rule_issue(file, tokens->tokens[name].offset,
                                     SL("STYLE-ARRAY-ZERO"),
                                     "use ARRAY_ZERO(array) instead of "
                                     "memset64 to zero a generic array");
                }
            }
        }
        macro = file->preprocessor->token_roles != NULL
                && file->preprocessor->token_roles[call_i]
                   == C_PP_TOKEN_MACRO_REPLACEMENT;
        do {
            bool _i6_result;
            int32 _i9_open = call_i;

            Tokenization *call_tokens = file->tokens;
            TokenRange content = {_i9_open + 1, close};
            CsaneTokenView nested_view;
            int32 first;
            int32 from;
            int32 to;
            bool newline = false;
            bool plain = true;
            int32 format = -1;
            int32 anchor;
            int32 cursor;
            int32 previous = -1;
            bool misaligned = false;
            bool macro_parameters;
            bool clamp = TOKEN_IS(&call_tokens->tokens[name], "CLAMP");
            int32 clamp_upper = -1;

            if (!csane_tokens_view(&nested_view, call_tokens, content)
                || !csane_tokens_balanced(&nested_view)) {
                goto _i9_done;
            }
            first = csane_call_next(file, content, _i9_open);
            if (first >= close) {
                goto _i9_done;
            }
            from = call_tokens->tokens[_i9_open].offset;
            from += call_tokens->tokens[_i9_open].len;
            to = call_tokens->tokens[first].offset;
            for (int32 j = from; j < to; j += 1) {
                char c = call_tokens->text[j];
                if (c == '\n') {
                    newline = true;
                } else if (c != '\r' && c != ' ' && c != '\t'
                           && (!macro || c != '\\')) {
                    plain = false;
                    break;
                }
            }
            if (newline && plain && macro) {
                if (!csane_call_may_break_first(file, local.range, name)
                    && !csane_call_macro_declarator(file, local.range, name)) {
                    csane_rule_issue(file, call_tokens->tokens[_i9_open].offset,
                                     SL("FMT-CALL-FIRST-MACRO"),
                                     "call breaks before the first argument");
                }
            } else if (newline && plain) {
                struct StrFlex16 *rule;
                bool top_macro;
                bool _i8_result;
                do {
                    CsaneTopLevels *top = file->toplevel;

                    if (top == NULL) {
                        _i8_result = false;
                        goto _i8_done;
                    }
                    for (int32 i = 0; i < ARRAY_LEN(top->items); i += 1) {
                        CsaneTopItem *item = &top->items[i];
                        if (item->kind == CSANE_TOP_MACRO_INVOCATION
                            && item->name_token == name) {
                            _i8_result = true;
                            goto _i8_done;
                        }
                    }
                    _i8_result = false;
                    goto _i8_done;
                    _i8_done: ;
                } while (false);
                top_macro = _i8_result;
                rule = top_macro ? SFLIT16("FMT-CALL-FIRST-TOPLEVEL")
                                 : SFLIT16("FMT-CALL-FIRST");

                if (!top_macro
                    || !csane_policy_macro_allowed(file->policy,
                                                   file->path, file->path_len,
                                                   rule->data, rule->len,
                                                   &tokens->tokens[name])) {
                    csane_rule_issue(file, call_tokens->tokens[_i9_open].offset,
                                     rule->data, rule->len,
                                     "call breaks before the first argument");
                }
            }
            do {
                TokenRange names;
                Tokenization *macro_tokens = file->tokens;
                int32 parameters = -1;
                int32 definition;
                int32 nested_region;
                CsaneRegions *regions = file->regions;
                int32 _i6_open;
                if (!macro) {
                    _i6_result = false;
                    break;
                }
                _i6_open = _i9_open;

                nested_region = csane_regions_at_token(regions, _i6_open);
                definition = csane_regions_enclosing(regions, nested_region,
                                                     CSANE_REGION_MACRO_DEFINE);

                if (definition < 0) {
                    _i6_result = false;
                    goto _i6_done;
                }
                for (int32 child = regions->items[definition].first_child;
                     child >= 0; child =
                         regions->items[child].next_sibling) {
                    if (regions->items[child].kind
                        == CSANE_REGION_MACRO_PARAMETERS) {
                        parameters = child;
                        break;
                    }
                }
                if (parameters < 0) {
                    _i6_result = false;
                    goto _i6_done;
                }
                names = regions->items[parameters].tokens;
                for (int32 i = content.first; i < content.end; i += 1) {
                    Token *candidate = &macro_tokens->tokens[i];
                    if (candidate->kind != TOKEN_IDENT) {
                        continue;
                    }
                    for (int32 j = names.first; j < names.end; j += 1) {
                        Token *nested_name = &macro_tokens->tokens[j];
                        if (nested_name->kind == TOKEN_IDENT
                            && candidate->len == nested_name->len
                            && !memcmp64(candidate->text,
                                         nested_name->text, nested_name->len)) {
                            _i6_result = true;
                            goto _i6_done;
                        }
                    }
                }
                _i6_result = false;
                goto _i6_done;
                _i6_done: ;
            } while (false);
            macro_parameters = macro
                               && _i6_result;
            if (!macro
                || (!csane_call_macro_fragments(file, content)
                    && !macro_parameters)) {
                do {
                    CsaneTokenView *in_view = &nested_view;

                    CsaneCallArgument args[256];
                    int32 count = csane_call_arguments(file, in_view,
                                                       args, 256);

                    if (count < 3) {
                        break;
                    }
                    for (int32 i = 0; i < count; i += 1) {
                        if (args[i].format) {
                            csane_call_sp_format(file, in_view, args, count, i);
                            break;
                        }
                    }
                } while (false);
            }
            if (!csane_calls_line_break(file, _i9_open, close)) {
                goto _i9_done;
            }
            /* Contextual comparisons are sound for self-contained replacements.
              * Names of macros or parameters can change their argument
              * structure. */
            do {
                int32 string_count = 0;
                int32 second_string = -1;
                int32 first_string = -1;
                int32 fmt_i = -1;
                Tokenization *ftokens = file->tokens;
                int32 count;
                CsaneCallArgument args[256];
                CsaneTokenView *_i7_view = &nested_view;
                if (macro
                    && (csane_call_macro_fragments(file, content)
                        || macro_parameters)) {
                    break;
                }

                /* Calls with an unusually large number of arguments are
                 * still examined
                  * by the basic layout checks; no contextual conclusion is
                  * inferred. */
                count = csane_call_arguments(file, _i7_view, args, 256);

                if (count < 1) {
                    goto _i7_done;
                }
                for (int32 i = 0; i < count; i += 1) {
                    if (args[i].format) {
                        fmt_i = i;
                        break;
                    }
                }
                if (fmt_i >= 0) {
                    int32 line =
                        csane_calls_location(file,
                                             args[fmt_i].last).line;
                    bool on_line = false;
                    bool off_line = false;
                    Token *callee = &ftokens->tokens[name];
                    int32 first_line =
                        csane_calls_location(file, args[fmt_i].first).line;
                    if (BEGINS_WITH(callee->text, callee->len, "fmt_")
                        && count - fmt_i - 1 >= 3
                        && line - first_line >= 2) {
                        csane_rule_issue(file, callee->offset,
                                         SL("FMT-FORMAT-SPLIT"),
                                         "split long format strings with "
                                         "three or more arguments into "
                                         "separate calls");
                    }
                    for (int32 i = fmt_i + 1; i < count; i += 1) {
                        if (csane_calls_location(file, args[i].first).line
                            == line) {
                            on_line = true;
                        } else {
                            off_line = true;
                        }
                    }
                    if (on_line && off_line) {
                        int32 format_offset =
                            ftokens->tokens[args[fmt_i].first]
                                              .offset;
                        csane_rule_issue(file, format_offset,
                                         SL("FMT-FORMAT-LINE"),
                                         "format-string line must contain all "
                                         "format arguments or none");
                    }
                    csane_calls_check_format_wrap(file, _i7_view, args,
                                                  count, fmt_i, on_line);
                }
                if (clamp && count == 3) {
                    if (!csane_calls_line_break(file, args[0].last,
                                                args[1].first)) {
                        clamp_upper = args[2].first;
                    }
                    if (!macro) {
                        csane_calls_check_clamp(file, name, close, args);
                    }
                    break;
                }
                if (count == 3
                    && TOKEN_IS(&ftokens->tokens[name], "ASSERT_CLOSE")) {
                    csane_calls_check_assert_close(file, name, close, args);
                    break;
                }
                csane_calls_check_related(file, _i7_view, args, count, false);
                if (count < 3) {
                    goto _i7_done;
                }
                /* When exactly two adjacent arguments are string literals,
                 * keep them
                  * together or put each on a line without any other
                  * argument. */
                for (int32 i = 0; i < count; i += 1) {
                    int32 first_arg = args[i].first;

                    if (first_arg != args[i].last
                        || !csane_call_string(&ftokens->tokens[first_arg])) {
                        continue;
                    }
                    string_count += 1;
                    if (string_count == 1) {
                        first_string = i;
                    } else if (string_count == 2) {
                        second_string = i;
                    }
                }
                csane_calls_check_string_pair(file, args, count, string_count,
                                              first_string, second_string);
                _i7_done: ;
            } while (false);
            anchor = first;
            cursor = content.first;
            while (cursor < close) {
                int32 comma = csane_tokens_top_level(&nested_view, cursor,
                                                     SL(","));
                int32 end;
                TokenRange argument;
                int32 current;
                if (comma < 0) {
                    goto _i9_done;
                }
                if (comma < close) {
                    end = comma;
                } else {
                    end = close;
                }
                argument = (TokenRange){cursor, end};
                current = csane_call_next(file, argument, cursor - 1);
                if (current < end) {
                    if (format < 0 && csane_call_format(file, argument)) {
                        format = current;
                        anchor = current;
                    }
                    csane_call_literals(file, argument);
                    if (previous >= 0 && current != clamp_upper
                        && csane_calls_line_break(file, previous, current)
                        && csane_calls_location(file, current).column
                           != csane_calls_location(file, anchor).column) {
                        misaligned = true;
                    }
                    previous = csane_call_previous(file, argument,
                                                   argument.end);
                }
                if (comma >= close) {
                    break;
                }
                cursor = comma + 1;
            }
            /* Parameters in macro replacements can be expanded into arbitrary
             * argument layouts. Continuation-line indentation is not a reliable
             * alignment anchor for those calls. */
            if (misaligned && !macro_parameters) {
                /* The legacy rule emits one issue per call. */
                cursor = content.first;
                previous = -1;
                if (format >= 0) {
                    anchor = format;
                } else {
                    anchor = first;
                }
                while (cursor < close) {
                    int32 comma = csane_tokens_top_level(&nested_view, cursor,
                                                         SL(","));
                    int32 end;
                    TokenRange argument;
                    int32 current;
                    if (comma < close) {
                        end = comma;
                    } else {
                        end = close;
                    }
                    argument = (TokenRange){cursor, end};
                    current = csane_call_next(file, argument, cursor - 1);
                    if (current < end) {
                        if (previous >= 0 && current != clamp_upper
                            && csane_calls_line_break(file, previous, current)
                            && csane_calls_location(file, current).column
                               != csane_calls_location(file, anchor).column) {
                            Token *current_token =
                                &call_tokens->tokens[current];
                            csane_rule_issue(file, current_token->offset,
                                             SL("FMT-ARG-ALIGN"),
                                             "call argument is not aligned "
                                             "with its alignment anchor");
                            break;
                        }
                        previous = csane_call_previous(file, argument,
                                                       argument.end);
                    }
                    if (comma >= close) {
                        break;
                    }
                    cursor = comma + 1;
                }
            }
            _i9_done: ;
        } while (false);
    }
}

#endif /* CSANECHECK_CALLS_C */
