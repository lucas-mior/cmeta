// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSANECHECK_BOUNDS_C)
#define CSANECHECK_BOUNDS_C

#include "cbase.h"
#include "csck.h"
#include "csck_tokens.h"

static TokenRange
csane_bounds_unwrap(CsaneFile *file, TokenRange range) {
    CsaneTokenView view = csane_tokens_full(file->tokens);
    return csane_tokens_unwrap(&view, range);
}

static bool
csane_bounds_token(CsaneFile *file, int32 index, char *name, int32 name_len) {
    return index >= 0 && index < ARRAY_LEN(file->tokens->tokens)
           && TOKEN_IS(&file->tokens->tokens[index], name, name_len);
}

static bool
csane_bounds_call(CsaneFile *file, TokenRange range,
                  char *name, int32 name_len, TokenRange *args) {
    int32 first;
    int32 open;
    CsaneTokenView view;
    int32 close;

    range = csane_bounds_unwrap(file, range);
    first = token_range_first_significant(file->tokens, range);
    if (first >= range.end
        || !csane_bounds_token(file, first, name, name_len)) {
        return false;
    }

    open = tokenization_next_significant(file->tokens, first);
    view = csane_tokens_full(file->tokens);
    if (open >= range.end || !csane_bounds_token(file, open, SL("("))) {
        return false;
    }

    close = csane_tokens_match(&view, open);
    if (close < 0 || close >= range.end
        || tokenization_next_significant(file->tokens, close) < range.end) {
        return false;
    }
    return csane_tokens_arguments(&view, open, args, 2) == 2;
}

/* Check the source gap rather than the statement tree. A macro replacement
 * may contain legitimate assertion statements without CsaneStatement nodes.
 * Comments are trivia, and a macro continuation is permitted before the one
 * required physical newline. Other intervening code breaks adjacency. */

static bool
csane_bounds_idx_expression(CsaneFile *file, TokenRange range) {
    CsaneTokenView view;
    int32 i;

    range = csane_bounds_unwrap(file, range);
    i = token_range_first_significant(file->tokens, range);
    if (i < 0 || file->tokens->tokens[i].kind != TOKEN_IDENT) {
        return false;
    }

    i = tokenization_next_significant(file->tokens, i);
    view = csane_tokens_full(file->tokens);
    while (i < range.end) {
        int32 close;
        int32 first;
        Token *index;

        if (csane_bounds_token(file, i, SL("."))
            || csane_bounds_token(file, i, SL("->"))) {
            i = tokenization_next_significant(file->tokens, i);
            if (i >= range.end
                || file->tokens->tokens[i].kind != TOKEN_IDENT) {
                return false;
            }

            i = tokenization_next_significant(file->tokens, i);
            continue;
        }
        if (!csane_bounds_token(file, i, SL("["))) {
            return false;
        }

        close = csane_tokens_match(&view, i);
        if (close < 0 || close >= range.end) {
            return false;
        }

        first = tokenization_next_significant(file->tokens, i);
        if (first < 0
            || tokenization_next_significant(file->tokens, first) != close) {
            return false;
        }

        index = &file->tokens->tokens[first];
        if (index->kind != TOKEN_IDENT && index->kind != TOKEN_LITERAL) {
            return false;
        }
        if (index->kind == TOKEN_LITERAL
            && (index->len == 0 || index->text[0] < '0'
                || index->text[0] > '9')) {
            return false;
        }

        i = tokenization_next_significant(file->tokens, close);
    }
    return true;
}

/* Match a repeatable value expression for BETWEEN: optional leading '*',
 * identifier, member accesses, and balanced subscripts without calls or
 * side-effect operators. */
static bool
csane_bounds_value_expression(CsaneFile *file, TokenRange range) {
    Tokenization *tokens = file->tokens;
    CsaneTokenView view;
    int32 i;

    range = csane_bounds_unwrap(file, range);
    i = token_range_first_significant(tokens, range);
    if (i < 0 || i >= range.end) {
        return false;
    }

    while (i < range.end && csane_bounds_token(file, i, SL("*"))) {
        i = tokenization_next_significant(tokens, i);
    }
    if (i >= range.end || tokens->tokens[i].kind != TOKEN_IDENT) {
        return false;
    }

    i = tokenization_next_significant(tokens, i);
    view = csane_tokens_full(tokens);
    while (i < range.end) {
        int32 close;

        if (csane_bounds_token(file, i, SL("."))
            || csane_bounds_token(file, i, SL("->"))) {
            i = tokenization_next_significant(tokens, i);
            if (i >= range.end || tokens->tokens[i].kind != TOKEN_IDENT) {
                return false;
            }

            i = tokenization_next_significant(tokens, i);
            continue;
        }
        if (!csane_bounds_token(file, i, SL("["))) {
            return false;
        }

        close = csane_tokens_match(&view, i);
        if (close < 0 || close >= range.end) {
            return false;
        }

        for (int32 k = tokenization_next_significant(tokens, i); k < close;
             k = tokenization_next_significant(tokens, k)) {
            Token *part = &tokens->tokens[k];
            if (TOKEN_IS(part, "(") || TOKEN_IS(part, "++")
                || TOKEN_IS(part, "--") || c_token_assign_op(part)) {
                return false;
            }
        }
        i = tokenization_next_significant(tokens, close);
    }
    return true;
}

typedef struct CsaneBoundsClause {
    bool valid;
    int32 first_token;
    enum CBinaryOp op;
    TokenRange lhs;
    TokenRange rhs;
} CsaneBoundsClause;

static int32
csane_bounds_next(CsaneTokenView *view, int32 index) {
    Tokenization *tokens = view->tokens;
    int32 next = csane_tokens_next(view, index);

    while (next < view->range.end && TOKEN_IS(&tokens->tokens[next], "\\")) {
        next = csane_tokens_next(view, next);
    }
    return next;
}

static int32
csane_bounds_prev(CsaneTokenView *view, int32 index) {
    Tokenization *tokens = view->tokens;
    int32 prev = csane_tokens_previous(view, index);

    while (prev >= view->range.first && TOKEN_IS(&tokens->tokens[prev], "\\")) {
        prev = csane_tokens_previous(view, prev);
    }
    return prev;
}

static bool
csane_bounds_boundary(Token *token, bool is_and) {
    return TOKEN_IS(token, ";") || TOKEN_IS(token, ",")
           || TOKEN_IS(token, "?") || TOKEN_IS(token, ":")
           || (is_and && TOKEN_IS(token, "||"))
           || c_token_assign_op(token)
           || TOKEN_IS(token, "return") || TOKEN_IS(token, "case");
}

static bool
csane_bounds_is_char_literal(CsaneFile *file, TokenRange range) {
    Tokenization *tokens = file->tokens;
    CsaneTokenView view = csane_tokens_full(tokens);
    int32 first;
    int32 next;
    Token *token;
    int32 quote;

    range = csane_bounds_unwrap(file, range);
    first = token_range_first_significant(tokens, range);
    if (first < 0 || first >= range.end) {
        return false;
    }

    while (first < range.end && TOKEN_IS(&tokens->tokens[first], "(")) {
        int32 close = csane_tokens_match(&view, first);
        if (close < 0 || close >= range.end) {
            return false;
        }

        range = csane_bounds_unwrap(file, (TokenRange){close + 1, range.end});
        first = token_range_first_significant(tokens, range);
        if (first < 0 || first >= range.end) {
            return false;
        }
    }

    next = tokenization_next_significant(tokens, first);
    if (next < range.end) {
        return false;
    }

    token = &tokens->tokens[first];
    if (token->kind != TOKEN_LITERAL) {
        return false;
    }

    quote = literal_quote_idx(token->text, token->len, 0);
    return quote >= 0 && token->text[quote] == '\'';
}

static bool
csane_bounds_pair_match(CsaneFile *file, CsaneBoundsClause *a,
                        CsaneBoundsClause *b, bool is_and, bool lhs_only) {
    Tokenization *tokens = file->tokens;
    TokenRange a_vals[2] = {a->lhs, a->rhs};
    TokenRange b_vals[2] = {b->lhs, b->rhs};
    bool a_lower[2];
    bool b_lower[2];
    int32 sides = (lhs_only || !is_and) ? 1 : 2;

    if (!a->valid || !b->valid) {
        return false;
    }

    if (is_and) {
        a_lower[0] = a->op == C_BINARY_OP_GE;
        a_lower[1] = a->op == C_BINARY_OP_LE;
        b_lower[0] = b->op == C_BINARY_OP_GE;
        b_lower[1] = b->op == C_BINARY_OP_LE;
    } else {
        a_lower[0] = a->op == C_BINARY_OP_LT;
        a_lower[1] = a->op == C_BINARY_OP_GT;
        b_lower[0] = b->op == C_BINARY_OP_LT;
        b_lower[1] = b->op == C_BINARY_OP_GT;
    }
    for (int32 sa = 0; sa < sides; sa += 1) {
        for (int32 sb = 0; sb < sides; sb += 1) {
            if (a_lower[sa] != b_lower[sb]
                && token_range_significant_equal(tokens, a_vals[sa],
                                                 tokens, b_vals[sb])
                && csane_bounds_value_expression(file, a_vals[sa])) {
                if (csane_bounds_is_char_literal(file, a_vals[1 - sa])
                    || csane_bounds_is_char_literal(file, b_vals[1 - sb])) {
                    return false;
                }

                return true;
            }
        }
    }
    return false;
}

void
csane_bounds_check(CsaneFile *file) {
    if (file->is_ryu || file->regions == NULL) {
        return;
    }

    for (int32 tok_i = 0; tok_i < ARRAY_LEN(file->tokens->tokens); tok_i += 1) {
        if (csane_bounds_token(file, tok_i, SL("ASSERT"))) {
            Tokenization *tokens = file->tokens;
            CsaneTokenView view;
            CsaneTokenView condition;
            TokenRange argument;
            TokenRange comparisons[2];
            TokenRange values[2];
            enum CBinaryOp operators[2];
            CsaneSourceRegion *source;
            int32 region = csane_regions_at_token(file->regions, tok_i);
            int32 previous;
            int32 open;
            int32 i;

            if (region < 0) {
                continue;
            }
            source = &file->regions->items[region];
            if (source->kind != CSANE_REGION_CODE
                && source->kind != CSANE_REGION_MACRO_REPLACEMENT) {
                continue;
            }
            if (!csane_tokens_view(&view, tokens, source->tokens)) {
                continue;
            }
            previous = csane_tokens_previous(&view, tok_i);
            if (csane_bounds_token(file, previous, SL("."))
                || csane_bounds_token(file, previous, SL("->"))) {
                continue;
            }
            open = csane_tokens_next(&view, tok_i);
            if (csane_tokens_arguments(&view, open, &argument, 1) != 1
                || !csane_tokens_subview(&condition, &view,
                                         csane_tokens_unwrap(&view, argument))
                || csane_tokens_split(&condition, SL("&&"), comparisons, 2)
                   != 2) {
                continue;
            }
            for (i = 0; i < 2; i += 1) {
                TokenRange range = comparisons[i];
                CsaneTokenView comparison;
                int32 operator_idx = -1;
                int32 relational = c_binary_op_precedence(C_BINARY_OP_GE);
                int32 first = csane_tokens_next(&condition, range.first - 1);
                int32 j;

                if (first < range.end
                    && source->kind == CSANE_REGION_MACRO_REPLACEMENT
                    && csane_bounds_token(file, first, SL("\\"))) {
                    range.first = first + 1;
                }
                range = csane_tokens_unwrap(&condition, range);
                if (!csane_tokens_subview(&comparison, &condition, range)) {
                    break;
                }
                for (j = csane_tokens_next(&comparison, range.first - 1);
                     j < range.end; j = csane_tokens_next(&comparison, j)) {
                    Token *token = &tokens->tokens[j];
                    enum CBinaryOp op = c_token_binary_op(token);
                    int32 precedence = c_binary_op_precedence(op);

                    if (token_is_open_delimiter(token)) {
                        j = csane_tokens_match(&comparison, j);
                        if (j < 0) {
                            break;
                        }
                    } else if ((op == C_BINARY_OP_GE || op == C_BINARY_OP_LE)
                               && operator_idx < 0) {
                        operator_idx = j;
                        operators[i] = op;
                    } else if ((precedence > 0 && precedence <= relational)
                               || c_token_assign_op(token)
                               || TOKEN_IS(token, "?")
                               || TOKEN_IS(token, ":")
                               || TOKEN_IS(token, ",")) {
                        break;
                    }
                }
                if (j < range.end || operator_idx < 0
                    || csane_tokens_next(&comparison, operator_idx)
                       >= range.end) {
                    break;
                }
                values[i] = csane_tokens_unwrap(&comparison,
                                                (TokenRange){
                                                    range.first,
                                                    operator_idx
                                                });
                if (!csane_bounds_idx_expression(file, values[i])) {
                    break;
                }
            }
            if (i == 2 && operators[0] != operators[1]
                && token_range_significant_equal(tokens, values[0],
                                                 tokens, values[1])) {
                csane_rule_issue(file, tokens->tokens[tok_i].offset,
                                 SL("STYLE-ASSERT-BOUNDS"),
                                 "use ASSERT_BETWEEN(value, min, max) "
                                 "for inclusive bounds");
            }
            continue;
        }
        do {
            bool _i1_predicate;
            bool _i4_result;
            bool _i4_predicate;
            bool _i2_predicate;
            int32 _i5_first = tok_i;

            Tokenization *tokens = file->tokens;
            CsaneTokenView view;
            int32 open;
            int32 close;
            TokenRange lower[2];
            int32 semicolon;
            SourceLocation end;
            SourceLocation semi;
            int32 region;
            bool macro;
            int32 upper;
            Token *upper_name;
            TokenRange upper_args[2];

            if (!csane_bounds_token(file, _i5_first, SL("ASSERT_GE"))) {
                goto _i5_done;
            }
            view = csane_tokens_full(tokens);
            open = csane_tokens_next(&view, _i5_first);
            if (!csane_bounds_token(file, open, SL("("))) {
                goto _i5_done;
            }
            close = csane_tokens_match(&view, open);
            if (close < 0) {
                goto _i5_done;
            }
            _i2_predicate =
                !csane_bounds_call(file, (TokenRange){_i5_first, close + 1},
                                   SL("ASSERT_GE"), lower);
            if (!_i2_predicate) {
                bool _i3_result;
                do {
                    TokenRange _i3_range = lower[1];

                    int32 first;

                    _i3_range = csane_bounds_unwrap(file, _i3_range);
                    first = token_range_first_significant(file->tokens,
                                                          _i3_range);
                    _i3_result = false;
                    if (first < _i3_range.end
                        && csane_bounds_token(file, first, SL("0"))) {
                        int32 next = tokenization_next_significant(file->tokens,
                                                                   first);
                        _i3_result = next >= _i3_range.end;
                    }
                    goto _i3_done;
                    _i3_done: ;
                } while (false);
                _i2_predicate = !_i3_result;
            }
            if (!_i2_predicate) {
                _i2_predicate = !csane_bounds_idx_expression(file, lower[0]);
            }
            if (_i2_predicate) {
                goto _i5_done;
            }
            semicolon = csane_tokens_next(&view, close);
            if (!csane_bounds_token(file, semicolon, SL(";"))) {
                goto _i5_done;
            }
            /* The Perl rule requires the semicolon on the closing-call line. */
            end = tokenization_token_location(tokens, close);
            semi = tokenization_token_location(tokens, semicolon);
            if (end.line != semi.line) {
                goto _i5_done;
            }
            region = csane_regions_at_token(file->regions, _i5_first);
            if (region < 0) {
                goto _i5_done;
            }
            macro = csane_regions_enclosing(file->regions, region,
                                            CSANE_REGION_MACRO_REPLACEMENT)
                                                >= 0;
            upper = csane_tokens_next(&view, semicolon);
            if (macro && csane_bounds_token(file, upper, SL("\\"))) {
                upper = csane_tokens_next(&view, upper);
            }
            if (region != csane_regions_at_token(file->regions, upper)) {
                goto _i5_done;
            }
            upper_name = &tokens->tokens[upper];
            if (!TOKEN_IS(upper_name, "ASSERT_LT")
                && !TOKEN_IS(upper_name, "ASSERT_LE")) {
                goto _i5_done;
            }
            do {
                int32 _i4_next = upper;

                Tokenization *nested_tokens = file->tokens;
                Token *last = &nested_tokens->tokens[semicolon];
                Token *first = &nested_tokens->tokens[_i4_next];
                SourceLocation a = tokenization_token_location(nested_tokens,
                                                               semicolon);
                SourceLocation b = tokenization_token_location(nested_tokens,
                                                               _i4_next);
                int32 cursor;
                int32 nested_end;
                int32 newlines = 0;

                if (b.line != a.line + 1) {
                    _i4_result = false;
                    goto _i4_done;
                }
                cursor = last->offset + last->len;
                nested_end = first->offset;
                for (int32 i = semicolon + 1; i < _i4_next; i += 1) {
                    Token *token = &nested_tokens->tokens[i];
                    if (token->offset < cursor || token->offset >= nested_end) {
                        continue;
                    }
                    if (token->kind != TOKEN_COMMENT && !token_is_trivia(token)
                        && !(macro && TOKEN_IS(token, "\\"))) {
                        _i4_result = false;
                        goto _i4_done;
                    }
                    if (token->kind == TOKEN_COMMENT) {
                        cursor = token->offset + token->len;
                    }
                }
                for (int32 i =
                    last->offset + last->len; i < nested_end; i += 1) {
                    if (nested_tokens->text[i] == '\n') {
                        newlines += 1;
                    }
                }
                _i4_result = newlines == 1;
                goto _i4_done;
                _i4_done: ;
            } while (false);
            _i4_predicate = !_i4_result;
            if (_i4_predicate) {
                goto _i5_done;
            }
            open = csane_tokens_next(&view, upper);
            if (!csane_bounds_token(file, open, SL("("))) {
                goto _i5_done;
            }
            close = csane_tokens_match(&view, open);
            if (close < 0) {
                goto _i5_done;
            }
            _i1_predicate = !csane_bounds_call(file,
                                               (TokenRange){upper, close + 1},
                                               upper_name->text,
                                               upper_name->len,
                                               upper_args);
            if (!_i1_predicate) {
                bool _i1_result;
                do {
                    TokenRange _i1_a = lower[0];
                    TokenRange _i1_b = upper_args[0];

                    int32 i;
                    int32 j;

                    _i1_a = csane_bounds_unwrap(file, _i1_a);
                    _i1_b = csane_bounds_unwrap(file, _i1_b);
                    i = token_range_first_significant(file->tokens, _i1_a);
                    j = token_range_first_significant(file->tokens, _i1_b);
                    while (i < _i1_a.end && j < _i1_b.end) {
                        Token *lhs = &file->tokens->tokens[i];
                        Token *rhs = &file->tokens->tokens[j];
                        if (lhs->len != rhs->len
                            || memcmp64(lhs->text, rhs->text, lhs->len)) {
                            _i1_result = false;
                            goto _i1_done;
                        }
                        i = tokenization_next_significant(file->tokens, i);
                        j = tokenization_next_significant(file->tokens, j);
                    }
                    _i1_result = i >= _i1_a.end && j >= _i1_b.end;
                    goto _i1_done;
                    _i1_done: ;
                } while (false);
                _i1_predicate = !_i1_result;
            }
            if (!_i1_predicate) {
                _i1_predicate = token_range_first_significant(tokens,
                                                              upper_args[1])
                   >= upper_args[1].end;
            }
            if (!_i1_predicate) {
                _i1_predicate = !csane_bounds_token(file,
                                                    csane_tokens_next(&view,
                                                                      close),
                                                    SL(";"));
            }
            if (_i1_predicate) {
                goto _i5_done;
            }
            semicolon = csane_tokens_next(&view, close);
            end = tokenization_token_location(tokens, close);
            semi = tokenization_token_location(tokens, semicolon);
            if (end.line != semi.line) {
                goto _i5_done;
            }
            csane_rule_issue(file, tokens->tokens[_i5_first].offset,
                             SL("STYLE-ASSERT-BOUNDS"),
                             "use ASSERT_BETWEEN for adjacent bounds");
            _i5_done: ;
        } while (false);
    }
    if (ENDS_WITH(file->path, file->path_len, ".meta.h")) {
        return;
    }

    for (int32 op_i = 0; op_i < ARRAY_LEN(file->tokens->tokens); op_i += 1) {
        Tokenization *tokens = file->tokens;
        Token *op_tok = &tokens->tokens[op_i];
        bool is_and = TOKEN_IS(op_tok, "&&");
        bool is_or = TOKEN_IS(op_tok, "||");
        int32 region;
        CsaneSourceRegion *source;
        CsaneTokenView view;
        int32 left_start;
        int32 left_delim = -1;
        int32 cursor;
        bool has_earlier = false;
        TokenRange raw[32];
        CsaneBoundsClause clauses[32];
        bool used[32] = {0};
        int32 count = 0;

        if (!is_and && !is_or) {
            continue;
        }
        region = csane_regions_at_token(file->regions, op_i);
        if (region < 0) {
            continue;
        }
        source = &file->regions->items[region];
        if (source->kind != CSANE_REGION_CODE
            && source->kind != CSANE_REGION_MACRO_REPLACEMENT) {
            continue;
        }
        if (source->kind == CSANE_REGION_MACRO_REPLACEMENT
            && file->preprocessor && file->preprocessor->token_directives) {
            CPreprocessorAnalysis *pp = file->preprocessor;
            int32 dir_i = pp->token_directives[op_i];
            CPreprocessorDefine def = {0};
            if (dir_i >= 0 && dir_i < ARRAY_LEN(pp->directives)) {
                CPreprocessorDirective *dir = &pp->directives[dir_i];
                if (c_preprocessor_define_info(tokens, dir, &def)
                    && def.name_token >= 0) {
                    Token *m = &tokens->tokens[def.name_token];
                    if (TOKEN_IS(m, "BETWEEN")
                        || TOKEN_IS(m, "ASSERT_BETWEEN")) {
                        continue;
                    }
                }
            }
        }
        if (!csane_tokens_view(&view, tokens, source->tokens)) {
            continue;
        }

        cursor = csane_bounds_prev(&view, op_i);
        left_start = op_i;
        while (cursor >= view.range.first) {
            Token *tok = &tokens->tokens[cursor];
            if (TOKEN_IS(tok, ")") || TOKEN_IS(tok, "]")
                || TOKEN_IS(tok, "}")) {
                int32 open = csane_tokens_match(&view, cursor);
                if (open < view.range.first) {
                    break;
                }
                left_start = open;
                cursor = csane_bounds_prev(&view, open);
                continue;
            }
            if (TOKEN_IS(tok, "(") || TOKEN_IS(tok, "[")
                || TOKEN_IS(tok, "{")) {
                left_delim = cursor;
                break;
            }
            if (TOKEN_IS(tok, op_tok->text, op_tok->len)) {
                has_earlier = true;
                break;
            }
            if (csane_bounds_boundary(tok, is_and)) {
                break;
            }
            left_start = cursor;
            cursor = csane_bounds_prev(&view, cursor);
        }
        if (has_earlier || left_start >= op_i) {
            continue;
        }

        raw[0] = (TokenRange){left_start, op_i};
        count = 1;
        cursor = csane_bounds_next(&view, op_i);
        {
            int32 clause_start = cursor;
            while (cursor < view.range.end && count < LENGTH(raw)) {
                Token *tok = &tokens->tokens[cursor];
                if (TOKEN_IS(tok, "(") || TOKEN_IS(tok, "[")
                    || TOKEN_IS(tok, "{")) {
                    int32 close = csane_tokens_match(&view, cursor);
                    if (close <= cursor || close >= view.range.end) {
                        break;
                    }
                    cursor = csane_bounds_next(&view, close);
                    continue;
                }
                if (TOKEN_IS(tok, ")") || TOKEN_IS(tok, "]")
                    || TOKEN_IS(tok, "}")
                    || csane_bounds_boundary(tok, is_and)) {
                    break;
                }
                if (TOKEN_IS(tok, op_tok->text, op_tok->len)) {
                    raw[count] = (TokenRange){clause_start, cursor};
                    count += 1;
                    cursor = csane_bounds_next(&view, cursor);
                    clause_start = cursor;
                    continue;
                }
                cursor = csane_bounds_next(&view, cursor);
            }
            if (count < LENGTH(raw) && clause_start < cursor) {
                raw[count] = (TokenRange){clause_start, cursor};
                count += 1;
            }
        }
        if (count < 2) {
            continue;
        }
        if (is_and && count == 2 && left_delim >= view.range.first
            && TOKEN_IS(&tokens->tokens[left_delim], "(")) {
            int32 callee = csane_bounds_prev(&view, left_delim);
            if (callee >= view.range.first
                && TOKEN_IS(&tokens->tokens[callee], "ASSERT")) {
                continue;
            }
        }

        for (int32 c = 0; c < count; c += 1) {
            TokenRange range = raw[c];
            CsaneTokenView comp;
            int32 rel_idx = -1;
            int32 rel_prec = c_binary_op_precedence(C_BINARY_OP_GE);
            int32 j;

            clauses[c] = (CsaneBoundsClause){0};
            if (source->kind == CSANE_REGION_MACRO_REPLACEMENT) {
                int32 f = csane_bounds_next(&view, range.first - 1);
                if (f < range.end) {
                    range.first = f;
                }
            }
            range = csane_tokens_unwrap(&view, range);
            if (!csane_tokens_subview(&comp, &view, range)) {
                continue;
            }
            for (j = csane_bounds_next(&comp, range.first - 1); j < range.end;
                 j = csane_bounds_next(&comp, j)) {
                Token *tok = &tokens->tokens[j];
                enum CBinaryOp bop = c_token_binary_op(tok);
                int32 prec = c_binary_op_precedence(bop);
                bool wanted;

                if (is_and) {
                    wanted = bop == C_BINARY_OP_GE || bop == C_BINARY_OP_LE;
                } else {
                    wanted = bop == C_BINARY_OP_LT || bop == C_BINARY_OP_GT;
                }

                if (token_is_open_delimiter(tok)) {
                    j = csane_tokens_match(&comp, j);
                    if (j < 0) {
                        break;
                    }
                } else if (wanted && rel_idx < 0) {
                    rel_idx = j;
                    clauses[c].op = bop;
                } else if ((prec > 0 && prec <= rel_prec)
                           || c_token_assign_op(tok)
                           || TOKEN_IS(tok, "?") || TOKEN_IS(tok, ":")
                           || TOKEN_IS(tok, ",")) {
                    break;
                }
            }
            if (j < range.end || rel_idx < 0
                || csane_bounds_next(&comp, rel_idx) >= range.end) {
                continue;
            }
            clauses[c].first_token = csane_bounds_next(&comp, range.first - 1);
            clauses[c].lhs = csane_tokens_unwrap(&comp,
                                                 (TokenRange){range.first,
                                                              rel_idx});
            clauses[c].rhs = csane_tokens_unwrap(&comp,
                                                 (TokenRange){rel_idx + 1,
                                                              range.end});
            clauses[c].valid = clauses[c].first_token < range.end;
        }

        for (int32 pass = 0; pass < 2; pass += 1) {
            bool lhs_only = pass == 0;
            for (int32 a = 0; a < count; a += 1) {
                if (used[a] || !clauses[a].valid) {
                    continue;
                }
                for (int32 b = a + 1; b < count; b += 1) {
                    if (used[b] || !clauses[b].valid) {
                        continue;
                    }
                    if (csane_bounds_pair_match(file, &clauses[a], &clauses[b],
                                                is_and, lhs_only)) {
                        int32 offset =
                            tokens->tokens[clauses[a].first_token].offset;
                        char *message = is_and
                                        ? "use BETWEEN(value, min, max) for "
                                          "inclusive bounds"
                                        : "use !BETWEEN(value, min, max) for "
                                          "out-of-range bounds";
                        used[a] = true;
                        used[b] = true;
                        csane_rule_issue(file, offset, SL("STYLE-BETWEEN"),
                                         message);
                        break;
                    }
                }
            }
        }
    }
}

/* "if (value < bound) { target = bound; }", or "return bound;". */
typedef struct CsaneClampBranch {
    TokenRange value;
    TokenRange bound;
    TokenRange target; /* Empty for return. */
    int32 after; /* The token after the branch. */
    bool lower;
} CsaneClampBranch;

/* Parse "target = result;" or "return result;", with optional braces. */
static bool
csane_clamp_assignment(CsaneFile *file, CsaneTokenView *view, int32 first,
                       TokenRange *target, TokenRange *result, int32 *after) {
    CsaneTokenView rest;
    int32 semicolon;
    int32 equal;
    bool braces = csane_bounds_token(file, first, SL("{"));

    if (braces) {
        first = csane_tokens_next(view, first);
    }
    if (first >= view->range.end
        || !csane_tokens_subview(&rest, view,
                                 (TokenRange){first, view->range.end})) {
        return false;
    }

    semicolon = first;
    while (semicolon < view->range.end
           && !csane_bounds_token(file, semicolon, SL(";"))) {
        if (csane_bounds_token(file, semicolon, SL("{"))
            || csane_bounds_token(file, semicolon, SL("}"))) {
            return false;
        }
        semicolon = csane_tokens_next(view, semicolon);
    }
    if (semicolon >= view->range.end) {
        return false;
    }

    if (csane_bounds_token(file, first, SL("return"))) {
        *target = (TokenRange){first, first};
        equal = first;
    } else {
        equal = first;
        while (equal < semicolon && !csane_bounds_token(file, equal, SL("="))) {
            equal = csane_tokens_next(view, equal);
        }
        if (equal >= semicolon) {
            return false;
        }

        *target = (TokenRange){first, equal};
        if (!csane_bounds_value_expression(file, *target)) {
            return false;
        }
    }
    *result = csane_tokens_unwrap(view, (TokenRange){equal + 1, semicolon});
    *after = csane_tokens_next(view, semicolon);
    if (braces) {
        if (!csane_bounds_token(file, *after, SL("}"))) {
            return false;
        }
        *after = csane_tokens_next(view, *after);
    }
    return true;
}

static bool
csane_clamp_branch(CsaneFile *file, CsaneTokenView *view, int32 first,
                   CsaneClampBranch *branch) {
    Tokenization *tokens = file->tokens;
    CsaneTokenView condition;
    TokenRange group;
    TokenRange sides[2];
    TokenRange result;
    int32 operator_idx = -1;
    int32 close;
    int32 open = csane_tokens_next(view, first);
    bool less = false;

    if (!csane_bounds_token(file, first, SL("if"))
        || !csane_bounds_token(file, open, SL("("))
        || !csane_tokens_group(view, open, &group, &close)
        || !csane_tokens_subview(&condition, view,
                                 csane_tokens_unwrap(view, group))) {
        return false;
    }

    for (int32 i = csane_tokens_next(&condition, condition.range.first - 1);
         i < condition.range.end; i = csane_tokens_next(&condition, i)) {
        Token *token = &tokens->tokens[i];

        if (token_is_open_delimiter(token)) {
            i = csane_tokens_match(&condition, i);
            if (i < 0) {
                return false;
            }
        } else if (TOKEN_IS(token, "&&") || TOKEN_IS(token, "||")
                   || TOKEN_IS(token, "?") || TOKEN_IS(token, "=")
                   || TOKEN_IS(token, "==") || TOKEN_IS(token, "!=")) {
            return false;
        } else if (TOKEN_IS(token, "<") || TOKEN_IS(token, "<=")
                   || TOKEN_IS(token, ">") || TOKEN_IS(token, ">=")) {
            if (operator_idx >= 0) {
                return false;
            }

            operator_idx = i;
            less = token->text[0] == '<';
        }
    }
    if (operator_idx < 0
        || !csane_clamp_assignment(file, view, csane_tokens_next(view, close),
                                   &branch->target, &result, &branch->after)) {
        return false;
    }

    sides[0] = csane_tokens_unwrap(view, (TokenRange){condition.range.first,
                                                      operator_idx});
    sides[1] = csane_tokens_unwrap(view, (TokenRange){operator_idx + 1,
                                                      condition.range.end});
    for (int32 bound = 0; bound < 2; bound += 1) {
        if (token_range_significant_equal(tokens, sides[bound],
                                          tokens, result)) {
            branch->bound = sides[bound];
            branch->value = sides[1 - bound];
            branch->lower = less == (bound == 1);
            return csane_bounds_value_expression(file, branch->value);
        }
    }
    return false;
}

/* CLAMP converts to int32, int64 or double. */
static bool
csane_clamp_type_supported(CsaneFile *file, CsaneTokenView *view,
                           int32 name, int32 before) {
    Tokenization *tokens = file->tokens;
    Token *value = &tokens->tokens[name];

    for (int32 i = view->range.first; i < before; i += 1) {
        Token *token = &tokens->tokens[i];
        int32 type;

        if (token->kind != TOKEN_IDENT
            || !STREQUAL(token->text, token->len, value->text, value->len)) {
            continue;
        }
        type = csane_tokens_previous(view, i);
        if (csane_bounds_token(file, type, SL("uint64"))
            || csane_bounds_token(file, type, SL("uint128"))
            || csane_bounds_token(file, type, SL("int128"))
            || csane_bounds_token(file, type, SL("ldouble"))) {
            return false;
        }
    }
    return true;
}

/* Find pairs of branches limiting the same value from both sides. */
void
csane_bounds_clamp_check(CsaneFile *file) {
    Tokenization *tokens = file->tokens;
    CsaneTokenView full = csane_tokens_full(tokens);

    if (file->is_ryu || file->toplevel == NULL || file->regions == NULL) {
        return;
    }

    for (int32 i = 0; i < ARRAY_LEN(file->toplevel->items); i += 1) {
        CsaneTopItem *top = &file->toplevel->items[i];
        CsaneTokenView view;
        CsaneTokenView body;

        if (top->kind != CSANE_TOP_FUNCTION_DEFINITION
            || !csane_tokens_subview(&view, &full, top->tokens)
            || !csane_tokens_subview(&body, &full, top->body)) {
            continue;
        }

        for (int32 j = top->body.first; j < top->body.end; j += 1) {
            CsaneClampBranch branches[2];
            CsaneClampBranch *lower = &branches[0];
            CsaneClampBranch *upper = &branches[1];
            TokenRange target;
            TokenRange result;
            int32 region;
            int32 name;
            int32 next;
            int32 end;
            bool has_else;
            bool returns;
            bool in_place;
            bool complete = false;

            if (!csane_bounds_token(file, j, SL("if"))
                || !csane_clamp_branch(file, &body, j, &branches[0])) {
                continue;
            }

            next = branches[0].after;
            if ((has_else = csane_bounds_token(file, next, SL("else")))) {
                next = csane_tokens_next(&body, next);
            }
            if (!csane_clamp_branch(file, &body, next, &branches[1])
                || branches[0].lower == branches[1].lower
                || !token_range_significant_equal(tokens, branches[0].value,
                                                  tokens, branches[1].value)) {
                continue;
            }

            returns = branches[0].target.first == branches[0].target.end;
            if (returns != (branches[1].target.first
                            == branches[1].target.end)) {
                continue;
            }
            if (!returns
                && !token_range_significant_equal(tokens, branches[0].target,
                                                  tokens, branches[1].target)) {
                continue;
            }

            in_place = !returns
                       && token_range_significant_equal(tokens,
                                                        branches[0].target,
                                                        tokens,
                                                        branches[0].value);
            next = branches[1].after;
            end = next;
            if (csane_bounds_token(file, next, SL("else"))) {
                next = csane_tokens_next(&body, next);
                complete = (returns || has_else)
                           && csane_clamp_assignment(file, &body, next,
                                                     &target, &result, &end)
                           && token_range_significant_equal(tokens, result,
                                                            tokens,
                                                            branches[0].value)
                           && (returns
                               ? target.first == target.end
                               : token_range_significant_equal(tokens, target,
                                                               tokens,
                                                               branches[0]
                                                                   .target));
            } else if (in_place) {
                complete = true;
            } else if (returns) {
                complete = csane_clamp_assignment(file, &body, next,
                                                  &target, &result, &end)
                           && target.first == target.end
                           && token_range_significant_equal(tokens, result,
                                                            tokens,
                                                            branches[0].value);
            }
            if (!complete) {
                continue;
            }

            name = token_range_first_significant(tokens, branches[0].value);
            region = csane_regions_at_token(file->regions, j);
            for (int32 k = j; k < end; k += 1) {
                if (token_is_trivia(&tokens->tokens[k])) {
                    continue;
                }
                if (csane_regions_at_token(file->regions, k) != region) {
                    complete = false;
                    break;
                }
            }
            if (!complete || region < 0
                || file->regions->items[region].kind != CSANE_REGION_CODE
                || !csane_clamp_type_supported(file, &view, name, j)) {
                continue;
            }

            if (!lower->lower) {
                lower = &branches[1];
                upper = &branches[0];
            }
            {
                char message[512];
                TokenRange ranges[] = {lower->value, lower->bound,
                                       upper->bound};
                SourceRange sources[LENGTH(ranges)];

                for (int32 k = 0; k < LENGTH(ranges); k += 1) {
                    TokenRange range = token_range_trim_trivia(tokens,
                                                               ranges[k]);
                    sources[k] = token_range_source_range(tokens, range);
                }
                fmt_snprintf(message, SIZEOF(message),
                             "use CLAMP(%.*s, %.*s, %.*s) from cbase instead"
                             " of implementing it",
                             sources[0].end - sources[0].start,
                             tokens->text + sources[0].start,
                             sources[1].end - sources[1].start,
                             tokens->text + sources[1].start,
                             sources[2].end - sources[2].start,
                             tokens->text + sources[2].start);
                csane_rule_issue(file, tokens->tokens[j].offset,
                                 SL("STYLE-CLAMP"), message);
            }
            j = branches[1].after - 1;
        }
    }
    return;
}

#endif /* CSANECHECK_BOUNDS_C */
