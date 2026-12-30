// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSANECHECK_DECLARATIONS_C)
#define CSANECHECK_DECLARATIONS_C

#include "cbase.h"
#include "csck.h"
#include "csck_tokens.h"

static StrFlex16 *csane_decl_qualifiers[] = {
    SFLIT16("static"), SFLIT16("extern"), SFLIT16("auto"), SFLIT16("register"),
    SFLIT16("const"), SFLIT16("volatile"), SFLIT16("restrict"),
    SFLIT16("inline"),
    SFLIT16("_Atomic"), SFLIT16("_Thread_local"),
};

static StrFlex16 *csane_decl_statements[] = {
    SFLIT16("return"), SFLIT16("if"), SFLIT16("for"), SFLIT16("while"),
    SFLIT16("switch"), SFLIT16("do"), SFLIT16("else"), SFLIT16("case"),
    SFLIT16("default"), SFLIT16("goto"), SFLIT16("break"), SFLIT16("continue"),
};

static StrFlex16 *csane_decl_storage_words[] = {
    SFLIT16("typedef"), SFLIT16("static"), SFLIT16("extern"), SFLIT16("auto"),
    SFLIT16("register"), SFLIT16("inline"), SFLIT16("_Thread_local"),
};

static StrFlex16 *csane_decl_stdint_words[] = {
    SFLIT16("int8_t"), SFLIT16("uint8_t"), SFLIT16("int16_t"),
    SFLIT16("uint16_t"), SFLIT16("int32_t"), SFLIT16("uint32_t"),
    SFLIT16("int64_t"), SFLIT16("uint64_t"),
};

static StrFlex16 *csane_decl_cbase_types[] = {
    SFLIT16("schar"), SFLIT16("uchar"), SFLIT16("ushort"), SFLIT16("uint"),
    SFLIT16("ulong"), SFLIT16("ullong"), SFLIT16("llong"), SFLIT16("bool32"),
    SFLIT16("intptr"), SFLIT16("uintptr"),
};

/* A deliberately local declaration view: no typedef table or AST is needed. */
static int32
csane_decl_next(CsaneFile *file, TokenRange range, int32 after) {
    int32 i = token_range_next_significant(file->tokens, range, after);
    while (i >= 0 && i < range.end) {
        int32 region = csane_regions_at_token(file->regions, i);
        if (region >= 0
            && file->regions->items[region].kind == CSANE_REGION_CODE) {
            break;
        }
        i = token_range_next_significant(file->tokens, range, i);
    }
    return i;
}

static bool
csane_decl_is(CsaneFile *file, int32 token_idx, char *name, int32 name_len) {
    return token_idx >= 0 && token_idx < ARRAY_LEN(file->tokens->tokens)
           && TOKEN_IS(&file->tokens->tokens[token_idx], name, name_len);
}

static bool
csane_decl_type_start(CsaneFile *file, TokenRange range) {
    int32 first;
    int32 type;
    int32 second;
    int32 j;
    int32 count = LENGTH(csane_decl_statements);

    first = csane_decl_next(file, range, range.first - 1);
    if (first >= range.end || csane_decl_is(file, first, SL("typedef"))) {
        return false;
    }

    for (j = 0; j < count; j += 1) {
        StrFlex16 *word = csane_decl_statements[j];
        if (csane_decl_is(file, first, word->data, word->len)) {
            return false;
        }
    }
    type = first;
    while (true) {
        bool _i25_predicate = type < range.end;
        if (_i25_predicate) {
            bool _i25_result;
            do {
                int32 _i25_token_idx = type;

                int32 nested_count = LENGTH(csane_decl_qualifiers);
                for (int32 nested_j =
                    0; nested_j < nested_count; nested_j += 1) {
                    StrFlex16 *word = csane_decl_qualifiers[nested_j];
                    if (csane_decl_is(file, _i25_token_idx, word->data,
                                      word->len)) {
                        _i25_result = true;
                        goto _i25_done;
                    }
                }
                _i25_result = false;
                goto _i25_done;
                _i25_done: ;
            } while (false);
            _i25_predicate = _i25_result;
        }
        if (!_i25_predicate) {
            break;
        }
        type = csane_decl_next(file, range, type);
    }
    if (type >= range.end) {
        return false;
    }

    if (csane_decl_is(file, type, SL("struct"))
        || csane_decl_is(file, type, SL("union"))
        || csane_decl_is(file, type, SL("enum"))) {
        type = csane_decl_next(file, range, type);
        if (type >= range.end) {
            return false;
        }
    }
    if (file->tokens->tokens[type].kind != TOKEN_IDENT) {
        return false;
    }

    second = csane_decl_next(file, range, type);
    /* A declaration must have at least a plausible declarator. The
     * second name also admits lowercase system typedefs locally. */
    if (second >= range.end) {
        return false;
    }
    if (file->tokens->tokens[second].kind == TOKEN_IDENT
        || csane_decl_is(file, second, SL("*"))) {
        return true;
    }
    if (csane_decl_is(file, second, SL("("))) {
        int32 inside = csane_decl_next(file, range, second);
        return inside < range.end
                   && csane_decl_is(file, inside, SL("*"));
    }
    return false;
}

static int32
csane_decl_comma(CsaneFile *file, TokenRange range) {
    CsaneTokenView view;
    if (!csane_tokens_view(&view, file->tokens, range)) {
        return -1;
    }
    return csane_tokens_top_level(&view, range.first, SL(","));
}

static int32
csane_decl_function_open(CsaneFile *file, TokenRange range) {
    int32 i;

    i = csane_decl_next(file, range, range.first - 1);
    for (; i < range.end; i = csane_decl_next(file, range, i)) {
        TokenRange before;
        int32 previous;
        CsaneTokenView prefix;
        CsaneTokenView view;
        int32 close;
        int32 next;

        if (!csane_decl_is(file, i, SL("("))) {
            continue;
        }
        before = (TokenRange){range.first, i};
        previous = token_range_last_significant(file->tokens, before);
        if (previous < range.first
            || file->tokens->tokens[previous].kind != TOKEN_IDENT) {
            continue;
        }
        /* An initializer's call is not a function declarator. */
        if (!csane_tokens_view(&prefix, file->tokens, before)
            || csane_tokens_top_level(&prefix, before.first - 1,
                                      SL("=")) != before.end) {
            continue;
        }
        if (!csane_tokens_view(&view, file->tokens, range)) {
            return -1;
        }

        close = csane_tokens_match(&view, i);
        if (close < 0) {
            continue;
        }
        next = csane_decl_next(file, range, close);
        if (next >= range.end || csane_decl_is(file, next, SL(";"))
            || csane_decl_is(file, next, SL("{"))) {
            return i;
        }
    }
    return -1;
}

static bool
csane_decl_word(CsaneFile *file, int32 token, char *word, int32 word_len) {
    return token >= 0 && token < ARRAY_LEN(file->tokens->tokens)
           && file->tokens->tokens[token].kind == TOKEN_IDENT
           && TOKEN_IS(&file->tokens->tokens[token], word, word_len);
}

static bool
csane_decl_storage(CsaneFile *file, int32 token) {
    int32 i;
    int32 count = LENGTH(csane_decl_storage_words);

    for (i = 0; i < count; i += 1) {
        StrFlex16 *word = csane_decl_storage_words[i];
        if (csane_decl_word(file, token, word->data, word->len)) {
            return true;
        }
    }
    return false;
}

static bool
csane_decl_cv_qualifier(CsaneFile *file, int32 token) {
    return csane_decl_word(file, token, SL("const"))
           || csane_decl_word(file, token, SL("volatile"))
           || csane_decl_word(file, token, SL("restrict"))
           || csane_decl_word(file, token, SL("_Atomic"));
}

static bool
csane_decl_aggregate(CsaneFile *file, int32 token) {
    return csane_decl_word(file, token, SL("struct"))
           || csane_decl_word(file, token, SL("union"))
           || csane_decl_word(file, token, SL("enum"));
}

static bool csane_decl_stdint_type(CsaneFile *, int32);

static bool
csane_decl_known_type(CsaneFile *file, int32 token) {
    if (token < 0 || token >= ARRAY_LEN(file->tokens->tokens)) {
        return false;
    }

    for (int32 i = 0; i < LENGTH(csane_decl_cbase_types); i += 1) {
        StrFlex16 *type = csane_decl_cbase_types[i];
        if (csane_decl_word(file, token, type->data, type->len)) {
            return true;
        }
    }
    /* FILE is declared by stdio.h, outside this file's typedef hints.
     * Its uppercase spelling otherwise looks like a macro name, so a
     * declaration such as FILE *save; would be mistaken for arithmetic. */
    return csane_decl_word(file, token, SL("FILE"))
           || csane_decl_stdint_type(file, token)
           || csane_type_name(&file->tokens->tokens[token])
           || csane_type_hints_typedef(file->type_hints,
                                       &file->tokens->tokens[token]);
}

/* A declaration preserves the surrounding block only if it introduces
 * an object in that scope. Typedefs and function prototypes do not count.
 * Do not interpret a multiplication expression as a pointer declaration
 * unless its leading name is a recognized type. */
bool
csane_declarations_variable_statement(CsaneFile *file, CsaneStatement *stmt) {
    TokenRange range = stmt->tokens;
    int32 first = csane_decl_next(file, range, range.first - 1);
    int32 type = first;

    if (first >= range.end || csane_decl_is(file, first, SL("typedef"))) {
        return false;
    }

    while (type < range.end) {
        bool qualifier = false;

        for (int32 i = 0; i < LENGTH(csane_decl_qualifiers); i += 1) {
            StrFlex16 *word = csane_decl_qualifiers[i];
            if (csane_decl_is(file, type, word->data, word->len)) {
                qualifier = true;
                break;
            }
        }
        if (!qualifier) {
            break;
        }
        type = csane_decl_next(file, range, type);
    }
    if (type >= range.end) {
        return false;
    }

    if (!csane_decl_known_type(file, type)
        && !csane_decl_aggregate(file, type)) {
        int32 next = csane_decl_next(file, range, type);

        /* Two adjacent names are a declaration even for project typedefs
         * absent from this file's hints. An unknown name followed by '*'
         * could instead be multiplication and must not count. */
        if (file->tokens->tokens[type].kind != TOKEN_IDENT
            || next >= range.end
            || file->tokens->tokens[next].kind != TOKEN_IDENT) {
            return false;
        }
    }
    if (csane_decl_type_start(file, range)) {
        int32 comma = csane_decl_comma(file, range);

        return comma < range.end
               || csane_decl_function_open(file, range) < 0;
    }

    /* Inline structure/union/enum definitions can declare an object after
     * their closing brace (including anonymous aggregate types). */
    if (csane_decl_aggregate(file, type)) {
        CsaneTokenView view;

        if (!csane_tokens_view(&view, file->tokens, range)) {
            return false;
        }

        for (int32 i = csane_decl_next(file, range, type);
             i < range.end; i = csane_decl_next(file, range, i)) {
            if (csane_decl_is(file, i, SL("{"))) {
                int32 close = csane_tokens_match(&view, i);
                int32 next = csane_decl_next(file, range, close);

                return close > i && next < range.end
                       && (file->tokens->tokens[next].kind == TOKEN_IDENT
                           || csane_decl_is(file, next, SL("*")));
            }
        }
    }
    return false;
}

/* This is intentionally a shallow declaration classifier. Unknown names are
 * not promoted to types merely because the surrounding text resembles a
 * declaration. */

static bool
csane_decl_stdint_type(CsaneFile *file, int32 token) {
    int32 i;
    int32 count = LENGTH(csane_decl_stdint_words);

    for (i = 0; i < count; i += 1) {
        StrFlex16 *word = csane_decl_stdint_words[i];
        if (csane_decl_word(file, token, word->data, word->len)) {
            return true;
        }
    }
    return false;
}

static bool
csane_decl_long_double(CsaneFile *file, TokenRange range, int32 token) {
    int32 next;

    if (!csane_decl_word(file, token, SL("long"))) {
        return false;
    }

    next = csane_decl_next(file, range, token);
    return next < range.end && csane_decl_word(file, next, SL("double"));
}

/* Check only the leading type-specifier sequence. Initializers, declarator
 * names, casts in initializers, and unknown type spellings are deliberately
 * outside this local decision. */
static void
csane_decl_type_prefix_check(CsaneFile *file, TokenRange range) {
    int32 token;
    int32 modifier = -1;
    bool base = false;

    token = csane_decl_next(file, range, range.first - 1);
    while (token < range.end) {
        Token *part = &file->tokens->tokens[token];
        int32 next;

        if (csane_decl_storage(file, token)
            || csane_decl_cv_qualifier(file, token)) {
            token = csane_decl_next(file, range, token);
            continue;
        }
        if (csane_decl_aggregate(file, token)) {
            next = csane_decl_next(file, range, token);
            if (next < range.end
                && file->tokens->tokens[next].kind == TOKEN_IDENT) {
                token = csane_decl_next(file, range, next);
            } else {
                token = next;
            }
            base = true;
            continue;
        }
        if (base) {
            if (csane_decl_cv_qualifier(file, token)) {
                token = csane_decl_next(file, range, token);
                continue;
            }
            if ((csane_decl_word(file, token, SL("long"))
                 || csane_decl_word(file, token, SL("int")))
                && modifier >= 0) {
                token = csane_decl_next(file, range, token);
                continue;
            }
            break;
        }
        if (csane_decl_word(file, token, SL("signed"))
            || csane_decl_word(file, token, SL("unsigned"))) {
            if (modifier < 0) {
                modifier = token;
            }
            token = csane_decl_next(file, range, token);
            continue;
        }
        if (csane_decl_word(file, token, SL("short"))
            || csane_decl_word(file, token, SL("int"))
            || csane_decl_word(file, token, SL("long"))) {
            if (csane_decl_long_double(file, range, token)) {
                token = csane_decl_next(file, range, token);
                continue;
            }
            base = true;
            modifier = token;
            token = csane_decl_next(file, range, token);
            continue;
        }
        if (csane_decl_stdint_type(file, token)) {
            csane_rule_issue(file, part->offset, SL("TYPE-STDINT-T"),
                             "use cbase fixed-width integer aliases");
            base = true;
            token = csane_decl_next(file, range, token);
            continue;
        }
        if (csane_decl_known_type(file, token)) {
            base = true;
            token = csane_decl_next(file, range, token);
            continue;
        }
        break;
    }
}

static void
csane_decl_typedef_check(CsaneFile *file, TokenRange range) {
    bool _i28_result;
    bool _i28_predicate;
    int32 first;
    int32 type;

    first = csane_decl_next(file, range, range.first - 1);
    if (!csane_decl_word(file, first, SL("typedef"))) {
        return;
    }

    type = csane_decl_next(file, range, first);
    while (type < range.end
           && (csane_decl_storage(file, type)
               || csane_decl_cv_qualifier(file, type))) {
        type = csane_decl_next(file, range, type);
    }
    if (csane_decl_word(file, type, SL("enum"))
        && !(STREQUAL(file->path, file->path_len, "xenums.c")
             || ENDS_WITH(file->path, file->path_len, "/xenums.c"))) {
        csane_rule_issue(file, file->tokens->tokens[type].offset,
                         SL("TYPE-ENUM-TYPEDEF"), "do not typedef enums");
    }
    if (csane_decl_word(file, type, SL("union"))) {
        csane_rule_issue(file, file->tokens->tokens[type].offset,
                         SL("TYPE-UNION-TYPEDEF"), "do not typedef unions");
    }
    do {
        CsaneTokenView view;
        int32 token;

        bool _i27_predicate;
        _i27_predicate = csane_decl_function_open(file, range) >= 0;
        if (!_i27_predicate) {
            bool _i27_result;
            do {
                CsaneTokenView nested_view;
                int32 nested_token;

                if (!csane_tokens_view(&nested_view, file->tokens, range)) {
                    _i27_result = false;
                    goto _i27_done;
                }
                nested_token = csane_tokens_next(&nested_view, range.first - 1);
                while (nested_token >= range.first
                    && nested_token < range.end) {
                    int32 previous;
                    int32 close;
                    int32 after;

                    if (!csane_decl_is(file, nested_token, SL("*"))) {
                        nested_token = csane_tokens_next(&nested_view,
                                                         nested_token);
                        continue;
                    }
                    previous = csane_tokens_previous(&nested_view,
                                                     nested_token);
                    if (!csane_decl_is(file, previous, SL("("))) {
                        nested_token = csane_tokens_next(&nested_view,
                                                         nested_token);
                        continue;
                    }
                    close = csane_tokens_match(&nested_view, previous);
                    if (close < 0) {
                        _i27_result = false;
                        goto _i27_done;
                    }
                    after = csane_tokens_next(&nested_view, close);
                    if (csane_decl_is(file, after, SL("("))) {
                        _i27_result = true;
                        goto _i27_done;
                    }
                    nested_token = csane_tokens_next(&nested_view,
                                                     nested_token);
                }
                _i27_result = false;
                goto _i27_done;
                _i27_done: ;
            } while (false);
            _i27_predicate = _i27_result;
        }
        if (!_i27_predicate) {
            _i27_predicate = !csane_tokens_view(&view, file->tokens, range);
        }
        if (_i27_predicate) {
            _i28_result = false;
            goto _i28_done;
        }
        token = csane_tokens_next(&view, range.first - 1);
        while (token >= range.first && token < range.end) {
            int32 previous;

            if (csane_decl_is(file, token, SL("{"))
                || csane_decl_is(file, token, SL("["))) {
                int32 close = csane_tokens_match(&view, token);

                if (close < 0) {
                    _i28_result = false;
                    goto _i28_done;
                }
                token = csane_tokens_next(&view, close);
                continue;
            }
            if (!csane_decl_is(file, token, SL("*"))) {
                token = csane_tokens_next(&view, token);
                continue;
            }
            previous = csane_tokens_previous(&view, token);
            if (csane_decl_is(file, previous, SL("("))) {
                int32 close = csane_tokens_match(&view, previous);
                int32 after = -1;

                if (close >= 0) {
                    after = csane_tokens_next(&view, close);
                }
                if (close >= 0 && !csane_decl_is(file, after, SL("("))) {
                    _i28_result = true;
                    goto _i28_done;
                }
            }
            if (csane_layout_classify(file, token) == CSANE_LAYOUT_DECLARATOR) {
                _i28_result = true;
                goto _i28_done;
            }
            token = csane_tokens_next(&view, token);
        }
        _i28_result = false;
        goto _i28_done;
        _i28_done: ;
    } while (false);
    _i28_predicate = _i28_result;
    if (_i28_predicate) {
        CsaneTokenView view;
        int32 alias = -1;

        if (csane_tokens_view(&view, file->tokens, range)) {
            int32 end = csane_tokens_previous(&view, range.end);
            alias = csane_tokens_previous(&view, end);
        }
        if (alias < range.first
            || !csane_policy_typedef_allowed(file->policy,
                                             file->path, file->path_len,
                                             SL("TYPE-POINTER-TYPEDEF"),
                                             &file->tokens->tokens[alias])) {
            csane_rule_issue(file, file->tokens->tokens[first].offset,
                             SL("TYPE-POINTER-TYPEDEF"),
                             "do not typedef pointers except "
                             "function pointers");
        }
    }
}

/* A namespace is a nonempty snake_case component. Five components are
 * allowed; a sixth component makes a lowercase variable name too deep. */
static bool
csane_decl_name_deep(Token *token) {
    int32 parts = 1;

    if (token->kind != TOKEN_IDENT || token->len == 0
        || token->text[0] < 'a' || token->text[0] > 'z') {
        return false;
    }

    for (int32 i = 1; i < token->len; i += 1) {
        char c = token->text[i];

        if (c == '_') {
            parts += 1;
        } else if ((c < 'a' || c > 'z') && (c < '0' || c > '9')) {
            return false;
        }
    }
    return parts > 5;
}

/* Inspect declaration heads, never initializers or nested argument lists.
 * A parenthesized pointer declarator is a variable, while error(...) is
 * normally the project's logging macro (or a function declarator). */
static void
csane_decl_variable_names(CsaneFile *file, TokenRange range) {
    CsaneTokenView view;
    int32 first;

    if (!csane_tokens_view(&view, file->tokens, range)) {
        return;
    }

    first = csane_tokens_next(&view, range.first - 1);
    while (first >= range.first && first < range.end) {
        int32 comma = csane_tokens_top_level(&view, first - 1, SL(","));
        TokenRange part = {first, range.end};
        CsaneTokenView declarator;
        int32 equal;
        int32 token;
        int32 parentheses = 0;
        int32 brackets = 0;

        if (comma < 0) {
            break;
        }
        if (comma < range.end) {
            part.end = comma;
        }
        if (!csane_tokens_view(&declarator, file->tokens, part)) {
            break;
        }
        equal = csane_tokens_top_level(&declarator, part.first - 1, SL("="));
        if (equal < 0) {
            break;
        }
        if (equal < part.end) {
            part.end = equal;
            (void)csane_tokens_view(&declarator, file->tokens, part);
        }
        token = csane_tokens_next(&declarator, part.first - 1);
        while (token >= part.first && token < part.end) {
            int32 previous = csane_tokens_previous(&declarator, token);
            int32 next = csane_tokens_next(&declarator, token);

            if (csane_decl_is(file, token, SL("{"))) {
                int32 close = csane_tokens_match(&declarator, token);

                if (close >= 0) {
                    token = csane_tokens_next(&declarator, close);
                    continue;
                }
            }
            if (csane_decl_is(file, token, SL("("))) {
                parentheses += 1;
            } else if (csane_decl_is(file, token, SL(")"))) {
                parentheses -= parentheses > 0;
            } else if (csane_decl_is(file, token, SL("["))) {
                brackets += 1;
            } else if (csane_decl_is(file, token, SL("]"))) {
                brackets -= brackets > 0;
            }
            if (file->tokens->tokens[token].kind == TOKEN_IDENT
                && brackets == 0
                && (parentheses == 0
                    || csane_decl_is(file, previous, SL("*")))
                && !csane_decl_is(file, previous, SL("struct"))
                && !csane_decl_is(file, previous, SL("union"))
                && !csane_decl_is(file, previous, SL("enum"))
                && !csane_decl_is(file, previous, SL("."))
                && !csane_decl_is(file, previous, SL("->"))
                && !csane_decl_is(file, previous, SL(":"))
                && !csane_decl_is(file, next, SL("("))
                && !csane_decl_is(file, next, SL("*"))
                && (next >= part.end
                    || file->tokens->tokens[next].kind != TOKEN_IDENT)) {
                Token *name = &file->tokens->tokens[token];

                if (csane_decl_word(file, token, SL("error"))) {
                    csane_rule_issue(file, name->offset,
                                     SL("STYLE-ERROR-NAME"),
                                     "do not name variables or "
                                     "parameters error");
                }
                if (csane_decl_name_deep(name)) {
                    csane_rule_issue(file, name->offset,
                                     SL("STYLE-VAR-NAME-DEPTH"),
                                     "lowercase variable names must have "
                                     "at most five underscore-separated "
                                     "components");
                }
            }
            token = next;
        }
        if (comma >= range.end) {
            break;
        }
        first = csane_tokens_next(&view, comma);
    }
}

/* Parameter declarators may contain pointer and callback syntax. Only a
 * declarator identifier, never a type tag or array bound, is an argument
 * name. Inspect the original tokens instead of matching raw source text. */

static void
csane_decl_parameter_checks(CsaneFile *file, TokenRange args,
                            bool check_types) {
    CsaneTokenView view;
    int32 first;

    if (!csane_tokens_view(&view, file->tokens, args)) {
        return;
    }

    first = csane_tokens_next(&view, args.first - 1);
    while (first >= args.first && first < args.end) {
        int32 comma = csane_tokens_top_level(&view, first - 1, SL(","));
        TokenRange parameter = {first, args.end};
        if (comma >= first && comma < args.end) {
            parameter.end = comma;
        }
        if (check_types) {
            csane_decl_type_prefix_check(file, parameter);
        }
        csane_decl_variable_names(file, parameter);
        /* A function-pointer parameter can declare its own parameters. */
        do {
            CsaneTokenView nested;
            int32 cursor;

            if (!csane_tokens_view(&nested, file->tokens, parameter)) {
                break;
            }
            cursor = csane_tokens_next(&nested, parameter.first - 1);
            while (cursor >= parameter.first && cursor < parameter.end) {
                int32 pointer;
                int32 close;
                int32 open;
                int32 args_close;

                if (!csane_decl_is(file, cursor, SL("("))) {
                    cursor = csane_tokens_next(&nested, cursor);
                    continue;
                }
                pointer = csane_tokens_next(&nested, cursor);
                close = csane_tokens_match(&nested, cursor);
                if (!csane_decl_is(file, pointer, SL("*"))
                    || close < 0) {
                    cursor = csane_tokens_next(&nested, cursor);
                    continue;
                }
                open = csane_tokens_next(&nested, close);
                args_close = csane_tokens_match(&nested, open);
                if (csane_decl_is(file, open, SL("("))
                    && args_close > open) {
                    csane_decl_parameter_checks(file,
                                                (TokenRange){open + 1,
                                                             args_close},
                                                false);
                }
                cursor = csane_tokens_next(&nested, args_close > open
                                                    ? args_close
                                                    : close);
            }
        } while (false);
        do {
            CsaneFile *in_file = file;

            CsaneTokenView nested_view_2;
            int32 brackets = 0;
            int32 token;

            if (!csane_tokens_view(&nested_view_2, in_file->tokens,
                                   parameter)) {
                break;
            }
            token = csane_tokens_next(&nested_view_2, parameter.first - 1);
            while (token >= parameter.first && token < parameter.end) {
                Token *word = &in_file->tokens->tokens[token];
                int32 previous;
                int32 next;

                if (csane_decl_is(in_file, token, SL("["))) {
                    brackets += 1;
                } else if (csane_decl_is(in_file, token, SL("]"))) {
                    brackets -= brackets > 0;
                }
                if (brackets != 0 || word->kind != TOKEN_IDENT || word->len != 1
                    || (word->text[0] != 'i' && word->text[0] != 'j')) {
                    token = csane_tokens_next(&nested_view_2, token);
                    continue;
                }
                previous = csane_tokens_previous(&nested_view_2, token);
                next = csane_tokens_next(&nested_view_2, token);
                if (previous < parameter.first
                    || (in_file->tokens->tokens[previous].kind != TOKEN_IDENT
                        && !csane_decl_is(in_file, previous, SL("*")))
                    || csane_decl_is(in_file, previous, SL("struct"))
                    || csane_decl_is(in_file, previous, SL("union"))
                    || csane_decl_is(in_file, previous, SL("enum"))
                    || (next < parameter.end
                        && !csane_decl_is(in_file, next, SL(")"))
                        && !csane_decl_is(in_file, next, SL("["))
                        && !csane_decl_is(in_file, next, SL("(")))) {
                    token = csane_tokens_next(&nested_view_2, token);
                    continue;
                }
                csane_rule_issue(in_file, word->offset,
                                 SL("STYLE-PARAM-IJK"),
                                 "i, j and k are forbidden "
                                 "as function parameter "
                                 "names");
                token = csane_tokens_next(&nested_view_2, token);
            }
        } while (false);
        if (comma < first || comma >= args.end) {
            break;
        }
        first = csane_tokens_next(&view, comma);
    }
}

/* Function-pointer declarations also carry formal parameter names, even
 * though their declarator has no direct function-name/parameter pair. */

static bool
csane_decl_has_suffix(Token *name, char *suffix, int32 suffix_len) {
    char *tail;

    if (name->len <= suffix_len) {
        return false;
    }

    tail = name->text + name->len - suffix_len;
    return memcmp64(tail, suffix, suffix_len) == 0;
}

static TokenRange
csane_decl_skip_annotations(CsaneFile *file, TokenRange range) {
    int32 first = csane_decl_next(file, range, range.first - 1);
    while (first < range.end
           && csane_token_name_in(&file->tokens->tokens[first],
                                  &file->policy->function_annotations)) {
        first = csane_decl_next(file, range, first);
    }
    range.first = first;
    return range;
}

static void
csane_decl_signature_check(CsaneFile *file, TokenRange range) {
    CsaneTokenView view;
    int32 open;
    int32 close;
    int32 name;
    int32 token;
    TokenRange result;
    TokenRange args;

    open = csane_decl_function_open(file, range);
    if (open < 0 || !csane_tokens_view(&view, file->tokens, range)) {
        return;
    }

    close = csane_tokens_match(&view, open);
    name = csane_tokens_previous(&view, open);
    if (close < 0 || name < range.first) {
        return;
    }

    result = csane_decl_skip_annotations(file, (TokenRange){range.first, name});
    args = (TokenRange){open + 1, close};
    do {
        Token *function = &file->tokens->tokens[name];
        int32 underscores = 0;

        if (function->kind != TOKEN_IDENT) {
            break;
        }
        for (int32 i = 0; i < function->len; i += 1) {
            if (function->text[i] == '_') {
                underscores += 1;
            }
        }
        if (underscores >= 8) {
            csane_rule_issue(file, function->offset,
                             SL("STYLE-FUNC-NAME-DEPTH"),
                             "function names must have at most eight "
                             "underscore-separated components");
        }
        if (csane_decl_has_suffix(function, SL("_strdup"))
            || csane_decl_has_suffix(function, SL("_string_dup"))
            || csane_decl_has_suffix(function, SL("_string_copy"))
            || csane_decl_has_suffix(function, SL("_string_equal"))
            || csane_decl_has_suffix(function, SL("_string_destroy"))
            || csane_decl_has_suffix(function, SL("_string_free"))) {
            csane_rule_issue(file, function->offset,
                             SL("STYLE-STRING-HELPER"),
                             "do not create adhoc string helpers; use "
                             "String API, memcpy64, xstrdup, or xstrndup");
        }
    } while (false);
    if (!csane_decl_word(file, name, SL("main"))) {
        csane_decl_type_prefix_check(file, result);
    }
    csane_decl_parameter_checks(file, args,
                                !csane_decl_word(file, name, SL("main")));
    {
        CsaneTokenView parameters_view;
        CsaneCallArgument parameters[256];
        int32 count;

        if (csane_tokens_view(&parameters_view, file->tokens, args)) {
            count = csane_call_arguments(file, &parameters_view, parameters,
                                         256);

            if (count >= 2) {
                csane_calls_check_related(file, &parameters_view, parameters,
                                          count, true);
            }
        }
    }
    token = csane_tokens_next(&view, range.first - 1);
    while (token >= range.first && token < close) {
        if (csane_decl_word(file, token, SL("const"))) {
            if (!csane_policy_rule_allowed(file->policy,
                                           file->path, file->path_len,
                                           SL("TYPE-CONST-SIGNATURE"),
                                           &file->tokens->tokens[name])) {
                csane_rule_issue(file, file->tokens->tokens[token].offset,
                                 SL("TYPE-CONST-SIGNATURE"),
                                 "const qualifiers are forbidden in function "
                                 "signatures");
            }
        }
        token = csane_tokens_next(&view, token);
    }
}

static int32
csane_local_decl_line(CsaneFile *file, int32 token) {
    return tokenization_token_location(file->tokens, token).line;
}

static void
csane_decl_one(CsaneFile *file, TokenRange range, uint8 *lines,
               int32 line_count) {
    int32 first;
    int32 comma;
    int32 line;

    first = csane_decl_next(file, range, range.first - 1);
    if (first >= range.end) {
        return;
    }

    do {
        int32 open;

        bool _i26_predicate;
        bool _i26_result;
        do {
            int32 token = csane_decl_next(file, range, range.first - 1);
            if (token >= range.end) {
                _i26_result = false;
                goto _i26_done;
            }
            if (csane_decl_word(file, token, SL("typedef"))) {
                _i26_result = true;
                goto _i26_done;
            }
            while (token < range.end
                   && (csane_decl_storage(file, token)
                       || csane_decl_cv_qualifier(file, token))) {
                token = csane_decl_next(file, range, token);
            }
            if (token >= range.end) {
                _i26_result = false;
                goto _i26_done;
            }
            if (csane_decl_aggregate(file, token)) {
                _i26_result = true;
                goto _i26_done;
            }
            if (csane_decl_word(file, token, SL("signed"))
                || csane_decl_word(file, token, SL("unsigned"))
                || csane_decl_stdint_type(file, token)) {
                _i26_result = true;
                goto _i26_done;
            }
            if (csane_decl_known_type(file, token)) {
                int32 next = csane_decl_next(file, range, token);
                if (next >= range.end) {
                    _i26_result = false;
                    goto _i26_done;
                }
                if (file->tokens->tokens[next].kind == TOKEN_IDENT
                    || csane_decl_is(file, next, SL("*"))) {
                    _i26_result = true;
                    goto _i26_done;
                }
                if (csane_decl_is(file, next, SL("("))) {
                    int32 inside = csane_decl_next(file, range, next);
                    _i26_result = inside < range.end
                           && csane_decl_is(file, inside, SL("*"));
                    goto _i26_done;
                }
            }
            _i26_result = false;
            goto _i26_done;
            _i26_done: ;
        } while (false);
        _i26_predicate = !_i26_result;
        if (_i26_predicate) {
            break;
        }
        open = csane_decl_function_open(file, range);
        if (open >= 0) {
            csane_decl_signature_check(file, range);
            csane_decl_typedef_check(file, range);
            break;
        }
        csane_decl_type_prefix_check(file, range);
        csane_decl_typedef_check(file, range);
        do {
            CsaneTokenView view;
            int32 token;

            if (!csane_tokens_view(&view, file->tokens, range)) {
                break;
            }
            token = csane_tokens_next(&view, range.first - 1);
            while (token >= range.first && token < range.end) {
                if (csane_decl_is(file, token, SL("{"))) {
                    int32 close = csane_tokens_match(&view, token);

                    if (close > token) {
                        token = csane_tokens_next(&view, close);
                        continue;
                    }
                }
                if (csane_decl_is(file, token, SL("("))) {
                    int32 pointer = csane_tokens_next(&view, token);
                    int32 close = csane_tokens_match(&view, token);

                    if (csane_decl_is(file, pointer, SL("*"))
                        && close > pointer) {
                        int32 args = csane_tokens_next(&view, close);
                        int32 args_close = csane_tokens_match(&view, args);

                        if (csane_decl_is(file, args, SL("("))
                            && args_close > args) {
                            TokenRange callback_args = {args + 1, args_close};

                            csane_decl_parameter_checks(file, callback_args,
                                                        false);
                        }
                    }
                }
                token = csane_tokens_next(&view, token);
            }
        } while (false);
    } while (false);
    if (!csane_decl_type_start(file, range)) {
        return;
    }

    comma = csane_decl_comma(file, range);
    /* Only a direct function declarator with no other declarator is a
     * prototype. A function-pointer variable starts with '(*'. */
    if (comma >= range.end && csane_decl_function_open(file, range) >= 0) {
        return;
    }

    if (!csane_decl_word(file, first, SL("typedef"))) {
        csane_decl_variable_names(file, range);
    }
    line = csane_local_decl_line(file, first);
    if ((line > 0 && line < line_count && lines[line])
        || (comma >= 0 && comma < range.end)) {
        csane_rule_issue(file, file->tokens->tokens[first].offset,
                         SL("AST-DECL-ONE"),
                         "only one variable declaration per line");
    }
    if (line > 0 && line < line_count) {
        lines[line] = 1;
    }
}

/* Inspect each brace-delimited scope without resetting the file-wide
 * declaration-line map. Nested initializers are skipped as balanced
 * expressions rather than interpreted as compound blocks. */
static void
csane_decl_scope(CsaneFile *file, TokenRange range, uint8 *lines,
                 int32 line_count) {
    int32 start;
    int32 i;

    start = csane_decl_next(file, range, range.first - 1);
    for (i = start; i < range.end; i = csane_decl_next(file, range, i)) {
        Token *token = &file->tokens->tokens[i];

        if (TOKEN_IS(token, "for")) {
            int32 open = csane_decl_next(file, range, i);
            if (csane_decl_is(file, open, SL("("))) {
                CsaneTokenView view;

                if (csane_tokens_view(&view, file->tokens, range)) {
                    int32 close = csane_tokens_match(&view, open);
                    if (close >= 0) {
                        TokenRange header;
                        CsaneTokenView inner;
                        int32 begin;
                        int32 semi;

                        header = (TokenRange){open + 1, close};
                        (void)csane_tokens_view(&inner, file->tokens, header);
                        begin = open + 1;
                        semi = csane_tokens_top_level(&inner, begin, SL(";"));
                        if (semi >= 0 && semi < close) {
                            header.end = semi;
                            csane_decl_one(file, header, lines, line_count);
                        }
                        i = close;
                    }
                }
            }
        } else if (csane_decl_is(file, i, SL("("))
                   || csane_decl_is(file, i, SL("["))) {
            CsaneTokenView view;

            if (csane_tokens_view(&view, file->tokens, range)) {
                int32 close = csane_tokens_match(&view, i);
                if (close >= 0) {
                    i = close;
                }
            }
        } else if (csane_decl_is(file, i, SL("{"))) {
            CsaneTokenView view;

            if (csane_tokens_view(&view, file->tokens, range)) {
                int32 close = csane_tokens_match(&view, i);
                if (close >= 0) {
                    TokenRange prefix;
                    bool type_prefix;
                    bool aggregate_type = false;
                    int32 cursor = start;

                    prefix = (TokenRange){start, i};
                    type_prefix = csane_decl_type_start(file, prefix);
                    while (type_prefix && cursor < i) {
                        if (csane_decl_is(file, cursor, SL("struct"))
                            || csane_decl_is(file, cursor, SL("union"))) {
                            aggregate_type = true;
                        }
                        if (csane_decl_is(file, cursor, SL("="))) {
                            aggregate_type = false;
                            break;
                        }
                        cursor = csane_decl_next(file, prefix, cursor);
                    }
                    if (start == i || !type_prefix || aggregate_type) {
                        csane_decl_scope(file, (TokenRange){i + 1, close},
                                         lines, line_count);
                        if (!aggregate_type) {
                            start = csane_decl_next(file, range, close);
                        }
                    }
                    i = close;
                }
            }
        } else if (csane_decl_is(file, i, SL(";"))) {
            csane_decl_one(file, (TokenRange){start, i + 1}, lines,
                           line_count);
            start = csane_decl_next(file, range, i);
        }
    }
}

/* Wrapping depends on the width of the entire physical header line,
 * including qualifiers and return types preceding an inline function name. */

typedef struct CsaneDeclParameter {
    int32 name;
    int32 first;
    int32 *type;
    bool repeated;
} CsaneDeclParameter;

static void
csane_decl_parameter_names(CsaneFile *file, CsaneTopItem *item) {
    TokenRange range = csane_decl_skip_annotations(file, item->tokens);
    Tokenization *tokens = file->tokens;
    CAst ast;
    CDeclParseResult result;
    int32 function = -1;
    CsaneDeclParameter *params = NULL;
    bool *names = NULL;
    CDeclaration *decl;

    if (csane_policy_rule_allowed(file->policy, file->path, file->path_len,
                                  SL("STYLE-DECL-PARAM-NAME"),
                                  &tokens->tokens[item->name_token])) {
        return;
    }

    /* A conditional parameter list cannot be parsed as one declaration. */
    for (int32 i = range.first; i < range.end; i += 1) {
        if (file->preprocessor->token_roles
            && file->preprocessor->token_roles[i] != C_PP_TOKEN_CODE) {
            return;
        }
    }
    if (!c_ast_init(&ast, tokens)) {
        return;
    }

    ast.infer_type_names = true;
    ast.infer_external = true;
    for (int32 i = range.first; i < range.end; i += 1) {
        if (csane_decl_known_type(file, i)
            && c_ast_lookup(&ast, i) == C_NAME_UNKNOWN) {
            c_ast_bind(&ast, i, C_NAME_TYPEDEF);
        }
    }
    result = c_ast_parse_declaration(&ast, range);
    if (result.status != C_DECL_PARSE_OK || result.next_token != range.end) {
        goto done;
    }
    decl = &ast.declarations[result.declaration];
    if (decl->is_typedef || decl->is_function_definition
        || decl->declarator_count != 1) {
        goto done;
    }
    for (int32 i = decl->first_declarator; i >= 0;
         i = ast.declarators[i].inner) {
        CDeclaratorNode *node = &ast.declarators[i];
        if (node->kind == C_DECL_FUNCTION) {
            function = i;
        } else if (node->kind == C_DECL_POINTER || node->kind == C_DECL_ARRAY) {
            function = -1;
        } else if (node->kind == C_DECL_NAME
                   && node->name_token != item->name_token) {
            goto done;
        }
    }
    if (function < 0) {
        goto done;
    }
    /* Remove declarator names, including names inside callback types, from
     * the type comparison. Keep all other tokens, including pointer stars. */
    ARRAY_INIT_COUNT(names, range.end - range.first);
    ARRAY_ZERO(names);
    for (int32 i = 0; i < ARRAY_LEN(ast.declarators); i += 1) {
        CDeclaratorNode *node = &ast.declarators[i];
        if (node->kind == C_DECL_NAME) {
            names[node->name_token - range.first] = true;
        }
    }
    for (int32 i = ast.declarators[function].first_parameter; i >= 0;
         i = ast.declarations[i].next) {
        CDeclaration *param = &ast.declarations[i];
        CsaneDeclParameter current = {
            .name = -1,
            .first = param->tokens.first,
        };

        for (int32 j = param->first_declarator; j >= 0;
             j = ast.declarators[j].inner) {
            if (ast.declarators[j].kind == C_DECL_NAME) {
                current.name = ast.declarators[j].name_token;
                break;
            }
        }
        for (int32 j = param->tokens.first; j < param->tokens.end; j += 1) {
            if (!names[j - range.first]
                && !token_is_trivia(&tokens->tokens[j])) {
                ARRAY_PUSH(current.type, j);
            }
        }
        for (int32 j = 0; j < ARRAY_LEN(params); j += 1) {
            bool equal = ARRAY_LEN(current.type) == ARRAY_LEN(params[j].type);

            for (int32 k = 0; equal && k < ARRAY_LEN(current.type); k += 1) {
                Token *a = &tokens->tokens[current.type[k]];
                Token *b = &tokens->tokens[params[j].type[k]];
                equal = a->kind == b->kind && a->len == b->len
                        && !memcmp64(a->text, b->text, a->len);
            }
            if (equal) {
                params[j].repeated = true;
                current.repeated = true;
            }
        }
        ARRAY_PUSH(params, current);
    }
    for (int32 i = 0; i < ARRAY_LEN(params); i += 1) {
        CsaneDeclParameter *param = &params[i];

        if (param->repeated && param->name < 0) {
            csane_rule_issue(file, tokens->tokens[param->first].offset,
                             SL("STYLE-DECL-PARAM-NAME"),
                             "name parameters of repeated types");
        } else if (!param->repeated && param->name >= 0) {
            Token *name = &tokens->tokens[param->name];
            bool referenced = false;

            /* A name used in a later array bound is not optional. */
            for (int32 j = param->name + 1; j < range.end; j += 1) {
                if (!names[j - range.first]
                    && TOKEN_IS(&tokens->tokens[j], name->text, name->len)) {
                    referenced = true;
                    break;
                }
            }
            if (!referenced) {
                csane_rule_issue(file, name->offset,
                                 SL("STYLE-DECL-PARAM-NAME"),
                                 "omit names of unique parameter types");
            }
        }
    }
done:
    for (int32 i = 0; i < ARRAY_LEN(params); i += 1) {
        ARRAY_FREE(params[i].type);
    }
    ARRAY_FREE(params);
    ARRAY_FREE(names);
    c_ast_free(&ast);
}

static void
csane_decl_header(CsaneFile *file, CsaneTopItem *item) {
    TokenRange range = item->header;
    int32 open;
    CsaneTokenView view;
    int32 close;
    int32 name;
    TokenRange args;
    int32 first;
    int32 previous;
    int32 first_column;
    int32 comma;

    if (!csane_tokens_view(&view, file->tokens, range)) {
        return;
    }

    if (item->kind == CSANE_TOP_FUNCTION_DECLARATION) {
        open = csane_tokens_next(&view, item->name_token);
        if (!csane_decl_is(file, open, SL("("))) {
            return;
        }
    } else {
        open = csane_decl_function_open(file, range);
        if (open < 0) {
            return;
        }
    }
    close = csane_tokens_match(&view, open);
    if (close < 0) {
        return;
    }

    name = csane_tokens_previous(&view, open);
    if (!file->is_ryu && name == item->name_token) {
        bool definition = item->kind == CSANE_TOP_FUNCTION_DEFINITION;
        Tokenization *tokens = file->tokens;
        int32 start = definition ? name
                                 : csane_tokens_next(&view, range.first - 1);
        int32 suffix = csane_tokens_next(&view, close);
        int32 end_token = csane_decl_is(file, suffix, SL(";")) ? suffix : close;
        int32 line = csane_local_decl_line(file, start);
        TokenRange params = {open + 1, close};
        int32 wrap_at;

        /* A generated name such as CAT(...)(...) is not a simple name. */
        if (csane_decl_is(file, suffix, SL("("))) {
            return;
        }

        if (definition) {
            wrap_at = csane_decl_next(file, params, open);
            if (wrap_at == close) {
                wrap_at = -1;
            }
            line = csane_local_decl_line(file, open);
            end_token = item->body.first;
        } else {
            wrap_at = csane_decl_comma(file, params);
        }
        if (wrap_at >= 0 && csane_local_decl_line(file, wrap_at) > line
            && csane_wrap_safe(file, start,
                               definition ? end_token - 1 : end_token, false)) {
            int32 offset = tokens->tokens[start].offset;
            int32 end = tokens->tokens[open].offset + tokens->tokens[open].len;
            int32 column;
            bool fits;

            while (offset > 0 && tokens->text[offset - 1] != '\n') {
                offset -= 1;
            }
            column = csane_wrap_flat_length(tokens->text, offset, end, 0);
            fits = column >= 0;
            if (fits) {
                int32 before = csane_tokens_previous(&view, name);
                if (!definition && csane_decl_is(file, before, SL("*"))
                    && csane_local_decl_line(file, before)
                       < csane_local_decl_line(file, name)) {
                    column -= 1;
                }
                if (csane_local_decl_line(file, name)
                    < csane_local_decl_line(file, open)) {
                    column -= 1;
                }
            }
            /* Every parameter must fit at the proposed alignment, including
             * its comma or the closing parenthesis and header terminator. */
            while (fits) {
                int32 next = csane_decl_comma(file, params);
                int32 begin = csane_decl_next(file, params, params.first - 1);
                int32 last = next < close ? next : end_token;
                int32 param_start;
                int32 param_end;
                int32 width;

                if (next < 0) {
                    fits = false;
                    break;
                }
                if (begin >= close) {
                    begin = close;
                }
                param_start = tokens->tokens[begin].offset;
                param_end = tokens->tokens[last].offset
                            + tokens->tokens[last].len;
                width = csane_wrap_flat_length(tokens->text,
                                               param_start, param_end,
                                               file->column_limit);
                fits = width >= 0 && (file->column_limit <= 0
                                      || column + width <= file->column_limit);
                if (next >= close) {
                    break;
                }
                params.first = next + 1;
            }
            if (fits && definition) {
                csane_rule_issue(file, tokens->tokens[name].offset,
                                 SL("FMT-FUNC-DEF-FIRST"),
                                 "keep the first parameter on opening line");
                return;
            }
            if (fits) {
                csane_rule_issue(file, tokens->tokens[name].offset,
                                 SL("FMT-FUNC-DECL-FIRST"),
                                 "keep the declaration prefix and first "
                                 "parameter on the same line");
                return;
            }
        }
    }
    do {
        CsaneFile *in_file = file;

        CsaneTokenView full;
        int32 nested_first;
        int32 suffix;
        int32 start;
        int32 end;
        int32 width;

        if (name < range.first
            || csane_local_decl_line(in_file, name)
               >= csane_local_decl_line(in_file, close)) {
            break;
        }
        nested_first = name;
        while (nested_first > range.first
               && csane_local_decl_line(in_file, nested_first - 1)
                  == csane_local_decl_line(in_file, name)) {
            nested_first -= 1;
        }
        if (!csane_wrap_safe(in_file, nested_first, close, false)) {
            break;
        }
        full = csane_tokens_full(in_file->tokens);
        suffix = csane_tokens_next(&full, close);
        if (suffix >= ARRAY_LEN(in_file->tokens->tokens)
            || (!csane_decl_is(in_file, suffix, SL(";"))
                && !csane_decl_is(in_file, suffix, SL("{")))) {
            break;
        }
        start = in_file->tokens->tokens[nested_first].offset;
        while (start > 0 && in_file->tokens->text[start - 1] != '\n') {
            start -= 1;
        }
        end = in_file->tokens->tokens[suffix].offset
              + in_file->tokens->tokens[suffix].len;
        width = csane_wrap_flat_length(in_file->tokens->text, start, end,
                                       in_file->column_limit);
        if (width >= 0 && (in_file->column_limit <= 0
                           || width <= in_file->column_limit)) {
            csane_rule_issue(in_file, in_file->tokens->tokens[name].offset,
                             SL("FMT-FUNC-WRAP"),
                             "function header fits on one line but its "
                             "parameters are split across multiple lines");
        }
    } while (false);
    args = (TokenRange){open + 1, close};
    first = csane_decl_next(file, args, args.first - 1);
    previous = first;
    if (first >= args.end) {
        return;
    }

    first_column = tokenization_token_location(file->tokens, first).column;
    comma = csane_decl_comma(file, args);
    while (comma >= 0 && comma < args.end) {
        int32 current = csane_decl_next(file, args, comma);
        if (current >= args.end) {
            break;
        }
        if (csane_local_decl_line(file, current)
            > csane_local_decl_line(file, previous)
            && tokenization_token_location(file->tokens, current).column
               != first_column) {
            csane_rule_issue(file, file->tokens->tokens[current].offset,
                             SL("FMT-FUNC-ALIGN"),
                             "function header parameter is not aligned "
                             "with first parameter");
            break;
        }
        previous = current;
        args.first = current;
        comma = csane_decl_comma(file, args);
    }
}

/* Match the leading parameters against a break-params pattern. Returns the
 * first token after its '|', or -1 if the parameters do not match. */
static int32
csane_decl_break_match(CsaneFile *file, Tokenization *pattern,
                       TokenRange params, bool prototype) {
    int32 count = ARRAY_LEN(pattern->tokens);
    int32 param = csane_decl_next(file, params, params.first - 1);
    int32 found = -1;
    int32 i = tokenization_next_significant(pattern, -1);

    while (i < count) {
        Token *expected = &pattern->tokens[i];
        int32 next = tokenization_next_significant(pattern, i);
        bool ended = param >= params.end || csane_decl_is(file, param, SL(","));

        if (TOKEN_IS(expected, "|")) {
            found = param;
            i = next;
            continue;
        }

        if (ended && prototype && !TOKEN_IS(expected, ",")
            && !TOKEN_IS(expected, "*")
            && !c_token_is_type_qualifier(expected)
            && (next >= count || TOKEN_IS(&pattern->tokens[next], ","))) {
            /* Prototypes may omit the parameter name. */
            i = next;
            continue;
        }
        if (param >= params.end) {
            return -1;
        }

        if (prototype && !TOKEN_IS(expected, "struct")
            && csane_decl_is(file, param, SL("struct"))) {
            /* Callback types may precede the typedef of a struct. */
            param = csane_decl_next(file, params, param);
        }
        if (TOKEN_IS(expected, "?")) {
            if (file->tokens->tokens[param].kind != TOKEN_IDENT) {
                return -1;
            }
        } else if (!csane_decl_is(file, param, expected->text, expected->len)) {
            return -1;
        }
        param = csane_decl_next(file, params, param);
        i = next;
    }
    if (param < params.end && !csane_decl_is(file, param, SL(","))) {
        return -1;
    }
    return found;
}

/* Find the parameters of a function, prototype or function type. */
static bool
csane_decl_params(CsaneFile *file, CsaneTopItem *item,
                  CsaneTokenView *view, TokenRange *params) {
    int32 open;

    if (item->kind == CSANE_TOP_TYPE_DECLARATION) {
        open = csane_decl_function_open(file, item->tokens);
        return open >= 0 && csane_tokens_view(view, file->tokens, item->tokens)
               && csane_tokens_group(view, open, params, NULL);
    }

    if (!csane_tokens_view(view, file->tokens, item->header)) {
        return false;
    }

    open = csane_tokens_next(view, item->name_token);
    return csane_decl_is(file, open, SL("("))
           && csane_tokens_group(view, open, params, NULL);
}

/* Project-specific grouping: when the parameters need more than one line, the
 * first break must be where the first matching break-params rule says. */
static void
csane_decl_param_break(CsaneFile *file, CsaneTopItem *item) {
    Tokenization *tokens = file->tokens;
    CsaneTokenView view;
    TokenRange params;
    CsaneParamBreak *rule = NULL;
    int32 first;
    int32 last;
    int32 target = -1;
    int32 comma;
    int32 line;
    int32 start;
    int32 end;
    int32 width;

    if (!csane_decl_params(file, item, &view, &params)) {
        return;
    }

    for (int32 i = 0; i < ARRAY_LEN(file->policy->param_breaks); i += 1) {
        rule = &file->policy->param_breaks[i];
        target = csane_decl_break_match(file, &rule->pattern, params,
                                        item->kind
                                        != CSANE_TOP_FUNCTION_DEFINITION);
        if (target >= 0) {
            break;
        }
    }
    if (target < 0) {
        return;
    }

    first = csane_decl_next(file, params, params.first - 1);
    last = csane_tokens_previous(&view, params.end);
    comma = csane_tokens_previous(&view, target);
    line = csane_local_decl_line(file, first);
    if (csane_local_decl_line(file, last) == line
        || !csane_wrap_safe(file, first, target, false)) {
        return;
    }

    if (csane_local_decl_line(file, comma) == line
        && csane_local_decl_line(file, target) > line) {
        return;
    }

    /* An earlier break is needed if the leading parameters do not fit. */
    start = tokens->tokens[first].offset
            - tokenization_token_location(tokens, first).column;
    end = tokens->tokens[comma].offset + tokens->tokens[comma].len;
    width = csane_wrap_flat_length(tokens->text, start, end,
                                   file->column_limit);
    if (width < 0 || (file->column_limit > 0 && width > file->column_limit)) {
        return;
    }

    csane_rule_issue(file, tokens->tokens[target].offset,
                     SL("FMT-PARAM-BREAK"), rule->message.data);
    return;
}

static bool
csane_decl_name_matches(CsaneFile *file, CsanePatterns *names, int32 name) {
    Token *token = &file->tokens->tokens[name];
    char *text = xstrndup(token->text, token->len);
    bool matched = csane_policy_match(names, text, token->len);

    free2(text, token->len + 1);
    return matched;
}

/* Return the first pair-params group containing the parameter, or -1. */
static int32
csane_decl_pair_group(CsaneFile *file, TokenRange param, int32 *name) {
    for (int32 i = 0; i < ARRAY_LEN(file->policy->param_pairs); i += 1) {
        CsaneParamPair *rule = &file->policy->param_pairs[i];
        Tokenization *pattern = &rule->pattern;
        int32 token = csane_decl_next(file, param, param.first - 1);
        int32 j = tokenization_next_significant(pattern, -1);

        *name = -1;
        while (j < ARRAY_LEN(pattern->tokens) && token < param.end) {
            Token *expected = &pattern->tokens[j];

            if (TOKEN_IS(expected, "?")) {
                if (file->tokens->tokens[token].kind != TOKEN_IDENT) {
                    break;
                }
                *name = token;
            } else if (!csane_decl_is(file, token,
                                      expected->text, expected->len)) {
                break;
            }
            token = csane_decl_next(file, param, token);
            j = tokenization_next_significant(pattern, j);
        }
        if (j < ARRAY_LEN(pattern->tokens) || token < param.end) {
            continue;
        }

        if (csane_decl_name_matches(file, &rule->names, *name)) {
            return i;
        }
    }
    return -1;
}

/* Project-specific grouping: when the parameters need more than one line,
 * each pair-params group is written two per line and never shares a line with
 * another group. A pair that does not fit is written on two lines. A pair-end
 * parameter may also follow a pair on its line, or stay alone. */
static void
csane_decl_param_pairs(CsaneFile *file, CsaneTopItem *item) {
    Tokenization *tokens = file->tokens;
    CsaneTokenView view;
    TokenRange params;
    TokenRange rest;
    int32 first;
    int32 last;
    int32 column;
    int32 previous = -1;
    int32 previous_name = -1;
    int32 previous_group = -1;
    bool pair_open = false; /* The previous parameter starts a pair. */

    if (ARRAY_LEN(file->policy->param_pairs) <= 0
        || !csane_decl_params(file, item, &view, &params)) {
        return;
    }

    first = csane_decl_next(file, params, params.first - 1);
    last = csane_tokens_previous(&view, params.end);
    if (first >= params.end
        || csane_local_decl_line(file, first)
           == csane_local_decl_line(file, last)
        || !csane_wrap_safe(file, first, last, false)) {
        return;
    }

    column = tokenization_token_location(tokens, first).column;
    rest = params;
    while (rest.first < params.end) {
        TokenRange param = {rest.first, csane_decl_comma(file, rest)};
        int32 token;
        int32 name;
        int32 group;
        char *problem = NULL;

        if (!BETWEEN(param.end, 0, params.end)) {
            param.end = params.end;
        }
        token = csane_decl_next(file, param, param.first - 1);
        if (token >= param.end) {
            return;
        }

        group = csane_decl_pair_group(file, param, &name);
        if (group < 0 || previous_group < 0) {
            pair_open = group >= 0;
        } else {
            bool same_line = csane_local_decl_line(file, token)
                             == csane_local_decl_line(file, previous);
            bool together = false;

            if (group == previous_group
                && csane_decl_name_matches(file, &file->policy->pair_ends,
                                           pair_open ? previous_name : name)) {
                together = same_line;
            } else if (group == previous_group && pair_open) {
                int32 end = tokens->tokens[name].offset
                            + tokens->tokens[name].len;
                int32 start = tokens->tokens[previous].offset;
                int32 width = csane_wrap_flat_length(tokens->text, start, end,
                                                     file->column_limit);

                /* The comma, or the end of the header: ");" or ") {". */
                width += column + 1;
                if (param.end >= params.end) {
                    width += 1;
                    if (item->kind == CSANE_TOP_FUNCTION_DEFINITION) {
                        width += 1;
                    }
                }
                together = file->column_limit <= 0
                           || width <= file->column_limit;
            }
            if (together && !same_line) {
                problem = "must be on the same line as";
            } else if (!together && same_line) {
                problem = "must not be on the same line as";
            }
            pair_open = !together;
        }

        if (problem) {
            Token *current = &tokens->tokens[name];
            Token *other = &tokens->tokens[previous_name];
            String message = {0};

            str_printf(&message,
                       "parameter '%.*s' %s '%.*s'",
                       current->len, current->text, problem,
                       other->len, other->text);
            csane_rule_issue(file, tokens->tokens[token].offset,
                             SL("FMT-PARAM-PAIRS"), message.data);
            str_free(&message);
            return;
        }

        previous = token;
        previous_name = name;
        previous_group = group;
        rest.first = param.end + 1;
    }
    return;
}

void
csane_declarations_check(CsaneFile *file) {
    int32 line_count = 2;
    uint8 *lines;
    int32 i;

    if (file->is_ryu || csane_calls_generated(file->path, file->path_len)) {
        return;
    }

    for (i = 0; i < file->tokens->text_len; i += 1) {
        if (file->tokens->text[i] == '\n') {
            line_count += 1;
        }
    }
    lines = malloc2(line_count*SIZEOF(*lines));
    memset64(lines, 0, line_count*SIZEOF(*lines));
    for (i = 0; i < ARRAY_LEN(file->toplevel->items); i += 1) {
        CsaneTopItem *item = &file->toplevel->items[i];

        if (item->kind == CSANE_TOP_DECLARATION
            || item->kind == CSANE_TOP_TYPE_DECLARATION
            || item->kind == CSANE_TOP_FUNCTION_DECLARATION) {
            csane_decl_one(file, item->tokens, lines, line_count);
        }
    }
    for (i = 0; i < ARRAY_LEN(file->toplevel->items); i += 1) {
        CsaneTopItem *item = &file->toplevel->items[i];

        if (item->kind == CSANE_TOP_FUNCTION_DEFINITION) {
            csane_decl_signature_check(file, item->header);
            csane_decl_scope(file, item->body, lines, line_count);
        } else if (item->kind == CSANE_TOP_TYPE_DECLARATION) {
            /* Type members form a separate declaration sequence. */
            int32 open = item->tokens.first;
            while (open < item->tokens.end
                   && !csane_decl_is(file, open, SL("{"))) {
                open += 1;
            }
            if (open < item->tokens.end) {
                CsaneTokenView view;

                if (csane_tokens_view(&view, file->tokens, item->tokens)) {
                    int32 close = csane_tokens_match(&view, open);
                    if (close >= 0) {
                        csane_decl_scope(file, (TokenRange){open + 1, close},
                                         lines, line_count);
                    }
                }
            }
        }
    }
    free2(lines, line_count*SIZEOF(*lines));
}

/* Only an uninitialized object declaration can start a candidate group.
 * Keep unsupported declarators in the group so that an incomplete or
 * complicated group can never be reduced to a misleading suffix match. */
static bool
csane_decl_postponed_uninitialized(CsaneFile *file, int32 index) {
    CsaneStatement *stmt = &file->statements->items[index];
    CsaneTokenView view;
    TokenRange range = stmt->tokens;

    if (stmt->kind != CSANE_STMT_SIMPLE
        || !csane_declarations_variable_statement(file, stmt)
        || !csane_tokens_view(&view, file->tokens, range)) {
        return false;
    }
    return csane_tokens_top_level(&view, range.first - 1, SL("="))
           == range.end;
}

/* Leave complex declarators, storage-duration modifiers and volatile objects
 * alone. In particular, an assignment is not equivalent to initializing a
 * static object on every execution of its containing block. */
static int32
csane_decl_postponed_name(CsaneFile *file, int32 index) {
    CsaneStatement *stmt = &file->statements->items[index];
    TokenRange range = stmt->tokens;
    CsaneTokenView view;
    int32 last;
    int32 name;
    int32 token;

    if (!csane_decl_postponed_uninitialized(file, index)
        || !csane_tokens_view(&view, file->tokens, range)) {
        return -1;
    }

    last = csane_tokens_previous(&view, range.end);
    name = csane_tokens_previous(&view, last);
    if (!csane_decl_is(file, last, SL(";")) || name < range.first
        || file->tokens->tokens[name].kind != TOKEN_IDENT) {
        return -1;
    }

    token = csane_tokens_next(&view, range.first - 1);
    for (; token < name; token = csane_tokens_next(&view, token)) {
        Token *word = &file->tokens->tokens[token];

        if (csane_decl_is(file, token, SL("static"))
            || csane_decl_is(file, token, SL("extern"))
            || csane_decl_is(file, token, SL("typedef"))
            || csane_decl_is(file, token, SL("_Thread_local"))
            || csane_decl_is(file, token, SL("volatile"))
            || csane_decl_is(file, token, SL("_Atomic"))
            || csane_decl_is(file, token, SL("const"))) {
            return -1;
        }
        if (word->kind != TOKEN_IDENT
            && !csane_decl_is(file, token, SL("*"))) {
            return -1;
        }
    }
    return name;
}

/* Require an ordinary statement of the form NAME = expression; . */
static int32
csane_decl_postponed_assignment(CsaneFile *file, int32 index) {
    CsaneStatement *stmt = &file->statements->items[index];
    TokenRange range = stmt->tokens;
    CsaneTokenView view;
    int32 name;
    int32 equal;
    int32 last;

    if (stmt->kind != CSANE_STMT_SIMPLE
        || !csane_tokens_view(&view, file->tokens, range)) {
        return -1;
    }

    name = csane_tokens_next(&view, range.first - 1);
    equal = csane_tokens_next(&view, name);
    last = csane_tokens_previous(&view, range.end);
    if (name >= range.end
        || file->tokens->tokens[name].kind != TOKEN_IDENT
        || !csane_decl_is(file, equal, SL("="))
        || !csane_decl_is(file, last, SL(";"))
        || csane_tokens_next(&view, equal) >= last
        || csane_tokens_top_level(&view, equal, SL(",")) < last) {
        return -1;
    }
    return name;
}

/* Only suggest moving an assignment when both statements occupy one
 * physical line and the resulting initializer also fits on one line. */
static bool
csane_decl_postponed_inline(CsaneFile *file, int32 declaration,
                            int32 assignment, int32 name) {
    CsaneStatement *decl = &file->statements->items[declaration];
    CsaneStatement *assign = &file->statements->items[assignment];
    CsaneTokenView decl_view;
    CsaneTokenView assign_view;
    int32 decl_first;
    int32 decl_last;
    int32 assign_first;
    int32 assign_last;
    int32 equal;
    int32 expression;
    int32 length;

    if (!csane_tokens_view(&decl_view, file->tokens, decl->tokens)
        || !csane_tokens_view(&assign_view, file->tokens, assign->tokens)) {
        return false;
    }

    decl_first = csane_tokens_next(&decl_view, decl->tokens.first - 1);
    decl_last = csane_tokens_previous(&decl_view, decl->tokens.end);
    assign_first = csane_tokens_next(&assign_view, assign->tokens.first - 1);
    assign_last = csane_tokens_previous(&assign_view, assign->tokens.end);
    if (csane_local_decl_line(file, decl_first)
        != csane_local_decl_line(file, decl_last)
        || csane_local_decl_line(file, assign_first)
           != csane_local_decl_line(file, assign_last)) {
        return false;
    }

    equal = csane_tokens_next(&assign_view, assign_first);
    expression = csane_tokens_next(&assign_view, equal);
    if (expression >= assign_last) {
        return false;
    }

    length = tokenization_token_location(file->tokens, decl_first).column
             + file->tokens->tokens[name].offset
             + file->tokens->tokens[name].len
             - file->tokens->tokens[decl_first].offset + 3
             + file->tokens->tokens[assign_last].offset
             + file->tokens->tokens[assign_last].len
             - file->tokens->tokens[expression].offset;
    return length <= file->column_limit;
}

static bool
csane_post_adjacent(CsaneFile *file, int32 left, int32 right) {
    CsaneStatement *a = &file->statements->items[left];
    CsaneStatement *b = &file->statements->items[right];

    if (a->parent != b->parent || a->function != b->function
        || a->owner_region != b->owner_region
        || a->source.end > b->source.start) {
        return false;
    }

    for (int32 i = a->tokens.end; i < b->tokens.first; i += 1) {
        if (!token_is_trivia(&file->tokens->tokens[i])) {
            return false;
        }
    }
    return true;
}

/* Function-body statements may be stored as root statements with no parent
 * or sibling links. Their original indices still preserve source order. */
static int32
csane_decl_postponed_next(CsaneStatements *tree, int32 index) {
    CsaneStatement *stmt = &tree->items[index];

    if (stmt->parent >= 0) {
        return stmt->next_sibling;
    }

    for (int32 i = index + 1; i < ARRAY_LEN(tree->items); i += 1) {
        CsaneStatement *next = &tree->items[i];

        if (next->parent == -1 && next->function == stmt->function
            && next->owner_region == stmt->owner_region) {
            return i;
        }
    }
    return -1;
}

/* An initializer suggestion is useful only when the object has exactly
 * one write in its enclosing scope. Include nested controls and updates. */
static bool
csane_decl_postponed_written_once(CsaneFile *file, int32 declaration,
                                  int32 name) {
    CsaneStatement *stmt = &file->statements->items[declaration];
    TokenRange scope = stmt->parent >= 0
                       ? file->statements->items[stmt->parent].tokens
                       : file->toplevel->items[stmt->function].body;
    CsaneTokenView view;
    Token *declared = &file->tokens->tokens[name];
    int32 writes = 0;

    if (!csane_tokens_view(&view, file->tokens, scope)) {
        return false;
    }

    for (int32 i = csane_tokens_next(&view, name); i < scope.end;
         i = csane_tokens_next(&view, i)) {
        Token *token = &file->tokens->tokens[i];
        int32 before;
        int32 after;
        bool assigns;

        if (token->kind != TOKEN_IDENT || token->len != declared->len
            || memcmp64(token->text, declared->text, token->len) != 0) {
            continue;
        }
        before = csane_tokens_previous(&view, i);
        after = csane_tokens_next(&view, i);
        while (csane_decl_is(file, before, SL("("))
               && csane_decl_is(file, after, SL(")"))
               && csane_tokens_match(&view, before) == after) {
            before = csane_tokens_previous(&view, before);
            after = csane_tokens_next(&view, after);
        }
        if (csane_decl_is(file, before, SL("."))
            || csane_decl_is(file, before, SL("->"))) {
            continue;
        }
        assigns = after < scope.end
                  && (csane_decl_is(file, after, SL("="))
                      || csane_decl_is(file, after, SL("+="))
                      || csane_decl_is(file, after, SL("-="))
                      || csane_decl_is(file, after, SL("*="))
                      || csane_decl_is(file, after, SL("/="))
                      || csane_decl_is(file, after, SL("%="))
                      || csane_decl_is(file, after, SL("&="))
                      || csane_decl_is(file, after, SL("|="))
                      || csane_decl_is(file, after, SL("^="))
                      || csane_decl_is(file, after, SL("<<="))
                      || csane_decl_is(file, after, SL(">>="))
                      || csane_decl_is(file, after, SL("++"))
                      || csane_decl_is(file, after, SL("--")));
        if (assigns || csane_decl_is(file, before, SL("++"))
            || csane_decl_is(file, before, SL("--"))) {
            writes += 1;
            if (writes > 1) {
                return false;
            }
        }
    }
    return writes == 1;
}

/* A maximal run of uninitialized declarations must be followed by exactly
 * the matching number of plain assignments, in declaration order. This
 * preserves evaluation order and forbids partial-group diagnostics. */
void
csane_declarations_postponed_check(CsaneFile *file) {
    CsaneStatements *tree = file->statements;

    for (int32 parent = -1; parent < ARRAY_LEN(tree->items); parent += 1) {
        int32 current = parent < 0 ? -1 : tree->items[parent].first_child;

        if (parent < 0) {
            for (int32 i = 0; i < ARRAY_LEN(tree->items); i += 1) {
                if (tree->items[i].parent == -1) {
                    current = i;
                    break;
                }
            }
        }

        while (current >= 0) {
            int32 *names = NULL;
            int32 end = current;
            int32 last = -1;
            int32 next;
            bool supported = true;
            bool complete = true;

            if (!csane_decl_postponed_uninitialized(file, current)) {
                current = csane_decl_postponed_next(tree, current);
                continue;
            }
            while (end >= 0
                   && csane_decl_postponed_uninitialized(file, end)) {
                int32 name = csane_decl_postponed_name(file, end);

                last = end;

                if (name < 0) {
                    supported = false;
                }
                ARRAY_PUSH(names, name);
                next = csane_decl_postponed_next(tree, end);
                if (next < 0
                    || !csane_post_adjacent(file, end, next)) {
                    end = next;
                    break;
                }
                end = next;
            }
            if (supported && names && end >= 0
                && csane_post_adjacent(file, last, end)) {
                int32 declaration = current;

                next = end;
                for (int32 i = 0; i < ARRAY_LEN(names); i += 1) {
                    int32 assignment;
                    Token *declared = &file->tokens->tokens[names[i]];

                    if (next < 0 || !complete) {
                        complete = false;
                        break;
                    }
                    assignment = csane_decl_postponed_assignment(file, next);
                    if (assignment < 0) {
                        complete = false;
                        break;
                    }
                    if (declared->len
                        != file->tokens->tokens[assignment].len
                        || memcmp64(declared->text,
                                    file->tokens->tokens[assignment].text,
                                    declared->len) != 0) {
                        complete = false;
                        break;
                    }
                    if (!csane_decl_postponed_inline(file, declaration, next,
                                                     names[i])
                        || !csane_decl_postponed_written_once(file,
                                                              declaration,
                                                              names[i])) {
                        complete = false;
                        break;
                    }
                    if (i + 1 < ARRAY_LEN(names)) {
                        int32 following = csane_decl_postponed_next(tree, next);

                        if (following < 0
                            || !csane_post_adjacent(file, next, following)) {
                            complete = false;
                            break;
                        }
                        next = following;
                        declaration = csane_decl_postponed_next(tree,
                                                                declaration);
                    }
                }
                if (complete) {
                    int32 offset = file->tokens->tokens[names[0]].offset;

                    csane_rule_issue(file, offset, SL("STYLE-POSTPONED-INIT"),
                                     "initialize the complete declaration "
                                     "group at its declarations");
                }
            }
            ARRAY_FREE(names);
            current = end;
        }
    }
}

void
csane_declarations_headers(CsaneFile *file) {
    if (csane_calls_generated(file->path, file->path_len)) {
        return;
    }

    for (int32 i = 0; i < ARRAY_LEN(file->toplevel->items); i += 1) {
        CsaneTopItem *item = &file->toplevel->items[i];
        if (item->kind == CSANE_TOP_FUNCTION_DEFINITION
            || item->kind == CSANE_TOP_FUNCTION_DECLARATION) {
            int32 name = item->name_token;
            if (name < 0 || !csane_calls_code(file, name)) {
                continue;
            }
            if (item->kind == CSANE_TOP_FUNCTION_DECLARATION && !file->is_ryu) {
                csane_decl_parameter_names(file, item);
            }
            csane_decl_header(file, item);
            csane_decl_param_break(file, item);
            csane_decl_param_pairs(file, item);
        } else if (item->kind == CSANE_TOP_TYPE_DECLARATION) {
            csane_decl_param_break(file, item);
            csane_decl_param_pairs(file, item);
        }
    }
}

#endif /* CSANECHECK_DECLARATIONS_C */
