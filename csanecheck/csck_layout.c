// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSANECHECK_LAYOUT_C)
#define CSANECHECK_LAYOUT_C

#include "cbase.h"
#include "csck.h"

/* Give repeated region-range lookups a compact spelling in the layout scan. */
static TokenRange
csane_rt_tokens(CsaneFile *file, int32 region) {
    return file->regions->items[region].tokens;
}
#include "csck_tokens.h"
#include "csck_statements.h"

/* Each token points to its sole declaration-relevant statement or top-level
 * header. Overlapping ranges retain the original ordered scan, since separate
 * preprocessor streams can describe the same source token differently. */
static void
csane_layout_idx_range(int32 *index, int32 count, TokenRange range,
                       int32 item) {
    if (range.first < 0) {
        range.first = 0;
    }
    if (range.end > count) {
        range.end = count;
    }
    for (int32 i = range.first; i < range.end; i += 1) {
        if (index[i] == -1) {
            index[i] = item;
        } else {
            index[i] = -2;
        }
    }
    return;
}

void
csane_layout_idx_init(CsaneFile *file) {
    int32 count = ARRAY_LEN(file->tokens->tokens);

    ARRAY_INIT_COUNT(file->layout_statement_idx, count);
    ARRAY_INIT_COUNT(file->layout_top_idx, count);
    for (int32 i = 0; i < count; i += 1) {
        file->layout_statement_idx[i] = -1;
        file->layout_top_idx[i] = -1;
    }
    if (file->statements != NULL) {
        for (int32 i = 0; i < ARRAY_LEN(file->statements->items); i += 1) {
            CsaneStatement *stmt = &file->statements->items[i];
            TokenRange range = stmt->tokens;

            if (stmt->kind == CSANE_STMT_FOR) {
                if (range.end > stmt->header.end) {
                    range.end = stmt->header.end;
                }
            } else if (stmt->kind != CSANE_STMT_SIMPLE) {
                continue;
            }
            csane_layout_idx_range(file->layout_statement_idx, count, range, i);
        }
    }
    if (file->toplevel != NULL) {
        for (int32 i = 0; i < ARRAY_LEN(file->toplevel->items); i += 1) {
            CsaneTopItem *item = &file->toplevel->items[i];
            TokenRange range = item->tokens;

            if (item->kind != CSANE_TOP_DECLARATION
                && item->kind != CSANE_TOP_TYPE_DECLARATION
                && item->kind != CSANE_TOP_FUNCTION_DEFINITION
                && item->kind != CSANE_TOP_FUNCTION_DECLARATION) {
                continue;
            }
            if (range.end > item->header.end) {
                range.end = item->header.end;
            }
            csane_layout_idx_range(file->layout_top_idx, count, range, i);
        }
    }
    return;
}

void
csane_layout_idx_free(CsaneFile *file) {
    ARRAY_FREE(file->layout_statement_idx);
    ARRAY_FREE(file->layout_top_idx);
    return;
}

/* Operator layout uses only borrowed source tokens. A bounded source region
 * keeps adjacent tokens in mutually exclusive #if branches from becoming
 * fake operands. The same classifier is used for rule coverage. */
static bool
csane_layout_generated(char *path, int32 path_len) {
    return ENDS_WITH(path, path_len, ".meta.h");
}

static bool
csane_layout_code(CsaneFile *file, int32 index) {
    return index >= 0 && index < ARRAY_LEN(file->tokens->tokens)
           && (file->preprocessor->token_roles == NULL
               || file->preprocessor->token_roles[index]
                  == C_PP_TOKEN_CODE);
}

static bool
csane_layout_is(Tokenization *tokens, int32 token_idx,
                char *name, int32 name_len) {
    return token_idx >= 0 && token_idx < ARRAY_LEN(tokens->tokens)
           && TOKEN_IS(&tokens->tokens[token_idx], name, name_len);
}

static StrFlex16 *csane_layout_keywords[] = {
    SFLIT16("if"), SFLIT16("else"), SFLIT16("for"), SFLIT16("while"),
    SFLIT16("do"), SFLIT16("switch"), SFLIT16("return"), SFLIT16("case"),
    SFLIT16("default"), SFLIT16("goto"), SFLIT16("break"),
    SFLIT16("continue"), SFLIT16("typedef"), SFLIT16("struct"),
    SFLIT16("union"), SFLIT16("enum"), SFLIT16("const"),
    SFLIT16("volatile"), SFLIT16("static"), SFLIT16("extern"),
    SFLIT16("register"), SFLIT16("restrict"), SFLIT16("inline"),
    SFLIT16("sizeof"), SFLIT16("_Alignof"), SFLIT16("_Atomic"),
    SFLIT16("_Generic"), SFLIT16("_Static_assert"),
};

static bool
csane_layout_keyword(Token *token) {
    for (int32 i = 0; i < LENGTH(csane_layout_keywords); i += 1) {
        StrFlex16 *word = csane_layout_keywords[i];
        if (TOKEN_IS(token, word->data, word->len)) {
            return true;
        }
    }
    return false;
}

static bool
csane_layout_operand_end(Token *token) {
    if (token->kind == TOKEN_IDENT) {
        return !csane_layout_keyword(token);
    }
    return token->kind == TOKEN_LITERAL || TOKEN_IS(token, ")")
           || TOKEN_IS(token, "]") || TOKEN_IS(token, "}")
           || TOKEN_IS(token, "++") || TOKEN_IS(token, "--");
}

static bool
csane_layout_operand_start(Token *token) {
    if (token->kind == TOKEN_IDENT) {
        return !csane_layout_keyword(token) || TOKEN_IS(token, "sizeof")
               || TOKEN_IS(token, "_Alignof") || TOKEN_IS(token, "_Generic");
    }
    return token->kind == TOKEN_LITERAL || TOKEN_IS(token, "(")
           || TOKEN_IS(token, "{") || TOKEN_IS(token, "*")
           || TOKEN_IS(token, "&") || TOKEN_IS(token, "+")
           || TOKEN_IS(token, "-") || TOKEN_IS(token, "!")
           || TOKEN_IS(token, "~") || TOKEN_IS(token, "++")
           || TOKEN_IS(token, "--");
}

static StrFlex16 *csane_layout_assignments[] = {
    SFLIT16("="), SFLIT16("+="), SFLIT16("-="), SFLIT16("*="),
    SFLIT16("/="), SFLIT16("%="), SFLIT16("&="), SFLIT16("|="),
    SFLIT16("^="), SFLIT16("<<="), SFLIT16(">>="),
};

static bool
csane_layout_qualifier(Token *token) {
    return TOKEN_IS(token, "const") || TOKEN_IS(token, "volatile")
           || TOKEN_IS(token, "restrict") || TOKEN_IS(token, "typedef")
           || TOKEN_IS(token, "struct") || TOKEN_IS(token, "union")
           || TOKEN_IS(token, "enum") || TOKEN_IS(token, "static")
           || TOKEN_IS(token, "extern") || TOKEN_IS(token, "register")
           || TOKEN_IS(token, "inline") || TOKEN_IS(token, "_Atomic")
           || TOKEN_IS(token, "_Noreturn") || TOKEN_IS(token, "noreturn");
}

/* A token immediately after a closing cast parenthesis begins a unary
 * expression. Do not mistake (Type)-x or (int32*)*p for binary operators. */
bool
csane_layout_cast(CsaneFile *file, CsaneTokenView *view, int32 close) {
    Tokenization *tokens = view->tokens;
    int32 open;
    int32 previous;
    int32 first;
    bool base = false;
    bool named = false;
    bool tag = false;
    bool unknown = false;
    bool pointer = false;

    if (!csane_layout_is(tokens, close, SL(")"))) {
        return false;
    }

    open = csane_tokens_match(view, close);
    if (open < 0) {
        return false;
    }

    previous = csane_tokens_previous(view, open);
    if (previous >= view->range.first
        && (TOKEN_IS(&tokens->tokens[previous], "if")
            || TOKEN_IS(&tokens->tokens[previous], "while")
            || TOKEN_IS(&tokens->tokens[previous], "for")
            || TOKEN_IS(&tokens->tokens[previous], "switch")
            || csane_layout_operand_end(&tokens->tokens[previous])
            || TOKEN_IS(&tokens->tokens[previous], "sizeof")
            || TOKEN_IS(&tokens->tokens[previous], "_Alignof")
            || TOKEN_IS(&tokens->tokens[previous], "_Atomic")
            || TOKEN_IS(&tokens->tokens[previous], "_Generic"))) {
        return false;
    }

    first = csane_tokens_next(view, open);
    if (first >= close) {
        return false;
    }

    for (int32 i = first; i >= 0 && i < close;) {
        Token *part = &tokens->tokens[i];
        bool primitive = csane_name_kind(part) == CSANE_NAME_PRIMITIVE;
        bool type_name = csane_type_name(part)
                         || csane_type_hints_typedef(file->type_hints, part);
        if (TOKEN_IS(part, "*")) {
            if (!base) {
                return false;
            }

            pointer = true;
        } else if (tag) {
            if (part->kind != TOKEN_IDENT) {
                return false;
            }

            tag = false;
            base = true;
            named = true;
        } else if (TOKEN_IS(part, "struct") || TOKEN_IS(part, "union")
                   || TOKEN_IS(part, "enum")) {
            if (base) {
                return false;
            }

            tag = true;
        } else if (csane_layout_qualifier(part)) {
            /* Qualifiers do not identify the base type by themselves. */
        } else if (primitive) {
            if (named) {
                return false;
            }

            base = true;
        } else if (type_name) {
            if (base) {
                return false;
            }

            base = true;
            named = true;
        } else if (!base && part->kind == TOKEN_IDENT) {
            base = true;
            named = true;
            unknown = true;
        } else {
            return false;
        }
        i = csane_tokens_next(view, i);
    }
    return base && !tag && (!unknown || pointer);
}

static bool
csane_layout_in_cast(CsaneFile *file, CsaneTokenView *view, int32 index) {
    Tokenization *tokens = view->tokens;
    for (int32 i = csane_tokens_previous(view, index);
         i >= view->range.first; i = csane_tokens_previous(view, i)) {
        if (TOKEN_IS(&tokens->tokens[i], ")")
            || TOKEN_IS(&tokens->tokens[i], "]")
            || TOKEN_IS(&tokens->tokens[i], "}")) {
            return false;
        }
        if (TOKEN_IS(&tokens->tokens[i], "(")) {
            int32 close = csane_tokens_match(view, i);
            return close > index && csane_layout_cast(file, view, close);
        }
        if (TOKEN_IS(&tokens->tokens[i], ";")
            || TOKEN_IS(&tokens->tokens[i], "{")
            || TOKEN_IS(&tokens->tokens[i], ",")) {
            return false;
        }
    }
    return false;
}

/* Recognize the prefix of a declaration without guessing typedef names.
 * The enclosing statement or function header supplies the boundary. */
static bool
csane_layout_type_prefix(CsaneTokenView *view, int32 first, int32 type_end) {
    Tokenization *tokens = view->tokens;
    for (int32 i = first; i >= 0 && i < type_end;) {
        Token *part = &tokens->tokens[i];
        if (!csane_layout_qualifier(part)
            && !TOKEN_IS(part, "signed")
            && !TOKEN_IS(part, "unsigned")
            && !TOKEN_IS(part, "long")
            && !TOKEN_IS(part, "short")
            && csane_name_kind(part) != CSANE_NAME_MACRO) {
            return false;
        }

        i = csane_tokens_next(view, i);
        if (i != type_end && (i < 0 || i >= view->range.end)) {
            return false;
        }
    }
    return type_end >= view->range.first
           && type_end < view->range.end
           && tokens->tokens[type_end].kind == TOKEN_IDENT;
}

static bool
csane_layout_statement_prefix(CsaneFile *file, CsaneTokenView *view,
                              int32 index, int32 before) {
    Tokenization *tokens = view->tokens;
    CsaneStatements *statements = file->statements;
    int32 statement_first = 0;
    int32 statement_end = 0;
    int32 top_first = 0;
    int32 top_end = 0;

    if (statements) {
        statement_end = ARRAY_LEN(statements->items);
        if (file->layout_statement_idx != NULL
            && index >= 0
            && index < ARRAY_LEN(file->layout_statement_idx)) {
            int32 candidate = file->layout_statement_idx[index];
            if (candidate == -1) {
                statement_end = 0;
            } else if (candidate >= 0) {
                statement_first = candidate;
                statement_end = candidate + 1;
            }
        }
        for (int32 i = statement_first; i < statement_end; i += 1) {
            CsaneStatement *stmt = &statements->items[i];
            if (index < stmt->tokens.first
                || index >= stmt->tokens.end) {
                continue;
            }
            if (stmt->kind == CSANE_STMT_SIMPLE) {
                int32 first = csane_tokens_next(view, stmt->tokens.first - 1);
                if (first <= before
                    && csane_layout_type_prefix(view, first, before)) {
                    return true;
                }
            } else if (stmt->kind == CSANE_STMT_FOR
                       && index < stmt->header.end) {
                int32 keyword = csane_tokens_next(view, stmt->header.first - 1);
                int32 open = csane_tokens_next(view, keyword);
                int32 close = csane_tokens_match(view, open);
                TokenRange initializer;
                CsaneTokenView init_view;
                int32 semicolon;
                int32 first;

                if (!csane_layout_is(tokens, keyword, SL("for"))
                    || !csane_layout_is(tokens, open, SL("("))
                    || close < 0) {
                    continue;
                }
                initializer = (TokenRange){open + 1, close};
                if (!csane_tokens_subview(&init_view, view, initializer)) {
                    continue;
                }
                semicolon = csane_tokens_top_level(&init_view,
                                                   initializer.first - 1,
                                                   SL(";"));
                first = csane_tokens_next(&init_view,
                                          initializer.first - 1);
                if (index < semicolon && first <= before
                    && csane_layout_type_prefix(&init_view, first, before)) {
                    return true;
                }
            }
        }
    }
    if (file->toplevel != NULL) {
        top_end = ARRAY_LEN(file->toplevel->items);
        if (file->layout_top_idx != NULL
            && index >= 0 && index < ARRAY_LEN(file->layout_top_idx)) {
            int32 candidate = file->layout_top_idx[index];
            if (candidate == -1) {
                top_end = 0;
            } else if (candidate >= 0) {
                top_first = candidate;
                top_end = candidate + 1;
            }
        }
        for (int32 i = top_first; i < top_end; i += 1) {
            CsaneTopItem *item = &file->toplevel->items[i];
            if (index < item->tokens.first || index >= item->tokens.end) {
                continue;
            }
            if ((item->kind == CSANE_TOP_DECLARATION
                 || item->kind == CSANE_TOP_TYPE_DECLARATION
                 || item->kind == CSANE_TOP_FUNCTION_DEFINITION
                 || item->kind == CSANE_TOP_FUNCTION_DECLARATION)
                && index < item->header.end) {
                int32 first = csane_tokens_next(view, item->header.first - 1);
                if (first <= before
                    && csane_layout_type_prefix(view, first, before)) {
                    return true;
                }
            }
            /* A function parameter starts after '(' or ',' in its header.
             * Calls inside function bodies are deliberately excluded. */
            if ((item->kind == CSANE_TOP_FUNCTION_DEFINITION
                 || item->kind == CSANE_TOP_FUNCTION_DECLARATION)
                && index < item->header.end) {
                int32 first = before;
                int32 previous = csane_tokens_previous(view, first);
                while (previous >= view->range.first
                       && (csane_layout_qualifier(&tokens->tokens[previous])
                           || TOKEN_IS(&tokens->tokens[previous], "signed")
                           || TOKEN_IS(&tokens->tokens[previous], "unsigned")
                           || TOKEN_IS(&tokens->tokens[previous], "long")
                           || TOKEN_IS(&tokens->tokens[previous], "short"))) {
                    first = previous;
                    previous = csane_tokens_previous(view, first);
                }
                if (csane_layout_type_prefix(view, first, before)
                    && (previous < view->range.first
                        || TOKEN_IS(&tokens->tokens[previous], "(")
                        || TOKEN_IS(&tokens->tokens[previous], ","))) {
                    return true;
                }
            }
        }
    }
    return false;
}

/* A locally recognizable declaration can start after a statement
 * separator. This also covers incomplete/opaque statements not emitted by
 * the lightweight statement scanner, without resolving typedef names. */
static bool
csane_layout_local_prefix(CsaneTokenView *view, int32 before) {
    Tokenization *tokens = view->tokens;
    int32 first = before;
    int32 previous;

    for (int32 i = 0; i < 8; i += 1) {
        Token *part;

        previous = csane_tokens_previous(view, first);
        if (previous < view->range.first) {
            break;
        }
        part = &tokens->tokens[previous];
        if (!csane_layout_qualifier(part) && !TOKEN_IS(part, "signed")
            && !TOKEN_IS(part, "unsigned") && !TOKEN_IS(part, "long")
            && !TOKEN_IS(part, "short")) {
            break;
        }
        first = previous;
    }
    if (!csane_layout_type_prefix(view, first, before)) {
        return false;
    }

    previous = csane_tokens_previous(view, first);
    return previous < view->range.first
           || TOKEN_IS(&tokens->tokens[previous], ";")
           || TOKEN_IS(&tokens->tokens[previous], "{")
           || TOKEN_IS(&tokens->tokens[previous], "}")
           || TOKEN_IS(&tokens->tokens[previous], ":");
}

static bool
csane_layout_tag_prefix(CsaneTokenView *view, int32 type) {
    Tokenization *tokens = view->tokens;
    int32 previous = csane_tokens_previous(view, type);
    return previous >= view->range.first
           && (TOKEN_IS(&tokens->tokens[previous], "struct")
               || TOKEN_IS(&tokens->tokens[previous], "union")
               || TOKEN_IS(&tokens->tokens[previous], "enum"));
}

static bool
csane_layout_inside_brackets(CsaneTokenView *view, int32 first, int32 index) {
    Tokenization *tokens = view->tokens;
    for (int32 i = csane_tokens_next(view, first);
         i >= 0 && i < index; i = csane_tokens_next(view, i)) {
        int32 close;
        if (!TOKEN_IS(&tokens->tokens[i], "[")) {
            continue;
        }
        close = csane_tokens_match(view, i);
        if (close > index) {
            return true;
        }

        if (close >= 0) {
            i = close;
        }
    }
    return false;
}

/* Inside the primary function-parameter list, a top-level '*' cannot be a
 * multiplication operator: C has no parameter default expressions. Array
 * bounds are excluded because they may contain ordinary arithmetic. */

static bool
csane_layout_known_type(CsaneFile *file, CsaneTokenView *view, int32 index) {
    Token *token = &view->tokens->tokens[index];
    return csane_type_name(token)
           || csane_type_hints_typedef(file->type_hints, token)
           || csane_layout_tag_prefix(view, index);
}

/* Type arguments such as va_arg(ap, int32 *) and cast fragments such as
 * (const int32 *) are type syntax even when they occur inside expressions. */

/* At a declaration boundary, "Type *name = ..." is a declarator. The
 * otherwise identical "x *y;" may be an expression or a declaration, so
 * it must remain unresolved rather than produce a false multiplication. */
static bool
csane_layout_declarator_type(CsaneFile *file, CsaneTokenView *view,
                             CsaneTopItem *item, int32 close) {
    Tokenization *tokens = view->tokens;
    int32 type;

    if (close < item->header.first
        || tokens->tokens[close].kind != TOKEN_IDENT) {
        return false;
    }

    type = csane_tokens_previous(view, close);
    if (csane_layout_is(tokens, type, SL("*"))) {
        type = csane_tokens_previous(view, type);
    }
    if (type < item->header.first) {
        return false;
    }
    return csane_type_name(&tokens->tokens[type])
           || csane_type_hints_typedef(file->type_hints, &tokens->tokens[type])
           || csane_layout_tag_prefix(view, type);
}

static enum CsaneLayoutOperator
csane_layout_pointer(CsaneFile *file, CsaneTokenView *view, int32 index,
                     int32 before, int32 after) {
                         bool _i34_result;
                         bool _i34_predicate;
    Tokenization *layout_tokens = view->tokens;
    Token *name = &layout_tokens->tokens[after];
    int32 following;
    Token *tail;

    if (csane_layout_in_cast(file, view, index)) {
        return CSANE_LAYOUT_DECLARATOR;
    }
    if (TOKEN_IS(&layout_tokens->tokens[before], ")")
        && csane_type_hints_macro_typedef(file->type_hints, view, before)) {
        return CSANE_LAYOUT_DECLARATOR;
    }
    if (TOKEN_IS(name, ")")
        && csane_layout_is(layout_tokens, csane_tokens_previous(view, before),
                           SL("("))) {
        return CSANE_LAYOUT_DECLARATOR;
    }

    do {
        Tokenization *tokens = view->tokens;
        int32 open = -1;
        int32 close = -1;
        int32 nested_open = -1;
        int32 depth = 0;
        bool _i33_predicate;
        bool _i33_result;
        do {
            int32 *_i33_open = &open;
            int32 *_i33_close = &close;

            Tokenization *nested_tokens = view->tokens;
            if (file->toplevel == NULL) {
                _i33_result = false;
                goto _i33_done;
            }
            for (int32 i = 0; i < ARRAY_LEN(file->toplevel->items); i += 1) {
                CsaneTopItem *item = &file->toplevel->items[i];
                int32 p_open;
                int32 p_close;
                if ((item->kind == CSANE_TOP_TYPE_DECLARATION
                     || item->kind == CSANE_TOP_DECLARATION
                     || item->kind == CSANE_TOP_MEMBER_DECLARATION)
                    && index >= item->header.first
                        && index < item->header.end) {
                    for (p_open = csane_tokens_previous(view, index);
                         p_open >= item->header.first
                         && p_open >= view->range.first;
                         p_open = csane_tokens_previous(view, p_open)) {
                        int32 declarator_close;
                        int32 declarator_open;
                        int32 first;

                        if (!csane_layout_is(nested_tokens, p_open, SL("("))) {
                            continue;
                        }
                        p_close = csane_tokens_match(view, p_open);
                        if (p_close <= index
                            || p_close >= item->header.end) {
                            continue;
                        }
                        declarator_close = csane_tokens_previous(view, p_open);
                        if (csane_layout_declarator_type(file, view, item,
                                                         declarator_close)) {
                            *_i33_open = p_open;
                            *_i33_close = p_close;
                            _i33_result = true;
                            goto _i33_done;
                        }
                        if (!csane_layout_is(nested_tokens, declarator_close,
                                             SL(")"))) {
                            continue;
                        }
                        declarator_open = csane_tokens_match(view,
                                                             declarator_close);
                        first = csane_tokens_next(view, declarator_open);
                        if (declarator_open >= item->header.first
                            && first < declarator_close
                            && csane_layout_is(nested_tokens, first,
                                               SL("*"))) {
                            *_i33_open = p_open;
                            *_i33_close = p_close;
                            _i33_result = true;
                            goto _i33_done;
                        }
                    }
                    continue;
                }
                if (item->kind != CSANE_TOP_FUNCTION_DEFINITION
                    && item->kind != CSANE_TOP_FUNCTION_DECLARATION) {
                    continue;
                }
                if (item->name_token < 0 || index < item->header.first
                    || index >= item->header.end) {
                    continue;
                }
                p_open = csane_tokens_next(view, item->name_token);
                if (!csane_layout_is(nested_tokens, p_open, SL("("))) {
                    continue;
                }
                p_close = csane_tokens_match(view, p_open);
                if (p_close < 0 || index <= p_open
                    || index >= p_close) {
                    continue;
                }
                *_i33_open = p_open;
                *_i33_close = p_close;
                _i33_result = true;
                goto _i33_done;
            }
            _i33_result = false;
            goto _i33_done;
            _i33_done: ;
        } while (false);
        _i33_predicate = !_i33_result;
        if (!_i33_predicate) {
            _i33_predicate = csane_layout_inside_brackets(view, open, index);
        }
        if (_i33_predicate) {
            _i34_result = false;
            goto _i34_done;
        }
        for (int32 i = csane_tokens_next(view, open);
             i >= 0 && i < index; i = csane_tokens_next(view, i)) {
            Token *part = &tokens->tokens[i];
            if (TOKEN_IS(part, "(")) {
                depth += 1;
                if (depth == 1) {
                    nested_open = i;
                }
            } else if (TOKEN_IS(part, ")")) {
                if (depth > 0) {
                    depth -= 1;
                }
                if (depth == 0) {
                    nested_open = -1;
                }
            }
        }
        if (depth == 0) {
            _i34_result = true;
            goto _i34_done;
        }
        /* Parenthesized pointer declarators, as in int (*compare)(...), and
         * parameters of the function type that immediately follows one. */
        if (csane_layout_is(tokens, csane_tokens_previous(view, index),
                            SL("("))) {
            _i34_result = true;
            goto _i34_done;
        }
        if (depth == 1 && nested_open >= 0) {
            int32 declarator_close = csane_tokens_previous(view, nested_open);
            int32 declarator_open;
            int32 first;
            if (!csane_layout_is(tokens, declarator_close, SL(")"))) {
                _i34_result = false;
                goto _i34_done;
            }
            declarator_open = csane_tokens_match(view, declarator_close);
            if (declarator_open < 0) {
                _i34_result = false;
                goto _i34_done;
            }
            first = csane_tokens_next(view, declarator_open);
            _i34_result = first < declarator_close
                   && TOKEN_IS(&tokens->tokens[first], "*");
            goto _i34_done;
        }
        _i34_result = false;
        goto _i34_done;
        _i34_done: ;
    } while (false);
    _i34_predicate = _i34_result;
    if (!_i34_predicate) {
        bool _i35_result;
        do {
            Tokenization *tokens = view->tokens;
            int32 first = before;
            int32 previous;
            if (!csane_layout_is(tokens, after, SL(")"))
                || !csane_layout_known_type(file, view, first)) {
                _i35_result = false;
                goto _i35_done;
            }
            previous = csane_tokens_previous(view, first);
            while (previous >= view->range.first
                   && csane_layout_qualifier(&tokens->tokens[previous])) {
                first = previous;
                previous = csane_tokens_previous(view, first);
            }
            _i35_result = previous >= view->range.first
                   && (TOKEN_IS(&tokens->tokens[previous], "(")
                       || TOKEN_IS(&tokens->tokens[previous], ","));
            goto _i35_done;
            _i35_done: ;
        } while (false);
        _i34_predicate = _i35_result;
    }
    if (_i34_predicate) {
        return CSANE_LAYOUT_DECLARATOR;
    }
    if (csane_layout_tag_prefix(view, before)) {
        return CSANE_LAYOUT_DECLARATOR;
    }

    if (TOKEN_IS(name, "(") && csane_layout_known_type(file, view, before)
        && (csane_layout_statement_prefix(file, view, index, before)
            || csane_layout_local_prefix(view, before))) {
        int32 pointer = csane_tokens_next(view, after);
        int32 declarator = csane_tokens_next(view, pointer);
        int32 close = csane_tokens_next(view, declarator);
        int32 parameters = csane_tokens_next(view, close);

        if (csane_layout_is(layout_tokens, pointer, SL("*"))
            && declarator >= view->range.first
            && declarator < view->range.end
            && layout_tokens->tokens[declarator].kind == TOKEN_IDENT
            && csane_layout_is(layout_tokens, close, SL(")"))
            && csane_tokens_match(view, after) == close
            && csane_layout_is(layout_tokens, parameters, SL("("))) {
            return CSANE_LAYOUT_DECLARATOR;
        }
    }
    if (name->kind != TOKEN_IDENT && !TOKEN_IS(name, "*")) {
        return CSANE_LAYOUT_MULTIPLY;
    }
    if (csane_layout_is(layout_tokens, csane_tokens_previous(view, before),
                        SL("return"))) {
        return CSANE_LAYOUT_MULTIPLY;
    }
    if (!csane_layout_statement_prefix(file, view, index, before)
        && !csane_layout_local_prefix(view, before)) {
        return CSANE_LAYOUT_MULTIPLY;
    }
    if (TOKEN_IS(name, "*")) {
        return CSANE_LAYOUT_DECLARATOR;
    }

    following = csane_tokens_next(view, after);
    if (following >= view->range.end) {
        return CSANE_LAYOUT_UNRESOLVED;
    }

    tail = &layout_tokens->tokens[following];
    if (TOKEN_IS(tail, "=") || TOKEN_IS(tail, ",")
        || TOKEN_IS(tail, "[") || TOKEN_IS(tail, "(")) {
        return CSANE_LAYOUT_DECLARATOR;
    }
    if (TOKEN_IS(tail, ";")) {
        /* A top-level declaration cannot instead be an expression
         * statement. Local "T *p;" remains syntactically ambiguous. */
        if (csane_name_kind(&layout_tokens->tokens[before])
            == CSANE_NAME_PRIMITIVE
            || csane_type_hints_typedef(file->type_hints,
                                        &layout_tokens->tokens[before])
            || csane_layout_tag_prefix(view, before)) {
            return CSANE_LAYOUT_DECLARATOR;
        }

        if (file->toplevel != NULL) {
            for (int32 i = 0; i < ARRAY_LEN(file->toplevel->items); i += 1) {
                CsaneTopItem *top = &file->toplevel->items[i];
                if ((top->kind == CSANE_TOP_DECLARATION
                     || top->kind == CSANE_TOP_TYPE_DECLARATION)
                    && index >= top->tokens.first
                    && index < top->tokens.end) {
                    return CSANE_LAYOUT_DECLARATOR;
                }
            }
        }
        return CSANE_LAYOUT_UNRESOLVED;
    }
    if (TOKEN_IS(tail, ")")) {
        return CSANE_LAYOUT_UNRESOLVED;
    }
    return CSANE_LAYOUT_MULTIPLY;
}

static bool
csane_layout_control_close(CsaneTokenView *view, int32 before) {
    Tokenization *tokens = view->tokens;
    int32 open;
    int32 keyword;

    if (!csane_layout_is(tokens, before, SL(")"))) {
        return false;
    }

    open = csane_tokens_match(view, before);
    if (open < 0) {
        return false;
    }

    keyword = csane_tokens_previous(view, open);
    return csane_layout_is(tokens, keyword, SL("if"))
           || csane_layout_is(tokens, keyword, SL("while"))
           || csane_layout_is(tokens, keyword, SL("for"))
           || csane_layout_is(tokens, keyword, SL("switch"));
}

/* Only examine neighbors inside the same original code region. When a local
 * expression is incomplete, return UNRESOLVED instead of certifying it. */
enum CsaneLayoutOperator
csane_layout_classify(CsaneFile *file, int32 index) {
    bool _i32_result;
    Tokenization *tokens = file->tokens;
    Token *op;
    bool multiply;
    bool binary;
    bool assign;
    int32 region;
    CsaneTokenView view;
    int32 before;
    int32 after;
    Token *left;
    Token *right;

    if (!csane_layout_code(file, index)) {
        return CSANE_LAYOUT_SKIP;
    }

    op = &tokens->tokens[index];
    multiply = TOKEN_IS(op, "*");
    binary = TOKEN_IS(op, "+") || TOKEN_IS(op, "-")
             || TOKEN_IS(op, "&") || TOKEN_IS(op, "<<")
             || TOKEN_IS(op, ">>") || TOKEN_IS(op, "&&")
             || TOKEN_IS(op, "||") || TOKEN_IS(op, "==")
             || TOKEN_IS(op, "!=") || TOKEN_IS(op, "<")
             || TOKEN_IS(op, "<=") || TOKEN_IS(op, ">")
             || TOKEN_IS(op, ">=");
    do {
        int32 count = LENGTH(csane_layout_assignments);
        for (int32 i = 0; i < count; i += 1) {
            StrFlex16 *word = csane_layout_assignments[i];
            if (TOKEN_IS(op, word->data, word->len)) {
                _i32_result = true;
                goto _i32_done;
            }
        }
        _i32_result = false;
        goto _i32_done;
        _i32_done: ;
    } while (false);
    assign = _i32_result;
    if (!multiply && !binary && !assign) {
        return CSANE_LAYOUT_SKIP;
    }

    region = csane_regions_at_token(file->regions, index);
    if (region < 0
        || !csane_tokens_view(&view, tokens,
                              csane_rt_tokens(file, region))) {
        return CSANE_LAYOUT_UNRESOLVED;
    }

    before = csane_tokens_previous(&view, index);
    after = csane_tokens_next(&view, index);
    if (before < view.range.first || after >= view.range.end) {
        if (!assign && before < view.range.first) {
            return CSANE_LAYOUT_SKIP;
        }
        return CSANE_LAYOUT_UNRESOLVED;
    }

    left = &tokens->tokens[before];
    right = &tokens->tokens[after];
    /* A bare operator used as one call argument has no operands in the
     * source token stream and must not be classified as binary. */
    if (!assign
        && (TOKEN_IS(&tokens->tokens[before], "(")
            || TOKEN_IS(&tokens->tokens[before], ","))
        && (TOKEN_IS(&tokens->tokens[after], ")")
            || TOKEN_IS(&tokens->tokens[after], ","))) {
        return CSANE_LAYOUT_SKIP;
    }

    if (!assign && (multiply || TOKEN_IS(op, "+")
                    || TOKEN_IS(op, "-") || TOKEN_IS(op, "&"))) {
        if (!csane_layout_operand_end(left)
            || csane_layout_cast(file, &view, before)
            || csane_layout_control_close(&view, before)) {
            return CSANE_LAYOUT_SKIP;
        }

        if (multiply) {
            enum CsaneLayoutOperator pointer =
                csane_layout_pointer(file, &view, index, before, after);
            if (pointer != CSANE_LAYOUT_MULTIPLY) {
                return pointer;
            }
        }
    }
    if (!csane_layout_operand_end(left)
        || !csane_layout_operand_start(right)) {
        return CSANE_LAYOUT_UNRESOLVED;
    }
    if (assign) {
        return CSANE_LAYOUT_ASSIGN;
    }
    if (multiply) {
        return CSANE_LAYOUT_MULTIPLY;
    }
    return CSANE_LAYOUT_BINARY;
}

/* Comments between an operator and operand deliberately count as a neutral
 * gap, just as they did with the AST-based implementation. */
static bool
csane_layout_gap(CsaneFile *file, int32 start, int32 end,
                 bool *horizontal, bool *separated) {
    char *text = file->tokens->text;
    bool space = false;
    bool newline = false;
    if (!BETWEEN(start, 0, end)
        || !BETWEEN(end, start, file->tokens->text_len)) {
        return false;
    }

    for (int32 i = start; i < end; i += 1) {
        if (text[i] == ' ' || text[i] == '\t') {
            space = true;
        } else if (text[i] == '\n' || text[i] == '\r') {
            newline = true;
        } else {
            return false;
        }
    }
    *horizontal = space && !newline;
    *separated = space || newline;
    return true;
}

static bool
csane_layout_spacing(CsaneFile *file, int32 index, bool tight) {
    Tokenization *tokens = file->tokens;
    int32 region = csane_regions_at_token(file->regions, index);
    CsaneTokenView view;
    int32 before;
    int32 after;
    Token *left;
    Token *op;
    Token *right;
    bool before_space = false;
    bool after_space = false;
    bool before_sep = false;
    bool after_sep = false;

    if (region < 0) {
        return false;
    }
    if (!csane_tokens_view(&view, tokens, csane_rt_tokens(file, region))) {
        return false;
    }

    before = csane_tokens_previous(&view, index);
    after = csane_tokens_next(&view, index);
    if (before < view.range.first || after >= view.range.end) {
        return false;
    }

    left = &tokens->tokens[before];
    op = &tokens->tokens[index];
    right = &tokens->tokens[after];
    if (!csane_layout_gap(file, left->offset + left->len, op->offset,
                          &before_space, &before_sep)
        || !csane_layout_gap(file, op->offset + op->len, right->offset,
                             &after_space, &after_sep)) {
        return false;
    }
    if (tight) {
        return before_space || after_space;
    }
    return !before_sep || !after_sep;
}

static bool
csane_layout_adjacent(Token *left, Token *right) {
    return left->offset + left->len == right->offset;
}

static bool
csane_layout_horizontal_gap(CsaneFile *file, Token *left, Token *right) {
    char *text = file->tokens->text;
    bool horizontal = false;
    for (int32 i = left->offset + left->len; i < right->offset; i += 1) {
        if (text[i] == '\n' || text[i] == '\r') {
            return false;
        }

        if (text[i] == ' ' || text[i] == '\t') {
            horizontal = true;
        }
    }
    return horizontal;
}

static bool
csane_layout_function_pointer(CsaneTokenView *view, int32 index) {
    Tokenization *tokens = view->tokens;
    int32 before = csane_tokens_previous(view, index);
    int32 name = csane_tokens_next(view, index);
    int32 close;
    int32 after;

    if (before < view->range.first || name >= view->range.end
        || !TOKEN_IS(&tokens->tokens[before], "(")
        || tokens->tokens[name].kind != TOKEN_IDENT) {
        return false;
    }

    close = csane_tokens_next(view, name);
    if (close >= view->range.end || !TOKEN_IS(&tokens->tokens[close], ")")) {
        return false;
    }

    after = csane_tokens_next(view, close);
    return after < view->range.end && TOKEN_IS(&tokens->tokens[after], "(");
}

static bool
csane_layout_return_pointer(CsaneFile *file, int32 index) {
    if (file->toplevel == NULL) {
        return false;
    }

    for (int32 i = 0; i < ARRAY_LEN(file->toplevel->items); i += 1) {
        CsaneTopItem *item = &file->toplevel->items[i];
        if ((item->kind == CSANE_TOP_FUNCTION_DEFINITION
             || item->kind == CSANE_TOP_FUNCTION_DECLARATION)
            && item->name_token > index
            && index >= item->header.first && index < item->header.end) {
            return true;
        }
    }
    return false;
}

static bool
csane_layout_prefix_unary(CsaneFile *file, CsaneTokenView *view, int32 index) {
    Tokenization *tokens = view->tokens;
    Token *op = &tokens->tokens[index];
    int32 before = csane_tokens_previous(view, index);
    int32 after = csane_tokens_next(view, index);

    if (after >= view->range.end) {
        return false;
    }
    if (TOKEN_IS(op, "*")
        && (csane_layout_function_pointer(view, index)
            || csane_layout_return_pointer(file, index))) {
        return false;
    }
    if (TOKEN_IS(op, "!") || TOKEN_IS(op, "~")) {
        return true;
    }
    if (TOKEN_IS(op, "++") || TOKEN_IS(op, "--")) {
        return before < view->range.first
               || !csane_layout_operand_end(&tokens->tokens[before]);
    }
    if (!TOKEN_IS(op, "+") && !TOKEN_IS(op, "-")
        && !TOKEN_IS(op, "&") && !TOKEN_IS(op, "*")) {
        return false;
    }
    if (csane_layout_classify(file, index) != CSANE_LAYOUT_SKIP) {
        return false;
    }
    if (before < view->range.first) {
        return true;
    }
    return !csane_layout_operand_end(&tokens->tokens[before])
           || csane_layout_cast(file, view, before)
           || csane_layout_control_close(view, before);
}

static bool
csane_layout_function_header_close(CsaneFile *file, int32 close) {
    if (file->toplevel == NULL) {
        return false;
    }

    for (int32 i = 0; i < ARRAY_LEN(file->toplevel->items); i += 1) {
        CsaneTopItem *item = &file->toplevel->items[i];
        if ((item->kind == CSANE_TOP_FUNCTION_DEFINITION
             || item->kind == CSANE_TOP_FUNCTION_DECLARATION)
            && close >= item->header.first && close < item->header.end) {
            return true;
        }
    }
    return false;
}

static bool
csane_layout_zero_initializer(Tokenization *tokens, CsaneTokenView *view,
                              int32 open, int32 close) {
    int32 first = csane_tokens_next(view, open);
    int32 next;
    if (first >= close || tokens->tokens[first].kind != TOKEN_LITERAL
        || tokens->tokens[first].len != 1
        || tokens->tokens[first].text[0] != '0') {
        return false;
    }

    next = csane_tokens_next(view, first);
    return next == close;
}

/* Braces separated only by horizontal whitespace or comments still need
 * distinct lines. Token positions avoid matching braces in literals or
 * comments, and preprocessor roles keep unrelated directives apart. */

/* Distinguish later array declarators in a comma-separated declaration
 * from subscripts in an initializer. Delimiters enclosing the bracket mean
 * the bracket is inside an expression instead of a declarator. */
static bool
csane_layout_array_declaration_list(CsaneFile *file, CsaneTokenView *view,
                                    int32 index) {
    Tokenization *tokens = view->tokens;
    TokenRange range = {0};
    int32 first;
    bool initializer = false;

    if (file->layout_statement_idx != NULL
        && index < ARRAY_LEN(file->layout_statement_idx)) {
        int32 candidate = file->layout_statement_idx[index];
        if (candidate >= 0) {
            CsaneStatement *stmt = &file->statements->items[candidate];
            if (stmt->kind == CSANE_STMT_SIMPLE) {
                range = stmt->tokens;
            }
        }
    }
    if (range.end == 0 && file->layout_top_idx != NULL
        && index < ARRAY_LEN(file->layout_top_idx)) {
        int32 candidate = file->layout_top_idx[index];
        if (candidate >= 0) {
            range = file->toplevel->items[candidate].header;
        }
    }
    if (range.end <= index) {
        return false;
    }

    first = csane_tokens_next(view, range.first - 1);
    while (first < index && !csane_layout_known_type(file, view, first)
           && (csane_layout_qualifier(&tokens->tokens[first])
               || csane_layout_is(tokens, first, SL("signed"))
               || csane_layout_is(tokens, first, SL("unsigned")))) {
        first = csane_tokens_next(view, first);
    }
    if (first >= index || !csane_layout_known_type(file, view, first)) {
        return false;
    }

    for (int32 i = csane_tokens_next(view, first); i < index;) {
        if (csane_layout_is(tokens, i, SL("="))) {
            initializer = true;
        } else if (csane_layout_is(tokens, i, SL(","))) {
            initializer = false;
        } else if (csane_layout_is(tokens, i, SL("("))
                   || csane_layout_is(tokens, i, SL("["))
                   || csane_layout_is(tokens, i, SL("{"))) {
            int32 match = csane_tokens_match(view, i);
            if (match < 0 || match >= index) {
                return false;
            }

            i = match;
        }
        i = csane_tokens_next(view, i);
    }
    return !initializer;
}

/* Array subscripts must start on the opening bracket's line. Keep the
 * diagnostic local to a balanced bracket pair and its source region; a
 * conditional branch or directive must not supply a missing index. */
static bool
csane_layout_array_declaration(CsaneFile *file, CsaneTokenView *view,
                               int32 index, int32 before) {
    Tokenization *tokens = view->tokens;
    int32 type;

    /* Parenthesized array types in compound literals or casts are not
     * subscripts: (int32[length]){0} and (NamedType[length])value. */
    if (csane_layout_known_type(file, view, before)
        && csane_layout_is(tokens, csane_tokens_previous(view, before),
                           SL("("))) {
        return true;
    }

    /* Walk back through earlier dimensions of the same declarator. */
    while (csane_layout_is(tokens, before, SL("]"))) {
        int32 open = csane_tokens_match(view, before);
        if (open < 0) {
            return false;
        }

        before = csane_tokens_previous(view, open);
    }
    /* Parenthesized pointer-to-array declarators: int32 (*p)[N]. */
    if (csane_layout_is(tokens, before, SL(")"))) {
        int32 open = csane_tokens_match(view, before);
        int32 star = csane_tokens_next(view, open);
        if (open < 0 || !csane_layout_is(tokens, star, SL("*"))) {
            return false;
        }

        type = csane_tokens_previous(view, open);
    } else {
        if (before < view->range.first
            || tokens->tokens[before].kind != TOKEN_IDENT) {
            return false;
        }

        type = csane_tokens_previous(view, before);
        while (csane_layout_is(tokens, type, SL("*"))) {
            type = csane_tokens_previous(view, type);
        }
    }
    return type >= view->range.first
           && csane_layout_known_type(file, view, type)
           && (csane_layout_statement_prefix(file, view, index, type)
               || csane_layout_local_prefix(view, type));
}

/* Each top-level continuation line in a subscript starts at the same
 * column as the first index token. Nested calls and bracketed expressions
 * own their own continuation alignment, so skip balanced nested groups. */
static void
csane_layout_array_alignment_check(CsaneFile *file, CsaneTokenView *view,
                                   int32 first, int32 close) {
    Tokenization *tokens = file->tokens;
    SourceLocation anchor = tokenization_token_location(tokens, first);

    for (int32 i = first; i < close; i = csane_tokens_next(view, i)) {
        SourceLocation current;
        SourceLocation previous_location;
        int32 previous;

        if (csane_layout_is(tokens, i, SL("\\"))) {
            continue;
        }
        if (csane_layout_is(tokens, i, SL("("))
            || csane_layout_is(tokens, i, SL("["))
            || csane_layout_is(tokens, i, SL("{"))) {
            int32 match = csane_tokens_match(view, i);
            if (match <= i || match >= close) {
                return;
            }

            i = match;
            continue;
        }
        if (i == first) {
            continue;
        }
        previous = tokenization_previous_significant(tokens, i);
        if (previous < 0) {
            continue;
        }
        current = tokenization_token_location(tokens, i);
        previous_location = tokenization_token_location(tokens, previous);
        if (current.line > previous_location.line
            && current.column != anchor.column) {
            csane_rule_issue(file, tokens->tokens[i].offset,
                             SL("FMT-ARRAY-ALIGN"),
                             "array index continuation is not aligned "
                             "with the first index token");
            return;
        }
    }
    return;
}

/* A split subscript is unnecessary when joining its physical lines still
 * fits the column limit. Include the entire first line and the closing
 * bracket's suffix, so surrounding assignments and punctuation count too.
 * The shared wrap guard excludes comments, directives and macro expansions.
 */
static void
csane_layout_array_wrap_check(CsaneFile *file, CsaneTokenView *view,
                              int32 open, int32 close) {
    Tokenization *tokens = view->tokens;
    SourceLocation first = tokenization_token_location(tokens, open);
    SourceLocation last = tokenization_token_location(tokens, close);
    int32 start = tokens->tokens[open].offset;
    int32 end;
    int32 width;

    if (first.line == last.line
        || !csane_wrap_safe(file, open, close, false)) {
        return;
    }

    while (start > 0 && tokens->text[start - 1] != '\n') {
        start -= 1;
    }
    end = tokenization_physical_line_end_offset(tokens, last.line);
    if (end > start && tokens->text[end - 1] == '\n') {
        end -= 1;
    }
    width = csane_wrap_flat_length(tokens->text, start, end,
                                   file->column_limit);
    if (width >= 0 && (file->column_limit <= 0
                       || width <= file->column_limit)) {
        csane_rule_issue(file, tokens->tokens[open].offset,
                         SL("FMT-ARRAY-WRAP"),
                         "array indexing fits on one line but is split "
                         "across multiple lines");
    }
    return;
}

/* Arithmetic in assignment RHS expressions and individual call arguments
 * is checked against the first token of its precedence group. Nested calls
 * and subscripts are opaque operands, but each call argument is analyzed
 * independently. A bounded parse avoids ambiguous C syntax. */
typedef struct CsaneArithFinding {
    int32 token;
    bool alignment;
} CsaneArithFinding;

typedef struct CsaneArithParser {
    CsaneTokenView view;
    int32 current;
    int32 end;
    CsaneArithFinding *findings;
} CsaneArithParser;

static bool
csane_layout_arith_consume(CsaneArithParser *parser,
                           char *text, int32 text_len) {
    if (parser->current >= parser->end
        || !csane_layout_is(parser->view.tokens, parser->current,
                            text, text_len)) {
        return false;
    }

    parser->current = csane_tokens_next(&parser->view, parser->current);
    return true;
}

static int32 csane_layout_arith_expression(CsaneArithParser *, int32 precedence,
                                           int32 depth);

static int32
csane_layout_arith_operand(CsaneArithParser *parser, int32 depth) {
    Tokenization *tokens = parser->view.tokens;
    int32 first = parser->current;
    int32 close;

    if (first >= parser->end || depth > 64) {
        return -1;
    }

    if (csane_layout_is(tokens, first, SL("+"))
        || csane_layout_is(tokens, first, SL("-"))
        || csane_layout_is(tokens, first, SL("*"))
        || csane_layout_is(tokens, first, SL("&"))
        || csane_layout_is(tokens, first, SL("!"))
        || csane_layout_is(tokens, first, SL("~"))) {
        parser->current = csane_tokens_next(&parser->view, first);
        if (csane_layout_arith_operand(parser, depth + 1) < 0) {
            return -1;
        }
    } else if (csane_layout_arith_consume(parser, SL("("))) {
        if (csane_layout_arith_expression(parser, 1, depth + 1) < 0
            || !csane_layout_arith_consume(parser, SL(")"))) {
            return -1;
        }
    } else if (tokens->tokens[first].kind == TOKEN_IDENT
               || tokens->tokens[first].kind == TOKEN_LITERAL) {
        parser->current = csane_tokens_next(&parser->view, first);
    } else {
        return -1;
    }

    while (parser->current < parser->end) {
        int32 index = parser->current;
        if (csane_layout_is(tokens, index, SL("("))
            || csane_layout_is(tokens, index, SL("["))) {
            close = csane_tokens_match(&parser->view, index);
            if (close <= index || close >= parser->end) {
                return -1;
            }

            parser->current = csane_tokens_next(&parser->view, close);
        } else if (csane_layout_is(tokens, index, SL("."))
                   || csane_layout_is(tokens, index, SL("->"))) {
            int32 field = csane_tokens_next(&parser->view, index);
            if (field >= parser->end
                || tokens->tokens[field].kind != TOKEN_IDENT) {
                return -1;
            }

            parser->current = csane_tokens_next(&parser->view, field);
        } else {
            break;
        }
    }
    return first;
}

static int32
csane_layout_arith_expression(CsaneArithParser *parser, int32 precedence,
                              int32 depth) {
    int32 first = csane_layout_arith_operand(parser, depth);

    if (first < 0) {
        return -1;
    }

    while (parser->current < parser->end) {
        int32 right;
        int32 rank;
        int32 index = parser->current;
        Token *token = &parser->view.tokens->tokens[index];
        int32 in_result_precedence;
        do {
            if (TOKEN_IS(token, "+") || TOKEN_IS(token, "-")) {
                in_result_precedence = 1;
                break;
            }
            if (TOKEN_IS(token, "*") || TOKEN_IS(token, "/")
                || TOKEN_IS(token, "%")) {
                in_result_precedence = 2;
                break;
            }
            in_result_precedence = 0;
        } while (false);
        rank = in_result_precedence;
        if (rank < precedence) {
            break;
        }
        parser->current = csane_tokens_next(&parser->view, index);
        right = parser->current;
        if (right >= parser->end) {
            return -1;
        }

        {
            CsaneArithParser *in_parser = parser;
            int32 in_anchor = first;

            Tokenization *tokens = in_parser->view.tokens;
            int32 previous = csane_tokens_previous(&in_parser->view, index);
            SourceLocation op = tokenization_token_location(tokens, index);
            SourceLocation start = tokenization_token_location(tokens,
                                                               in_anchor);
            SourceLocation operand = tokenization_token_location(tokens, right);

            if (op.line < operand.line) {
                ARRAY_PUSH(in_parser->findings,
                           ((CsaneArithFinding){index, false}));
            }
            if (previous >= in_parser->view.range.first
                && op.line > tokenization_token_location(tokens, previous).line
                && op.column != start.column) {
                ARRAY_PUSH(in_parser->findings,
                           ((CsaneArithFinding){index, true}));
            }
        }
        if (csane_layout_arith_expression(parser, rank + 1, depth + 1) < 0) {
            return -1;
        }
    }
    return first;
}

/* Check a bounded arithmetic expression and issue findings only after the
 * entire expression has parsed successfully. */
static void
csane_layout_arith_check(CsaneFile *file, CsaneTokenView *view) {
    CsaneArithParser parser = {0};

    parser.view = *view;
    parser.current = csane_tokens_next(view, view->range.first - 1);
    parser.end = view->range.end;
    if (parser.current < parser.end
        && csane_layout_arith_expression(&parser, 1, 0) >= 0
        && parser.current == parser.end) {
        for (int32 i = 0; i < ARRAY_LEN(parser.findings); i += 1) {
            CsaneArithFinding *finding = &parser.findings[i];
            if (finding->alignment) {
                csane_rule_issue(file,
                                 file->tokens->tokens[finding->token].offset,
                                 SL("FMT-ARITH-ALIGN"),
                                 "arithmetic operator must align with "
                                 "its precedence group");
            } else {
                csane_rule_issue(file,
                                 file->tokens->tokens[finding->token].offset,
                                 SL("FMT-ARITH-WRAP"),
                                 "break before arithmetic operator, "
                                 "not after it");
            }
        }
    }
    ARRAY_FREE(parser.findings);
    return;
}

static void
csane_layout_trailing_comma_check(CsaneFile *file, int32 in_open) {
    Tokenization *tokens = file->tokens;
    int32 region = csane_regions_at_token(file->regions, in_open);
    CsaneTokenView view;
    int32 equal;
    int32 close;
    int32 last;
    int32 elements = 1;
    bool array = false;
    SourceLocation open_loc;
    SourceLocation close_loc;

    if (region < 0
        || !csane_tokens_view(&view, tokens,
                              csane_rt_tokens(file, region))) {
        return;
    }

    equal = csane_tokens_previous(&view, in_open);
    if (equal < view.range.first
        || !TOKEN_IS(&tokens->tokens[equal], "=")) {
        return;
    }

    close = csane_tokens_match(&view, in_open);
    if (close < 0
        || csane_layout_zero_initializer(tokens, &view, in_open, close)) {
        return;
    }

    last = csane_tokens_previous(&view, close);
    if (last <= in_open || TOKEN_IS(&tokens->tokens[last], ",")) {
        return;
    }

    for (int32 i = csane_tokens_previous(&view, equal);
         i >= view.range.first; i = csane_tokens_previous(&view, i)) {
        if (TOKEN_IS(&tokens->tokens[i], ";")
            || TOKEN_IS(&tokens->tokens[i], "{")
            || TOKEN_IS(&tokens->tokens[i], "}")) {
            break;
        }
        if (TOKEN_IS(&tokens->tokens[i], "]")) {
            array = true;
            break;
        }
    }
    if (array) {
        for (int32 i = csane_tokens_next(&view, in_open); i < close;
             i = csane_tokens_next(&view, i)) {
            if (TOKEN_IS(&tokens->tokens[i], ",")) {
                elements += 1;
            } else if (TOKEN_IS(&tokens->tokens[i], "(")
                       || TOKEN_IS(&tokens->tokens[i], "[")
                       || TOKEN_IS(&tokens->tokens[i], "{")) {
                int32 match = csane_tokens_match(&view, i);
                if (match > i && match < close) {
                    i = match;
                }
            }
        }
    }
    open_loc = tokenization_token_location(tokens, in_open);
    close_loc = tokenization_token_location(tokens, close);
    if ((array && elements >= 4)
        || (!array && open_loc.line != close_loc.line)) {
        csane_rule_issue(file, tokens->tokens[last].offset,
                         SL("FMT-TRAILING-COMMA"),
                         "initializer requires a trailing comma");
    }
    return;
}

static void
csane_layout_designated_initializer_check(CsaneFile *file, int32 in_open) {
    Tokenization *tokens = file->tokens;
    int32 region = csane_regions_at_token(file->regions, in_open);
    CsaneTokenView view;
    int32 close;
    int32 first;
    int32 last;
    SourceLocation start;
    SourceLocation end;
    SourceLocation member;
    SourceLocation previous;
    bool designator = false;

    if (region < 0 || !csane_layout_code(file, in_open)
        || file->regions->items[region].kind != CSANE_REGION_CODE
        || !csane_tokens_view(&view, tokens, csane_rt_tokens(file, region))) {
        return;
    }

    close = csane_tokens_match(&view, in_open);
    if (close < 0
        || csane_layout_zero_initializer(tokens, &view, in_open, close)) {
        return;
    }

    for (int32 i = csane_tokens_next(&view, in_open); i < close;
         i = csane_tokens_next(&view, i)) {
        if (TOKEN_IS(&tokens->tokens[i], ".")) {
            int32 before = csane_tokens_previous(&view, i);
            int32 field = csane_tokens_next(&view, i);
            int32 equal = csane_tokens_next(&view, field);
            if ((before == in_open || TOKEN_IS(&tokens->tokens[before], ","))
                && field < close && equal < close
                && tokens->tokens[field].kind == TOKEN_IDENT
                && TOKEN_IS(&tokens->tokens[equal], "=")) {
                designator = true;
                break;
            }
        }
        if (TOKEN_IS(&tokens->tokens[i], "(")
            || TOKEN_IS(&tokens->tokens[i], "[")
            || TOKEN_IS(&tokens->tokens[i], "{")) {
            int32 match = csane_tokens_match(&view, i);
            if (match < 0 || match >= close) {
                return;
            }

            i = match;
        }
    }
    if (!designator) {
        return;
    }

    first = csane_tokens_next(&view, in_open);
    last = csane_tokens_previous(&view, close);
    start = tokenization_token_location(tokens, in_open);
    end = tokenization_token_location(tokens, close);
    member = tokenization_token_location(tokens, first);
    previous = tokenization_token_location(tokens, last);

    if (start.line == end.line) {
        CsaneTokenView members;
        TokenRange content = {in_open + 1, close};
        if (csane_tokens_subview(&members, &view, content)) {
            int32 comma = csane_tokens_top_level(&members, in_open, SL(","));
            if (comma >= 0
                && (comma == close
                    || csane_tokens_next(&members, comma) == close)) {
                return;
            }
        }
    }
    if (start.line == member.line || end.line == previous.line) {
        csane_rule_issue(file, tokens->tokens[in_open].offset,
                         SL("FMT-STRUCT-INITIALIZER"),
                         "put designated struct initializer members and "
                         "braces on separate lines");
    }
    return;
}

static int32
csane_layout_ternary_next(CsaneTokenView *view, int32 index) {
    Tokenization *tokens = view->tokens;
    int32 next = csane_tokens_next(view, index);

    while (next < view->range.end && csane_layout_is(tokens, next, SL("\\"))) {
        next = csane_tokens_next(view, next);
    }
    return next;
}

static int32
csane_layout_ternary_prev(CsaneTokenView *view, int32 index) {
    Tokenization *tokens = view->tokens;
    int32 previous = csane_tokens_previous(view, index);

    while (previous >= view->range.first
           && csane_layout_is(tokens, previous, SL("\\"))) {
        previous = csane_tokens_previous(view, previous);
    }
    return previous;
}

static int32
csane_layout_compound_literal_start(CsaneFile *file, CsaneTokenView *view,
                                    int32 close_brace) {
    Tokenization *tokens = view->tokens;
    int32 open_brace = csane_tokens_match(view, close_brace);
    int32 cast_close;

    if (open_brace < view->range.first) {
        return -1;
    }

    cast_close = csane_layout_ternary_prev(view, open_brace);
    if (cast_close < view->range.first
        || !csane_layout_is(tokens, cast_close, SL(")"))
        || !csane_layout_cast(file, view, cast_close)) {
        return -1;
    }
    return csane_tokens_match(view, cast_close);
}

/* Extract the condition start, matching ':' and (optionally) false-branch end
 * of the ternary operator at `question` within `view`. */
static bool
csane_layout_ternary_bounds(CsaneFile *file, CsaneTokenView *view,
                            int32 question, int32 *cond_start_out,
                            int32 *colon_out, int32 *false_end_out) {
    Tokenization *tokens = file->tokens;
    int32 colon = -1;
    int32 nested = 0;
    int32 cond_start = -1;
    bool expect_operand = true;
    int32 cur;
    int32 false_end = -1;
    int32 nested_false = 0;

    for (int32 i = csane_layout_ternary_next(view, question);
         i < view->range.end;) {
        Token *token = &tokens->tokens[i];
        if (TOKEN_IS(token, "(") || TOKEN_IS(token, "[")
            || TOKEN_IS(token, "{")) {
            int32 close = csane_tokens_match(view, i);
            if (close <= i || close >= view->range.end) {
                return false;
            }

            i = csane_layout_ternary_next(view, close);
            continue;
        }
        if (TOKEN_IS(token, ")") || TOKEN_IS(token, "]")
            || TOKEN_IS(token, "}") || TOKEN_IS(token, ";")) {
            return false;
        }

        if (TOKEN_IS(token, "?")) {
            nested += 1;
        } else if (TOKEN_IS(token, ":")) {
            if (nested == 0) {
                colon = i;
                break;
            }
            nested -= 1;
        }
        i = csane_layout_ternary_next(view, i);
    }
    if (colon < 0) {
        return false;
    }

    cur = csane_layout_ternary_prev(view, question);
    while (cur >= view->range.first) {
        Token *token = &tokens->tokens[cur];
        int32 prev;
        Token *prev_token;

        if (expect_operand) {
            if (TOKEN_IS(token, ")") || TOKEN_IS(token, "]")) {
                int32 open = csane_tokens_match(view, cur);
                if (open < view->range.first) {
                    return false;
                }

                cond_start = open;
                cur = open;
                expect_operand = false;
                continue;
            }
            if (TOKEN_IS(token, "}")) {
                int32 open = csane_layout_compound_literal_start(file, view,
                                                                 cur);
                if (open < view->range.first) {
                    return false;
                }

                cond_start = open;
                cur = open;
                expect_operand = false;
                continue;
            }
            if (TOKEN_IS(token, "++") || TOKEN_IS(token, "--")) {
                cond_start = cur;
                cur = csane_layout_ternary_prev(view, cur);
                continue;
            }
            if (token->kind == TOKEN_LITERAL
                || (token->kind == TOKEN_IDENT
                    && !csane_layout_keyword(token))) {
                cond_start = cur;
                expect_operand = false;
                continue;
            }
            return false;
        }

        prev = csane_layout_ternary_prev(view, cur);
        if (prev < view->range.first) {
            break;
        }
        prev_token = &tokens->tokens[prev];
        if (csane_string_literal_token(token)
            && csane_string_literal_token(prev_token)) {
            cond_start = prev;
            cur = prev;
            continue;
        }
        if (TOKEN_IS(token, "(") || TOKEN_IS(token, "[")) {
            if (TOKEN_IS(prev_token, "sizeof")
                || TOKEN_IS(prev_token, "_Alignof")
                || TOKEN_IS(prev_token, "_Generic")
                || (prev_token->kind == TOKEN_IDENT
                    && !csane_layout_keyword(prev_token))) {
                cond_start = prev;
                cur = prev;
                continue;
            }
            if ((TOKEN_IS(prev_token, ")")
                 && !csane_layout_control_close(view, prev))
                || TOKEN_IS(prev_token, "]")) {
                int32 open = csane_tokens_match(view, prev);
                if (open < view->range.first) {
                    return false;
                }

                cond_start = open;
                cur = open;
                continue;
            }
            if (TOKEN_IS(prev_token, "}")) {
                int32 open = csane_layout_compound_literal_start(file, view,
                                                                 prev);
                if (open < view->range.first) {
                    break;
                }
                cond_start = open;
                cur = open;
                continue;
            }
        }
        if (token->kind == TOKEN_IDENT
            && (TOKEN_IS(prev_token, ".") || TOKEN_IS(prev_token, "->"))) {
            cur = csane_layout_ternary_prev(view, prev);
            expect_operand = true;
            continue;
        }
        if (TOKEN_IS(prev_token, "!") || TOKEN_IS(prev_token, "~")
            || TOKEN_IS(prev_token, "++") || TOKEN_IS(prev_token, "--")
            || TOKEN_IS(prev_token, "sizeof")
            || TOKEN_IS(prev_token, "_Alignof")) {
            cond_start = prev;
            cur = prev;
            continue;
        }
        if (TOKEN_IS(prev_token, ")")) {
            int32 open;
            if (!csane_layout_cast(file, view, prev)) {
                break;
            }
            open = csane_tokens_match(view, prev);
            if (open < view->range.first) {
                return false;
            }

            cond_start = open;
            cur = open;
            continue;
        }
        if (TOKEN_IS(prev_token, "+") || TOKEN_IS(prev_token, "-")
            || TOKEN_IS(prev_token, "*") || TOKEN_IS(prev_token, "&")) {
            int32 before = csane_layout_ternary_prev(view, prev);
            bool unary = before < view->range.first
                         || !csane_layout_operand_end(&tokens->tokens[before])
                         || csane_layout_control_close(view, before)
                         || (csane_layout_is(tokens, before, SL(")"))
                             && csane_layout_cast(file, view, before));
            if (unary) {
                cond_start = prev;
                cur = prev;
                continue;
            }
            cur = before;
            expect_operand = true;
            continue;
        }
        if (TOKEN_IS(prev_token, "/") || TOKEN_IS(prev_token, "%")
            || TOKEN_IS(prev_token, "<<") || TOKEN_IS(prev_token, ">>")
            || TOKEN_IS(prev_token, "<") || TOKEN_IS(prev_token, "<=")
            || TOKEN_IS(prev_token, ">") || TOKEN_IS(prev_token, ">=")
            || TOKEN_IS(prev_token, "==") || TOKEN_IS(prev_token, "!=")
            || TOKEN_IS(prev_token, "^") || TOKEN_IS(prev_token, "|")
            || TOKEN_IS(prev_token, "&&") || TOKEN_IS(prev_token, "||")
            || TOKEN_IS(prev_token, "##")) {
            cur = csane_layout_ternary_prev(view, prev);
            expect_operand = true;
            continue;
        }
        break;
    }
    if (expect_operand || cond_start < 0) {
        return false;
    }

    if (false_end_out) {
        for (int32 i = csane_layout_ternary_next(view, colon);
             i < view->range.end;) {
            Token *token = &tokens->tokens[i];
            bool assign = false;
            if (TOKEN_IS(token, "(") || TOKEN_IS(token, "[")) {
                int32 close = csane_tokens_match(view, i);
                if (close <= i || close >= view->range.end) {
                    return false;
                }

                false_end = close;
                i = csane_layout_ternary_next(view, close);
                continue;
            }
            if (TOKEN_IS(token, "{")) {
                int32 close;
                if (false_end < 0
                    || !csane_layout_is(tokens, false_end, SL(")"))) {
                    break;
                }
                close = csane_tokens_match(view, i);
                if (close <= i || close >= view->range.end) {
                    return false;
                }

                false_end = close;
                i = csane_layout_ternary_next(view, close);
                continue;
            }
            if (TOKEN_IS(token, ")") || TOKEN_IS(token, "]")
                || TOKEN_IS(token, "}") || TOKEN_IS(token, ";")
                || TOKEN_IS(token, ",")) {
                break;
            }
            for (int32 j = 0; j < LENGTH(csane_layout_assignments); j += 1) {
                StrFlex16 *word = csane_layout_assignments[j];
                if (TOKEN_IS(token, word->data, word->len)) {
                    assign = true;
                    break;
                }
            }
            if (assign) {
                break;
            }
            if (TOKEN_IS(token, "?")) {
                nested_false += 1;
                false_end = i;
                i = csane_layout_ternary_next(view, i);
                continue;
            }
            if (TOKEN_IS(token, ":")) {
                if (nested_false == 0) {
                    break;
                }
                nested_false -= 1;
                false_end = i;
                i = csane_layout_ternary_next(view, i);
                continue;
            }
            if (token->kind == TOKEN_IDENT && csane_layout_keyword(token)
                && !TOKEN_IS(token, "sizeof")
                && !TOKEN_IS(token, "_Alignof")
                && !TOKEN_IS(token, "_Generic")) {
                break;
            }
            false_end = i;
            i = csane_layout_ternary_next(view, i);
        }
        if (nested_false != 0 || false_end < 0) {
            return false;
        }

        *false_end_out = false_end;
    }

    *cond_start_out = cond_start;
    *colon_out = colon;
    return true;
}

/* A ternary expression must either fit entirely on a single line or place '?'
 * and ':' on separate lines aligned in the same column. */
static void
csane_layout_ternary_check(CsaneFile *file, int32 question) {
    Tokenization *tokens = file->tokens;
    int32 region;
    CsaneTokenView view;
    int32 cond_start = -1;
    int32 colon = -1;
    int32 false_end = -1;
    int32 prev_colon;
    SourceLocation start_loc;
    SourceLocation q_loc;
    SourceLocation c_loc;
    SourceLocation end_loc;
    bool aligned;

    if (!csane_layout_code(file, question)
        && (file->preprocessor->token_roles == NULL
            || file->preprocessor->token_roles[question]
               != C_PP_TOKEN_MACRO_REPLACEMENT)) {
        return;
    }

    region = csane_regions_at_token(file->regions, question);
    if (region < 0
        || !csane_tokens_view(&view, tokens, csane_rt_tokens(file, region))
        || !csane_layout_ternary_bounds(file, &view, question,
                                        &cond_start, &colon, &false_end)) {
        return;
    }

    start_loc = tokenization_token_location(tokens, cond_start);
    q_loc = tokenization_token_location(tokens, question);
    c_loc = tokenization_token_location(tokens, colon);
    end_loc = tokenization_token_location(tokens, false_end);
    if (start_loc.line == end_loc.line) {
        return;
    }

    prev_colon = csane_layout_ternary_prev(&view, colon);
    aligned = q_loc.line != c_loc.line
              && q_loc.column == c_loc.column
              && prev_colon >= view.range.first
              && tokenization_token_location(tokens, prev_colon).line
                 < c_loc.line;
    if (!aligned) {
        csane_rule_issue(file, tokens->tokens[colon].offset,
                         SL("FMT-TERNARY-ALIGN"),
                         "align ternary ':' with '?' on its own line");
    }
    if (csane_layout_code(file, question)
        && csane_wrap_safe(file, cond_start, false_end, false)) {
        int32 start = tokens->tokens[cond_start].offset;
        int32 end = tokenization_physical_line_end_offset(tokens, end_loc.line);
        int32 width;

        while (start > 0 && tokens->text[start - 1] != '\n') {
            start -= 1;
        }
        while (end > start && (tokens->text[end - 1] == '\n'
                               || tokens->text[end - 1] == '\r')) {
            end -= 1;
        }
        width = csane_wrap_flat_length(tokens->text, start, end,
                                       file->column_limit);
        if (width >= 0 && (file->column_limit <= 0
                           || width <= file->column_limit)) {
            csane_rule_issue(file, tokens->tokens[question].offset,
                             SL("FMT-TERNARY-WRAP"),
                             "ternary expression fits on one line but is "
                             "split across multiple lines");
        }
    }
    return;
}

typedef struct CsaneTernaryEntry {
    int32 question;
    int32 region;
    int32 first;
    int32 last;
    TokenRange condition;
} CsaneTernaryEntry;

static bool
csane_layout_tokens_equal(Tokenization *tokens, TokenRange a, TokenRange b) {
    CsaneTokenView va;
    CsaneTokenView vb;
    int32 ia;
    int32 ib;
    bool any = false;

    if (!csane_tokens_view(&va, tokens, a)
        || !csane_tokens_view(&vb, tokens, b)) {
        return false;
    }

    ia = csane_layout_ternary_next(&va, va.range.first - 1);
    ib = csane_layout_ternary_next(&vb, vb.range.first - 1);
    while (ia < va.range.end && ib < vb.range.end) {
        Token *ta = &tokens->tokens[ia];
        Token *tb = &tokens->tokens[ib];
        if (ta->kind != tb->kind || ta->len != tb->len
            || memcmp64(ta->text, tb->text, ta->len) != 0) {
            return false;
        }

        any = true;
        ia = csane_layout_ternary_next(&va, ia);
        ib = csane_layout_ternary_next(&vb, ib);
    }
    return any && ia >= va.range.end && ib >= vb.range.end;
}

static bool
csane_layout_cond_contains_seq(Tokenization *tokens, TokenRange cond,
                               TokenRange seq) {
    CsaneTokenView vc;
    CsaneTokenView vs;
    int32 first_s;
    int32 prev = -1;

    if (!csane_tokens_view(&vc, tokens, cond)
        || !csane_tokens_view(&vs, tokens, seq)) {
        return false;
    }

    first_s = csane_layout_ternary_next(&vs, vs.range.first - 1);
    if (first_s >= vs.range.end) {
        return false;
    }

    for (int32 i = csane_layout_ternary_next(&vc, vc.range.first - 1);
         i < vc.range.end; i = csane_layout_ternary_next(&vc, i)) {
        bool member = prev >= 0
                      && (csane_layout_is(tokens, prev, SL("."))
                          || csane_layout_is(tokens, prev, SL("->")));
        if (!member) {
            int32 ic = i;
            int32 is = first_s;
            while (ic < vc.range.end && is < vs.range.end) {
                Token *tc = &tokens->tokens[ic];
                Token *ts = &tokens->tokens[is];
                if (tc->kind != ts->kind || tc->len != ts->len
                    || memcmp64(tc->text, ts->text, tc->len) != 0) {
                    break;
                }
                ic = csane_layout_ternary_next(&vc, ic);
                is = csane_layout_ternary_next(&vs, is);
            }
            if (is >= vs.range.end) {
                return true;
            }
        }
        prev = i;
    }
    return false;
}

static bool
csane_layout_ternary_mutated(CsaneFile *file, TokenRange stmt_range,
                             TokenRange cond) {
    Tokenization *tokens = file->tokens;
    CsaneTokenView view;

    if (!csane_tokens_view(&view, tokens, stmt_range)) {
        return false;
    }

    for (int32 i = csane_layout_ternary_next(&view, view.range.first - 1);
         i < view.range.end; i = csane_layout_ternary_next(&view, i)) {
        Token *token = &tokens->tokens[i];
        bool assign = false;
        int32 cur;
        int32 lhs_first;
        bool deref = false;

        if (TOKEN_IS(token, "++") || TOKEN_IS(token, "--")) {
            int32 before = csane_layout_ternary_prev(&view, i);
            int32 after = csane_layout_ternary_next(&view, i);
            if (before >= view.range.first
                && tokens->tokens[before].kind == TOKEN_IDENT) {
                TokenRange seq = {before, before + 1};
                if (csane_layout_cond_contains_seq(tokens, cond, seq)) {
                    return true;
                }
            }
            if (after < view.range.end
                && tokens->tokens[after].kind == TOKEN_IDENT) {
                TokenRange seq = {after, after + 1};
                if (csane_layout_cond_contains_seq(tokens, cond, seq)) {
                    return true;
                }
            }
            continue;
        }
        for (int32 j = 0; j < LENGTH(csane_layout_assignments); j += 1) {
            StrFlex16 *word = csane_layout_assignments[j];
            if (TOKEN_IS(token, word->data, word->len)) {
                assign = true;
                break;
            }
        }
        if (!assign) {
            continue;
        }
        cur = csane_layout_ternary_prev(&view, i);
        if (cur < view.range.first) {
            continue;
        }
        lhs_first = cur;
        for (;;) {
            Token *ct = &tokens->tokens[cur];
            int32 prev;
            if (TOKEN_IS(ct, "]") || TOKEN_IS(ct, ")")) {
                int32 open = csane_tokens_match(&view, cur);
                if (open < view.range.first) {
                    break;
                }
                if (TOKEN_IS(ct, ")")) {
                    int32 inside = csane_layout_ternary_next(&view, open);
                    if (inside < cur && csane_layout_is(tokens, inside,
                                                        SL("*"))) {
                        deref = true;
                    }
                }
                lhs_first = open;
                cur = open;
            } else if (ct->kind == TOKEN_IDENT && !csane_layout_keyword(ct)) {
                lhs_first = cur;
            } else {
                break;
            }
            prev = csane_layout_ternary_prev(&view, cur);
            if (prev < view.range.first) {
                break;
            }
            if (csane_layout_is(tokens, prev, SL("."))
                || csane_layout_is(tokens, prev, SL("->"))) {
                cur = csane_layout_ternary_prev(&view, prev);
                if (cur < view.range.first) {
                    break;
                }
                continue;
            }
            if (csane_layout_is(tokens, prev, SL("*"))) {
                deref = true;
                lhs_first = prev;
                cur = prev;
                continue;
            }
            if ((TOKEN_IS(ct, "]") || TOKEN_IS(ct, ")"))
                && ((tokens->tokens[prev].kind == TOKEN_IDENT
                     && !csane_layout_keyword(&tokens->tokens[prev]))
                    || csane_layout_is(tokens, prev, SL("]"))
                    || csane_layout_is(tokens, prev, SL(")")))) {
                cur = prev;
                continue;
            }
            break;
        }
        if (!deref) {
            if (csane_layout_cond_contains_seq(tokens, cond,
                                               (TokenRange){lhs_first, i})) {
                return true;
            }

            continue;
        }
        {
            CsaneTokenView lhs_view;
            if (csane_tokens_view(&lhs_view, tokens,
                                  (TokenRange){lhs_first, i})) {
                int32 prev = -1;
                for (int32 k = csane_layout_ternary_next(&lhs_view,
                                                         lhs_first - 1);
                     k < i; k = csane_layout_ternary_next(&lhs_view, k)) {
                    Token *kt = &tokens->tokens[k];
                    bool member = prev >= 0
                                  && (csane_layout_is(tokens, prev, SL("."))
                                      || csane_layout_is(tokens, prev,
                                                         SL("->")));
                    if (!member && kt->kind == TOKEN_IDENT
                        && !csane_layout_keyword(kt)) {
                        TokenRange seq = {k, k + 1};
                        if (csane_layout_cond_contains_seq(tokens, cond, seq)) {
                            return true;
                        }
                    }
                    prev = k;
                }
            }
        }
    }
    return false;
}

static int32
csane_layout_ternary_collect(CsaneFile *file, TokenRange range,
                             CsaneTernaryEntry *out, int32 capacity) {
    Tokenization *tokens = file->tokens;
    int32 count = 0;

    for (int32 i = range.first; i < range.end && count < capacity; i += 1) {
        int32 region;
        CsaneTokenView view;
        int32 cond_start = -1;
        int32 colon = -1;
        int32 false_end = -1;
        TokenRange cond;

        if (!TOKEN_IS(&tokens->tokens[i], "?") || !csane_layout_code(file, i)) {
            continue;
        }
        region = csane_regions_at_token(file->regions, i);
        if (region < 0
            || !csane_tokens_view(&view, tokens, csane_rt_tokens(file, region))
            || !csane_layout_ternary_bounds(file, &view, i, &cond_start,
                                            &colon, &false_end)) {
            continue;
        }
        cond = csane_tokens_unwrap(&view, (TokenRange){cond_start, i});
        out[count] = (CsaneTernaryEntry){i, region, cond_start, false_end,
                                         cond};
        count += 1;
    }
    return count;
}

static void
csane_layout_ternary_report(CsaneFile *file, int32 question, int32 **reported,
                            char *code, int32 code_len, char *message) {
    for (int32 i = 0; i < ARRAY_LEN(*reported); i += 1) {
        if ((*reported)[i] == question) {
            return;
        }
    }
    ARRAY_PUSH(*reported, question);
    csane_rule_issue(file, file->tokens->tokens[question].offset,
                     code, code_len, message);
    return;
}

static TokenRange
csane_layout_stmt_expr_range(CsaneStatement *stmt) {
    if (stmt->kind == CSANE_STMT_SIMPLE) {
        return stmt->tokens;
    }
    if (stmt->header.end > stmt->header.first) {
        return stmt->header;
    }
    return (TokenRange){0};
}

static void
csane_layout_ternary_step(CsaneFile *file, CsaneStatement *stmt,
                          CsaneStatement **prev_stmt,
                          CsaneTernaryEntry *prev, int32 *prev_count,
                          int32 **reported) {
    TokenRange range = csane_layout_stmt_expr_range(stmt);
    CsaneTernaryEntry curr[32];
    int32 curr_count = 0;

    if (range.end > range.first) {
        curr_count = csane_layout_ternary_collect(file, range,
                                                  curr, LENGTH(curr));
    }
    if (*prev_count > 0 && curr_count > 0 && *prev_stmt) {
        for (int32 c = 0; c < curr_count; c += 1) {
            for (int32 p = 0; p < *prev_count; p += 1) {
                if (prev[p].region == curr[c].region
                    && csane_layout_tokens_equal(file->tokens,
                                                 prev[p].condition,
                                                 curr[c].condition)
                    && !csane_layout_ternary_mutated(file,
                                                     (*prev_stmt)->tokens,
                                                     prev[p].condition)) {
                    csane_layout_ternary_report(file, curr[c].question,
                                                reported,
                                                SL("STYLE-TERNARY-SAME-COND"),
                                                "duplicate ternary condition; "
                                                "use an if-else statement "
                                                "instead");
                    break;
                }
            }
        }
    }
    if (stmt->kind == CSANE_STMT_SIMPLE && curr_count > 0) {
        memcpy64(prev, curr, curr_count*SIZEOF(*curr));
        *prev_count = curr_count;
        *prev_stmt = stmt;
    } else {
        *prev_count = 0;
        *prev_stmt = NULL;
    }
    return;
}

/* Whether the line starting at pos is a #define directive. */
static bool
csane_layout_define_line(char *text, int32 text_len, int32 pos) {
    while (pos < text_len && char_is_horizontal_space(text[pos])) {
        pos += 1;
    }
    if (pos >= text_len || text[pos] != '#') {
        return false;
    }

    pos += 1;
    while (pos < text_len && char_is_horizontal_space(text[pos])) {
        pos += 1;
    }
    if (!BEGINS_WITH(text + pos, text_len - pos, "define")) {
        return false;
    }

    pos += 6; /* Length of "define". */
    return pos < text_len && char_is_horizontal_space(text[pos]);
}

void
csane_layout_check(CsaneFile *file) {
    if (file->is_ryu || csane_layout_generated(file->path, file->path_len)) {
        return;
    }

    for (int32 i = 0; i < ARRAY_LEN(file->tokens->tokens); i += 1) {
        Token *outer_op = &file->tokens->tokens[i];
        enum CsaneLayoutOperator kind = CSANE_LAYOUT_SKIP;
        if (outer_op->kind == TOKEN_OPERATOR) {
            kind = csane_layout_classify(file, i);
        }
        if (TOKEN_IS(outer_op, "?")) {
            csane_layout_ternary_check(file, i);
        }
        do {
            int32 in_idx = i;

            Tokenization *tokens = file->tokens;
            Token *first = &tokens->tokens[in_idx];
            int32 next;
            enum CPreprocTokenRole role = C_PP_TOKEN_CODE;
            SourceLocation a;
            SourceLocation b;

            if (!TOKEN_IS(first, "{") && !TOKEN_IS(first, "}")) {
                break;
            }
            if (file->preprocessor->token_roles != NULL) {
                role = file->preprocessor->token_roles[in_idx];
                if (role != C_PP_TOKEN_CODE
                    && role != C_PP_TOKEN_MACRO_REPLACEMENT) {
                    break;
                }
            }
            next = tokenization_next_significant(tokens, in_idx);
            if (next >= ARRAY_LEN(tokens->tokens)) {
                break;
            }
            if (TOKEN_IS(first, "{")) {
                if (!TOKEN_IS(&tokens->tokens[next], "{")) {
                    break;
                }
            } else if (!TOKEN_IS(&tokens->tokens[next], "}")) {
                break;
            }
            if (file->preprocessor->token_roles != NULL) {
                if (file->preprocessor->token_roles[next] != role) {
                    break;
                }
                if (role == C_PP_TOKEN_MACRO_REPLACEMENT) {
                    if (file->preprocessor->token_directives[in_idx]
                        != file->preprocessor->token_directives[next]) {
                        break;
                    }
                }
            }
            a = tokenization_token_location(tokens, in_idx);
            b = tokenization_token_location(tokens, next);
            if (a.line == b.line) {
                csane_rule_issue(file, tokens->tokens[next].offset,
                                 SL("FMT-NESTED-BRACES"),
                                 "put consecutive braces on separate lines "
                                 "with nesting indentation");
            }
        } while (false);
        do {
            CsaneFile *in_file = file;
            int32 in_idx = i;

            Tokenization *tokens = in_file->tokens;
            int32 region;
            CsaneTokenView view;
            int32 before;
            int32 first;
            int32 close;
            SourceLocation start;
            SourceLocation argument;

            if (!csane_layout_is(tokens, in_idx, SL("["))
                || (!csane_layout_code(in_file, in_idx)
                    && (in_file->preprocessor->token_roles == NULL
                        || in_file->preprocessor->token_roles[in_idx]
                           != C_PP_TOKEN_MACRO_REPLACEMENT))) {
                break;
            }
            region = csane_regions_at_token(in_file->regions, in_idx);
            if (region < 0
                || !csane_tokens_view(&view, tokens,
                                      csane_rt_tokens(in_file, region))) {
                break;
            }
            before = csane_tokens_previous(&view, in_idx);
            if (before < view.range.first
                || (tokens->tokens[before].kind != TOKEN_IDENT
                    && !csane_layout_is(tokens, before, SL(")"))
                    && !csane_layout_is(tokens, before, SL("]")))) {
                break;
            }
            close = csane_tokens_match(&view, in_idx);
            first = csane_tokens_next(&view, in_idx);
            /* Macro continuation backslashes are source tokens, not indices. */
            if (in_file->preprocessor->token_roles != NULL
                && in_file->preprocessor->token_roles[in_idx]
                   == C_PP_TOKEN_MACRO_REPLACEMENT) {
                while (first < close
                       && csane_layout_is(tokens, first, SL("\\"))) {
                    first = csane_tokens_next(&view, first);
                }
            }
            if (close <= first || first >= view.range.end
                || csane_layout_is(tokens, first, SL("["))
                || csane_layout_array_declaration(in_file, &view,
                                                  in_idx, before)
                || csane_layout_array_declaration_list(in_file, &view,
                                                       in_idx)) {
                break;
            }
            start = tokenization_token_location(tokens, in_idx);
            argument = tokenization_token_location(tokens, first);
            if (start.line != argument.line) {
                csane_rule_issue(in_file, tokens->tokens[in_idx].offset,
                                 SL("FMT-ARRAY-FIRST"),
                                 "array index must begin on the opening "
                                 "bracket's line");
                break;
            }
            csane_layout_array_alignment_check(in_file, &view, first, close);
            if (csane_layout_code(in_file, in_idx)) {
                csane_layout_array_wrap_check(in_file, &view, in_idx, close);
            }
        } while (false);
        do {
            Tokenization *tokens = file->tokens;
            CsaneTokenView view;
            int32 region;
            int32 name;
            int32 count;
            TokenRange args[128];
            enum CsaneLocalKind local_kind;

            if (!csane_layout_is(tokens, i, SL("("))
                || !csane_layout_code(file, i)) {
                break;
            }
            region = csane_regions_at_token(file->regions, i);
            if (region < 0
                || !csane_tokens_view(&view, tokens,
                                      csane_rt_tokens(file, region))) {
                break;
            }
            name = csane_tokens_previous(&view, i);
            if (name < view.range.first
                || tokens->tokens[name].kind != TOKEN_IDENT
                || csane_layout_keyword(&tokens->tokens[name])) {
                break;
            }
            local_kind = csane_classify_invocation(tokens, view.range, name);
            if (local_kind != CSANE_LOCAL_CALL
                && local_kind != CSANE_LOCAL_MACRO_INVOCATION) {
                break;
            }
            if (file->layout_top_idx != NULL
                && i < ARRAY_LEN(file->layout_top_idx)) {
                int32 item = file->layout_top_idx[i];
                if (item >= 0
                    && (file->toplevel->items[item].kind
                        == CSANE_TOP_FUNCTION_DEFINITION
                        || file->toplevel->items[item].kind
                           == CSANE_TOP_FUNCTION_DECLARATION)
                    && file->toplevel->items[item].name_token == name) {
                    break;
                }
            }
            count = csane_tokens_arguments(&view, i, args, LENGTH(args));
            if (count < 1) {
                break;
            }
            for (int32 j = 0; j < count; j += 1) {
                CsaneTokenView argument;

                if (csane_tokens_subview(&argument, &view, args[j])) {
                    csane_layout_arith_check(file, &argument);
                }
            }
        } while (false);
        do {
            int32 _i37_equal = i;

            Tokenization *tokens = file->tokens;
            TokenRange statement = {0};
            CsaneTokenView view;
            int32 region;
            int32 before;
            int32 first;
            int32 semicolon;

            if (kind != CSANE_LAYOUT_ASSIGN) {
                goto _i37_done;
            }
            if (file->layout_statement_idx != NULL
                && _i37_equal < ARRAY_LEN(file->layout_statement_idx)) {
                int32 item = file->layout_statement_idx[_i37_equal];
                if (item >= 0
                    && file->statements->items[item].kind
                        == CSANE_STMT_SIMPLE) {
                    statement = file->statements->items[item].tokens;
                }
            }
            if (statement.end == 0 && file->layout_top_idx != NULL
                && _i37_equal < ARRAY_LEN(file->layout_top_idx)) {
                int32 item = file->layout_top_idx[_i37_equal];
                if (item >= 0
                    && file->toplevel->items[item].kind
                        == CSANE_TOP_DECLARATION) {
                    statement = file->toplevel->items[item].header;
                }
            }
            region = csane_regions_at_token(file->regions, _i37_equal);
            if (statement.end <= _i37_equal || region < 0) {
                goto _i37_done;
            }
            if (statement.first < csane_rt_tokens(file, region).first
                || statement.end > csane_rt_tokens(file, region).end
                || !csane_tokens_view(&view, tokens, statement)) {
                goto _i37_done;
            }
            before = csane_tokens_previous(&view, _i37_equal);
            if (before < view.range.first
                || !csane_layout_operand_end(&tokens->tokens[before])
                || csane_tokens_top_level(&view, view.range.first - 1,
                                          outer_op->text, outer_op->len)
                       != _i37_equal) {
                goto _i37_done;
            }
            first = csane_tokens_next(&view, _i37_equal);
            semicolon = csane_tokens_previous(&view, view.range.end);
            if (first >= semicolon
                || !csane_layout_is(tokens, semicolon, SL(";"))) {
                goto _i37_done;
            }
            /* Comma-separated declarations and conditional expressions are
             * excluded until their arithmetic boundaries can be parsed. */
            {
                CsaneTokenView expression;

                if (csane_tokens_subview(&expression, &view,
                                         (TokenRange){first, semicolon})) {
                    csane_layout_arith_check(file, &expression);
                }
            }
            goto _i37_done;
            _i37_done: ;
        } while (false);
        do {
            int32 _i36_idx = i;

            Token *token = &file->tokens->tokens[_i36_idx];
            if (!csane_layout_code(file, _i36_idx)) {
                goto _i36_done;
            }
            if (TOKEN_IS(token, ",")) {
                do {
                    Tokenization *tokens = file->tokens;
                    Token *comma = &tokens->tokens[_i36_idx];
                    int32 region = csane_regions_at_token(file->regions,
                                                          _i36_idx);
                    CsaneTokenView view;
                    int32 next;
                    int32 after;
                    if (region < 0
                        || !csane_tokens_view(&view, tokens,
                                              csane_rt_tokens(file, region))) {
                        break;
                    }
                    next = csane_tokens_next(&view, _i36_idx);
                    if (next >= view.range.end
                        || TOKEN_IS(&tokens->tokens[next], ")")
                        || TOKEN_IS(&tokens->tokens[next], "]")
                        || TOKEN_IS(&tokens->tokens[next], "}")) {
                        break;
                    }
                    after = comma->offset + comma->len;
                    if (after >= tokens->text_len
                        || (tokens->text[after] != ' '
                            && tokens->text[after] != '\t'
                            && tokens->text[after] != '\r'
                            && tokens->text[after] != '\n')) {
                        csane_rule_issue(file, comma->offset,
                                         SL("FMT-COMMA-SPACING"),
                                         "whitespace required after comma");
                    }
                } while (false);
            } else if (TOKEN_IS(token, ".") || TOKEN_IS(token, "->")) {
                do {
                    Tokenization *tokens = file->tokens;
                    Token *op = &tokens->tokens[_i36_idx];
                    int32 region = csane_regions_at_token(file->regions,
                                                          _i36_idx);
                    CsaneTokenView view;
                    int32 before;
                    int32 after;
                    bool designator;
                    bool bad;
                    if (region < 0
                        || !csane_tokens_view(&view, tokens,
                                              csane_rt_tokens(file, region))) {
                        break;
                    }
                    before = csane_tokens_previous(&view, _i36_idx);
                    after = csane_tokens_next(&view, _i36_idx);
                    if (after >= view.range.end) {
                        break;
                    }
                    designator = TOKEN_IS(op, ".")
                                 && before >= view.range.first
                                 && (TOKEN_IS(&tokens->tokens[before], "{")
                                     || TOKEN_IS(&tokens->tokens[before], ",")
                                     || TOKEN_IS(&tokens->tokens[before], "="));
                    bad = csane_layout_horizontal_gap(file, op,
                                                      &tokens->tokens[after]);
                    if (!designator && before >= view.range.first) {
                        Token *prior = &tokens->tokens[before];
                        bad = bad || csane_layout_horizontal_gap(file,
                                                                 prior, op);
                    }
                    if (bad) {
                        csane_rule_issue(file, op->offset,
                                         SL("FMT-MEMBER-SPACING"),
                                         "no whitespace around member access");
                    }
                } while (false);
            } else if (TOKEN_IS(token, "!") || TOKEN_IS(token, "~")
                       || TOKEN_IS(token, "+") || TOKEN_IS(token, "-")
                       || TOKEN_IS(token, "&") || TOKEN_IS(token, "*")
                       || TOKEN_IS(token, "++") || TOKEN_IS(token, "--")) {
                do {
                    Tokenization *tokens = file->tokens;
                    Token *op = &tokens->tokens[_i36_idx];
                    int32 region = csane_regions_at_token(file->regions,
                                                          _i36_idx);
                    CsaneTokenView view;
                    int32 before;
                    int32 after;
                    if (region < 0
                        || !csane_tokens_view(&view, tokens,
                                              csane_rt_tokens(file, region))) {
                        break;
                    }
                    before = csane_tokens_previous(&view, _i36_idx);
                    after = csane_tokens_next(&view, _i36_idx);
                    if (after >= view.range.end) {
                        break;
                    }
                    if (csane_layout_prefix_unary(file, &view, _i36_idx)) {
                        if (!csane_layout_adjacent(op,
                                                   &tokens->tokens[after])) {
                            csane_rule_issue(file, op->offset,
                                             SL("FMT-UNARY-SPACING"),
                                             "no whitespace after "
                                             "unary operator");
                        }
                        break;
                    }
                    if ((TOKEN_IS(op, "++") || TOKEN_IS(op, "--"))
                        && before >= view.range.first
                        && csane_layout_operand_end(&tokens->tokens[before])
                        && !csane_layout_adjacent(&tokens->tokens[before],
                                                  op)) {
                        csane_rule_issue(file, op->offset,
                                         SL("FMT-UNARY-SPACING"),
                                         "no whitespace before "
                                         "postfix operator");
                    }
                } while (false);
            }
            if (TOKEN_IS(token, ")")) {
                do {
                    int32 in_close = _i36_idx;

                    Tokenization *tokens = file->tokens;
                    int32 region = csane_regions_at_token(file->regions,
                                                          in_close);
                    CsaneTokenView view;
                    int32 after;
                    if (region < 0
                        || csane_layout_function_header_close(file, in_close)
                        || !csane_tokens_view(&view, tokens,
                                              csane_rt_tokens(file, region))
                        || !csane_layout_cast(file, &view, in_close)) {
                        break;
                    }
                    after = csane_tokens_next(&view, in_close);
                    if (after < view.range.end
                        && csane_layout_operand_start(&tokens->tokens[after])
                        && !csane_layout_adjacent(&tokens->tokens[in_close],
                                                  &tokens->tokens[after])) {
                        csane_rule_issue(file, tokens->tokens[in_close].offset,
                                         SL("FMT-CAST-SPACING"),
                                         "no whitespace after cast");
                    }
                } while (false);
            }
            if (TOKEN_IS(token, "*")) {
                do {
                    enum CsaneLayoutOperator in_kind = kind;

                    Tokenization *tokens = file->tokens;
                    Token *star = &tokens->tokens[_i36_idx];
                    int32 region;
                    CsaneTokenView view;
                    int32 before;
                    int32 after;
                    bool bad = false;
                    if (csane_layout_return_pointer(file, _i36_idx)) {
                        break;
                    }
                    region = csane_regions_at_token(file->regions, _i36_idx);
                    if (region < 0
                        || !csane_tokens_view(&view, tokens,
                                              csane_rt_tokens(file, region))) {
                        break;
                    }
                    if (csane_layout_in_cast(file, &view, _i36_idx)) {
                        break;
                    }
                    if (in_kind != CSANE_LAYOUT_DECLARATOR
                        && !csane_layout_function_pointer(&view, _i36_idx)) {
                        break;
                    }
                    before = csane_tokens_previous(&view, _i36_idx);
                    after = csane_tokens_next(&view, _i36_idx);
                    if (before >= view.range.first
                        && !TOKEN_IS(&tokens->tokens[before], "(")
                        && !TOKEN_IS(&tokens->tokens[before], "*")
                        && csane_layout_adjacent(&tokens->tokens[before],
                                                 star)) {
                        bad = true;
                    }
                    if (after < view.range.end
                        && tokens->tokens[after].kind == TOKEN_IDENT
                        && !csane_layout_qualifier(&tokens->tokens[after])
                        && !csane_layout_adjacent(star,
                                                  &tokens->tokens[after])) {
                        bad = true;
                    }
                    if (bad) {
                        csane_rule_issue(file, star->offset,
                                         SL("FMT-POINTER-SPACING"),
                                         "use `type *name` pointer spacing");
                    }
                } while (false);
            }
            if (TOKEN_IS(token, "++") || TOKEN_IS(token, "--")) {
                int32 region = csane_regions_at_token(file->regions, _i36_idx);
                CsaneTokenView view;
                bool allowed;

                int32 index = _i36_idx;
                allowed = region >= 0
                          && csane_tokens_view(&view, file->tokens,
                                               csane_rt_tokens(file, region))
                          && csane_layout_inside_brackets(&view,
                                                          view.range.first,
                                                          index);
                if (!allowed && region >= 0
                    && csane_tokens_view(&view, file->tokens,
                                         csane_rt_tokens(file, region))) {
                    int32 before = csane_tokens_previous(&view, _i36_idx);
                    int32 after = csane_tokens_next(&view, _i36_idx);

                    if (TOKEN_IS(token, "--") && before >= view.range.first
                        && after < view.range.end
                        && file->tokens->tokens[before].kind == TOKEN_IDENT
                        && TOKEN_IS(&file->tokens->tokens[after], ")")) {
                        int32 open = csane_tokens_match(&view, after);
                        int32 first = csane_tokens_previous(&view, before);
                        int32 keyword = csane_tokens_previous(&view, open);

                        allowed = open >= view.range.first && first == open
                                  && TOKEN_IS(&file->tokens->tokens[keyword],
                                              "while");
                    } else if (TOKEN_IS(token, "++")
                               && before >= view.range.first
                               && after < view.range.end
                               && file->tokens->tokens[before].kind
                                   == TOKEN_IDENT
                               && TOKEN_IS(&file->tokens->tokens[after], ";")) {
                        Token *ts = file->tokens->tokens;
                        int32 dereference = csane_tokens_previous(&view,
                                                                  before);
                        int32 equal = csane_tokens_previous(&view, dereference);

                        while (equal >= view.range.first
                               && csane_layout_cast(file, &view, equal)) {
                            int32 open = csane_tokens_match(&view, equal);
                            equal = csane_tokens_previous(&view, open);
                        }
                        allowed = dereference >= view.range.first
                                  && equal >= view.range.first
                                  && TOKEN_IS(&ts[dereference], "*")
                                  && TOKEN_IS(&ts[equal], "=");
                    }
                }
                if (!allowed) {
                    csane_rule_issue(file, token->offset, SL("STYLE-INCDEC"),
                                     "prefer += 1 or -= 1 instead of ++ or --");
                }
            }
            if (TOKEN_IS(token, "{")) {
                char *text = file->tokens->text;
                int32 text_len = file->tokens->text_len;
                int32 pos = token->offset + token->len;

                while (pos < text_len) {
                    if (text[pos] == ' ' || text[pos] == '\t'
                        || text[pos] == '\r') {
                        pos += 1;
                    } else if (text[pos] == '/' && pos + 1 < text_len
                               && text[pos + 1] == '/') {
                        while (pos < text_len && text[pos] != '\n') {
                            pos += 1;
                        }
                        break;
                    } else if (text[pos] == '/' && pos + 1 < text_len
                               && text[pos + 1] == '*') {
                        pos += 2;
                        while (pos + 1 < text_len
                               && (text[pos] != '*' || text[pos + 1] != '/')
                               && text[pos] != '\n') {
                            pos += 1;
                        }
                        if (pos + 1 >= text_len || text[pos] != '*'
                            || text[pos + 1] != '/') {
                            pos = text_len;
                            break;
                        }
                        pos += 2;
                    } else {
                        break;
                    }
                }
                if (pos < text_len && text[pos] == '\n') {
                    pos += 1;
                    while (pos < text_len
                           && (text[pos] == ' ' || text[pos] == '\t'
                               || text[pos] == '\r')) {
                        pos += 1;
                    }
                    if (pos < text_len && text[pos] == '\n'
                        && !csane_layout_define_line(text, text_len, pos + 1)) {
                        csane_rule_issue(file, token->offset,
                                         SL("FMT-OPEN-BRACE-NEWLINE"),
                                         "do not put an empty line "
                                         "immediately after '{'");
                    }
                }
                csane_layout_trailing_comma_check(file, _i36_idx);
                csane_layout_designated_initializer_check(file, _i36_idx);
            }
            _i36_done: ;
        } while (false);
        if (kind == CSANE_LAYOUT_MULTIPLY) {
            if (csane_layout_spacing(file, i, true)) {
                csane_rule_issue(file, outer_op->offset, SL("FMT-MULTIPLY"),
                                 "no spaces around multiplication");
            }
        } else if (kind == CSANE_LAYOUT_BINARY) {
            if (csane_layout_spacing(file, i, false)) {
                csane_rule_issue(file, outer_op->offset,
                                 SL("FMT-BINARY-SPACING"),
                                 "spaces required around binary operator");
            }
        } else if (kind == CSANE_LAYOUT_ASSIGN) {
            if (csane_layout_spacing(file, i, false)) {
                csane_rule_issue(file, outer_op->offset,
                                 SL("FMT-ASSIGN-SPACING"),
                                 "assignment requires surrounding whitespace");
            }
        }
    }
    if (file->statements) {
        CsaneStatements *statements = file->statements;
        int32 *reported = NULL;
        int32 *reported_nested = NULL;
        CsaneTernaryEntry prev[32];
        int32 prev_count = 0;
        CsaneStatement *prev_stmt = NULL;

        for (int32 i = 0; i < ARRAY_LEN(statements->items); i += 1) {
            CsaneStatement *stmt = &statements->items[i];
            TokenRange range = csane_layout_stmt_expr_range(stmt);
            CsaneTernaryEntry entries[32];
            int32 count;

            if (range.end <= range.first) {
                continue;
            }
            count = csane_layout_ternary_collect(file, range,
                                                 entries, LENGTH(entries));
            for (int32 j = 0; j < count; j += 1) {
                for (int32 k = 0; k < count; k += 1) {
                    if (k != j && entries[k].region == entries[j].region
                        && BETWEEN(entries[j].question, entries[k].first,
                                   entries[k].last)) {
                        csane_layout_ternary_report(file, entries[j].question,
                                                    &reported_nested,
                                                    SL("STYLE-TERNARY-NESTED"),
                                                    "nested ternary operator; "
                                                    "use an if-else statement "
                                                    "instead");
                        break;
                    }
                }
            }
            for (int32 j = 1; j < count; j += 1) {
                for (int32 k = 0; k < j; k += 1) {
                    if (entries[k].region == entries[j].region
                        && csane_layout_tokens_equal(file->tokens,
                                                     entries[k].condition,
                                                     entries[j].condition)) {
                        csane_layout_ternary_report(file, entries[j].question,
                                                    &reported,
                                                    SL("STYLE-TERNARY-"
                                                       "SAME-COND"),
                                                    "duplicate ternary "
                                                    "condition; use an if-else "
                                                    "statement instead");
                        break;
                    }
                }
            }
        }
        for (int32 i = 0; i < ARRAY_LEN(statements->items); i += 1) {
            CsaneStatement *block = &statements->items[i];
            if (block->kind != CSANE_STMT_BLOCK) {
                continue;
            }
            prev_count = 0;
            prev_stmt = NULL;
            for (int32 child = block->first_child; child >= 0;
                 child = statements->items[child].next_sibling) {
                csane_layout_ternary_step(file, &statements->items[child],
                                          &prev_stmt, prev, &prev_count,
                                          &reported);
            }
        }
        prev_count = 0;
        prev_stmt = NULL;
        for (int32 i = 0; i < ARRAY_LEN(statements->items); i += 1) {
            CsaneStatement *stmt = &statements->items[i];
            if (stmt->parent >= 0) {
                prev_count = 0;
                prev_stmt = NULL;
                continue;
            }
            if (prev_stmt
                && (stmt->function != prev_stmt->function
                    || stmt->owner_region != prev_stmt->owner_region)) {
                prev_count = 0;
                prev_stmt = NULL;
            }
            csane_layout_ternary_step(file, stmt, &prev_stmt, prev, &prev_count,
                                      &reported);
        }
        ARRAY_FREE(reported);
        ARRAY_FREE(reported_nested);
    }
}

/* Unlike operator spacing, the placement of a continuation-line '=' must
 * also be checked in unsupported expressions, as long as it is C source and
 * not a preprocessor directive or macro replacement. */
void
csane_layout_assignment_check(CsaneFile *file) {
    if (!file->is_ryu && !csane_layout_generated(file->path, file->path_len)) {
        Tokenization *tokens = file->tokens;
        char *text = tokens->text;
        for (int32 i = 0; i < ARRAY_LEN(tokens->tokens); i += 1) {
            Token *token = &tokens->tokens[i];
            int32 start;
            int32 part_idx;
            if (!TOKEN_IS(token, "=")
                || !csane_layout_code(file, i)) {
                continue;
            }
            start = token->offset;
            while (start > 0 && text[start - 1] != '\n') {
                start -= 1;
            }
            part_idx = tokenization_token_at_or_after_offset(tokens, start);
            for (int32 j = start; j < token->offset;) {
                if (text[j] == ' ' || text[j] == '\t' || text[j] == '\r') {
                    j += 1;
                    continue;
                }
                while (part_idx < ARRAY_LEN(tokens->tokens)
                       && tokens->tokens[part_idx].offset
                          + tokens->tokens[part_idx].len <= j) {
                    part_idx += 1;
                }
                if (part_idx < ARRAY_LEN(tokens->tokens)) {
                    Token *part = &tokens->tokens[part_idx];

                    if (part->kind == TOKEN_COMMENT && part->offset <= j
                        && part->offset + part->len <= token->offset) {
                        j = part->offset + part->len;
                        continue;
                    }
                }
                start = -1;
                break;
            }
            if (start >= 0 && start < token->offset + 1) {
                csane_rule_issue(file, token->offset, SL("FMT-ASSIGN-EQ"),
                                 "assignment = must end the preceding line");
            }
        }
    }
}

#endif /* CSANECHECK_LAYOUT_C */
