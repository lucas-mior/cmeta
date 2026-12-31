// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSANECHECK_TOKENS_C)
#define CSANECHECK_TOKENS_C

#include "cbase.h"
#include "csck_tokens.h"

/* S(...) stringifies preprocessing tokens, not C expressions. Only
 * parentheses delimit its argument; braces and brackets need not balance. */
bool
csane_tokens_fold_stringify(Tokenization *tokens, CPreprocAnalysis *pp) {
    int32 count = ARRAY_LEN(tokens->tokens);
    Token *folded = NULL;

    for (int32 i = 0; i < count; i += 1) {
        Token token = tokens->tokens[i];

        if (token.kind == TOKEN_IDENT && TOKEN_IS(&token, "S")) {
            int32 open = tokenization_next_significant(tokens, i);
            CPreprocDirective directive;

            if (open < count && TOKEN_IS(&tokens->tokens[open], "(")
                && !c_preprocessor_directive_containing(tokens, i,
                                                        &directive)) {
                int32 close = tokenization_find_matching(tokens, open);

                if (close >= 0) {
                    Token *last = &tokens->tokens[close];
                    if (folded == NULL) {
                        ARRAY_INIT_COUNT(folded, i);
                        memcpy64(folded, tokens->tokens, i*SIZEOF(*folded));
                    }
                    token.kind = TOKEN_LITERAL;
                    token.len = last->offset + last->len - token.offset;
                    i = close;
                }
            }
        }
        if (folded) {
            ARRAY_PUSH(folded, token);
        }
    }
    if (folded) {
        if (pp) {
            c_preprocessor_analysis_free(pp);
        }
        ARRAY_FREE(tokens->tokens);
        tokens->tokens = folded;
        ARRAY_FREE(tokens->next_significant);
        ARRAY_FREE(tokens->previous_significant);
        ARRAY_FREE(tokens->matching_delimiter);
        tokenization_build_significant_idx(tokens);
        tokenization_build_delimiter_idx(tokens);
        return true;
    }
    return false;
}

bool
csane_token_macro_name(Token *token) {
    bool has_upper = false;
    if (token->kind != TOKEN_IDENT || token->len <= 0) {
        return false;
    }

    for (int32 i = 0; i < token->len; i += 1) {
        char c = token->text[i];
        if (c >= 'a' && c <= 'z') {
            return false;
        }

        if (c >= 'A' && c <= 'Z') {
            has_upper = true;
        }
    }
    return has_upper;
}

bool
csane_token_path_init(CsaneTokenPath *path, Tokenization *tokens,
                      TokenRange bounds) {
    if (path == NULL) {
        return false;
    }

    *path = (CsaneTokenPath){0};
    if (!token_range_is_valid(tokens, bounds)) {
        return false;
    }

    path->tokens = tokens;
    path->bounds = bounds;
    return true;
}

bool
csane_token_path_append(CsaneTokenPath *path, TokenRange range) {
    TokenRange *last;
    if (path == NULL || path->tokens == NULL
        || !token_range_is_valid(path->tokens, range)
        || range.first < path->bounds.first || range.end > path->bounds.end) {
        return false;
    }
    if (range.first == range.end) {
        return true;
    }

    if (ARRAY_LEN(path->parts) > 0) {
        last = &path->parts[ARRAY_LEN(path->parts) - 1];
        if (range.first < last->end) {
            return false;
        }
        if (range.first == last->end) {
            last->end = range.end;
            return true;
        }
    }
    ARRAY_PUSH(path->parts, range);
    return true;
}

void
csane_token_path_free(CsaneTokenPath *path) {
    if (path == NULL) {
        return;
    }

    ARRAY_FREE(path->parts);
    *path = (CsaneTokenPath){0};
    return;
}

bool
csane_tokens_path_view(CsaneTokenView *view, CsaneTokenPath *path) {
    if (view == NULL) {
        return false;
    }

    *view = (CsaneTokenView){0};
    if (path == NULL || path->tokens == NULL
        || !token_range_is_valid(path->tokens, path->bounds)) {
        return false;
    }

    *view = (CsaneTokenView){path->tokens, path->bounds, path};
    return true;
}

bool
csane_tokens_view(CsaneTokenView *view, Tokenization *tokens,
                  TokenRange range) {
    if (view == NULL) {
        return false;
    }

    *view = (CsaneTokenView){0};
    if (!token_range_is_valid(tokens, range)) {
        return false;
    }

    *view = (CsaneTokenView){tokens, range, NULL};
    return true;
}

bool
csane_tokens_subview(CsaneTokenView *child, CsaneTokenView *parent,
                     TokenRange range) {
    if (child == NULL) {
        return false;
    }

    *child = (CsaneTokenView){0};
    if (parent == NULL || parent->tokens == NULL
        || !token_range_is_valid(parent->tokens, range)
        || range.first < parent->range.first
        || range.end > parent->range.end) {
        return false;
    }

    *child = *parent;
    child->range = range;
    return true;
}

CsaneTokenView
csane_tokens_full(Tokenization *tokens) {
    CsaneTokenView view = {0};
    if (tokens) {
        (void)csane_tokens_view(&view, tokens,
                                (TokenRange){0, ARRAY_LEN(tokens->tokens)});
    }
    return view;
}

static bool
csane_tokens_part(CsaneTokenView *view, int32 part, TokenRange *result) {
    TokenRange range;
    if (view == NULL || view->path == NULL || result == NULL
        || part < 0 || part >= ARRAY_LEN(view->path->parts)) {
        return false;
    }

    range = view->path->parts[part];
    if (range.first < view->range.first) {
        range.first = view->range.first;
    }
    if (range.end > view->range.end) {
        range.end = view->range.end;
    }
    if (range.first >= range.end) {
        return false;
    }

    *result = range;
    return true;
}

static bool
csane_tokens_contains(CsaneTokenView *view, int32 index) {
    int32 first = 0;
    int32 end;
    if (view == NULL || view->tokens == NULL || index < view->range.first
        || index >= view->range.end) {
        return false;
    }
    if (view->path == NULL) {
        return true;
    }
    if (ARRAY_LEN(view->path->parts) == 1) {
        return index >= view->path->parts[0].first
               && index < view->path->parts[0].end;
    }

    end = ARRAY_LEN(view->path->parts);
    while (first < end) {
        int32 middle = first + (end - first)/2;
        if (view->path->parts[middle].end <= index) {
            first = middle + 1;
        } else {
            end = middle;
        }
    }
    return first < ARRAY_LEN(view->path->parts)
           && view->path->parts[first].first <= index;
}

int32
csane_tokens_next(CsaneTokenView *view, int32 cursor) {
    TokenRange part;
    int32 next;
    int32 first = 0;
    int32 end;

    if (view->path == NULL) {
        return token_range_next_significant(view->tokens, view->range, cursor);
    }
    if (cursor >= view->range.end) {
        return view->range.end;
    }

    if (ARRAY_LEN(view->path->parts) == 2) {
        if (view->path->parts[0].end <= cursor) {
            first = 1;
        }
    } else if (ARRAY_LEN(view->path->parts) > 2) {
        end = ARRAY_LEN(view->path->parts);
        while (first < end) {
            int32 middle = first + (end - first)/2;
            if (view->path->parts[middle].end <= cursor) {
                first = middle + 1;
            } else {
                end = middle;
            }
        }
    }
    for (int32 i = first; i < ARRAY_LEN(view->path->parts); i += 1) {
        if (!csane_tokens_part(view, i, &part) || cursor >= part.end) {
            continue;
        }
        next = token_range_next_significant(view->tokens, part, cursor);
        if (next < part.end) {
            return next;
        }
    }
    return view->range.end;
}

int32
csane_tokens_previous(CsaneTokenView *view, int32 cursor) {
    TokenRange part;
    int32 previous;
    int32 last;

    if (view->path == NULL) {
        return token_range_previous_significant(view->tokens, view->range,
                                                cursor);
    }
    if (cursor <= view->range.first) {
        return view->range.first - 1;
    }

    last = ARRAY_LEN(view->path->parts) - 1;
    if (ARRAY_LEN(view->path->parts) == 2) {
        if (cursor <= view->path->parts[1].first) {
            last = 0;
        }
    } else if (ARRAY_LEN(view->path->parts) > 2) {
        int32 first = 0;
        int32 end = ARRAY_LEN(view->path->parts);
        while (first < end) {
            int32 middle = first + (end - first)/2;
            if (view->path->parts[middle].first < cursor) {
                first = middle + 1;
            } else {
                end = middle;
            }
        }
        last = first - 1;
    }
    for (int32 i = last; i >= 0; i -= 1) {
        if (!csane_tokens_part(view, i, &part) || cursor <= part.first) {
            continue;
        }
        previous = token_range_previous_significant(view->tokens, part, cursor);
        if (previous >= part.first) {
            return previous;
        }
    }
    return view->range.first - 1;
}

static bool
csane_tokens_pair(Token *open, Token *close) {
    return (TOKEN_IS(open, "(") && TOKEN_IS(close, ")"))
           || (TOKEN_IS(open, "[") && TOKEN_IS(close, "]"))
           || (TOKEN_IS(open, "{") && TOKEN_IS(close, "}"));
}

static int32
csane_tokens_match_forward(CsaneTokenView *view, int32 index) {
    Token *open = &view->tokens->tokens[index];
    int32 i = csane_tokens_next(view, index);
    while (i >= view->range.first && i < view->range.end) {
        Token *token = &view->tokens->tokens[i];
        if (token_is_open_delimiter(token)) {
            int32 close = csane_tokens_match_forward(view, i);
            if (close < 0) {
                return -1;
            }

            i = csane_tokens_next(view, close);
            continue;
        }
        if (token_is_close_delimiter(token)) {
            return csane_tokens_pair(open, token) ? i : -1;
        }

        i = csane_tokens_next(view, i);
    }
    return -1;
}

static int32
csane_tokens_match_reverse(CsaneTokenView *view, int32 index) {
    Token *close = &view->tokens->tokens[index];
    int32 i = csane_tokens_previous(view, index);
    while (i >= view->range.first && i < view->range.end) {
        Token *token = &view->tokens->tokens[i];
        if (token_is_close_delimiter(token)) {
            int32 open = csane_tokens_match_reverse(view, i);
            if (open < 0) {
                return -1;
            }

            i = csane_tokens_previous(view, open);
            continue;
        }
        if (token_is_open_delimiter(token)) {
            return csane_tokens_pair(token, close) ? i : -1;
        }

        i = csane_tokens_previous(view, i);
    }
    return -1;
}

int32
csane_tokens_match(CsaneTokenView *view, int32 index) {
    Token *token;
    Tokenization *tokens;
    TokenRange range;

    if (!csane_tokens_contains(view, index)) {
        return -1;
    }

    token = &view->tokens->tokens[index];
    tokens = view->tokens;
    range = view->range;
    /* A single clipped path part is a contiguous physical token range. */
    if (view->path == NULL
        || (ARRAY_LEN(view->path->parts) == 1
            && csane_tokens_part(view, 0, &range))) {
        if (token_is_open_delimiter(token)) {
            return token_range_matching_delimiter_forward(tokens, range, index);
        }
        if (token_is_close_delimiter(token)) {
            return token_range_matching_delimiter_reverse(tokens, range, index);
        }
        return -1;
    }
    if (token_is_open_delimiter(token)) {
        return csane_tokens_match_forward(view, index);
    }
    if (token_is_close_delimiter(token)) {
        return csane_tokens_match_reverse(view, index);
    }
    return -1;
}

bool
csane_tokens_group(CsaneTokenView *view, int32 open,
                   TokenRange *content, int32 *closing) {
    int32 close;
    if (!csane_tokens_contains(view, open)
        || !token_is_open_delimiter(&view->tokens->tokens[open])) {
        return false;
    }

    close = csane_tokens_match(view, open);
    if (close < 0) {
        return false;
    }

    if (content) {
        *content = (TokenRange){open + 1, close};
    }
    if (closing) {
        *closing = close;
    }
    return true;
}

TokenRange
csane_tokens_unwrap(CsaneTokenView *view, TokenRange range) {
    CsaneTokenView local;
    TokenRange trimmed;
    int32 first;
    int32 last;

    if (!csane_tokens_subview(&local, view, range)) {
        return range;
    }

    for (;;) {
        TokenRange in_result_trim;
        do {
            CsaneTokenView *in_view = &local;

            TokenRange result;
            int32 nested_first = csane_tokens_next(in_view,
                                                   in_view->range.first - 1);
            int32 nested_last;
            if (nested_first < in_view->range.first
                || nested_first >= in_view->range.end) {
                in_result_trim =
                    (TokenRange){in_view->range.end, in_view->range.end};
                break;
            }
            nested_last = csane_tokens_previous(in_view, in_view->range.end);
            result.first = nested_first;
            result.end = nested_last + 1;
            in_result_trim = result;
        } while (false);
        trimmed = in_result_trim;
        first = trimmed.first;
        last = trimmed.end - 1;
        if (first >= last || !TOKEN_IS(&view->tokens->tokens[first], "(")
            || csane_tokens_match(&local, first) != last) {
            break;
        }
        range = (TokenRange){first + 1, last};
        if (!csane_tokens_subview(&local, view, range)) {
            break;
        }
    }
    return range;
}

bool
csane_tokens_balanced(CsaneTokenView *view) {
    int32 i;

    if (view == NULL || view->tokens == NULL) {
        return false;
    }
    if (view->path == NULL) {
        return token_range_is_balanced(view->tokens, view->range);
    }

    i = csane_tokens_next(view, view->range.first - 1);
    while (i >= view->range.first && i < view->range.end) {
        Token *token = &view->tokens->tokens[i];
        if (token_is_open_delimiter(token)) {
            int32 close = csane_tokens_match(view, i);
            if (close < 0) {
                return false;
            }

            i = csane_tokens_next(view, close);
            continue;
        }
        if (token_is_close_delimiter(token)) {
            return false;
        }

        i = csane_tokens_next(view, i);
    }
    return true;
}

/* Scan contiguous ranges including trivia, like the underlying token-range
 * helpers. Path views skip inactive segments and trivia while preserving the
 * original token indices. */
static int32
csane_tokens_scan_next(CsaneTokenView *view, int32 cursor) {
    if (view->path == NULL) {
        return cursor + 1;
    }
    return csane_tokens_next(view, cursor);
}

static int32
csane_tokens_scan_first(CsaneTokenView *view) {
    if (view->path == NULL) {
        return view->range.first;
    }
    return csane_tokens_next(view, view->range.first - 1);
}

int32
csane_tokens_top_level(CsaneTokenView *view, int32 cursor,
                       char *text, int32 len) {
    int32 result;
    int32 i;

    if (view == NULL || view->tokens == NULL || text == NULL || len <= 0
        || !token_range_is_valid(view->tokens, view->range)) {
        return -1;
    }

    result = view->range.end;
    i = csane_tokens_scan_first(view);
    while (i < view->range.end) {
        Token *token = &view->tokens->tokens[i];
        if (result == view->range.end && i > cursor
            && TOKEN_IS(token, text, len)) {
            result = i;
        }
        if (token_is_open_delimiter(token)) {
            int32 close = csane_tokens_match(view, i);
            if (close < 0) {
                return -1;
            }

            i = close;
        } else if (token_is_close_delimiter(token)) {
            return -1;
        }
        i = csane_tokens_scan_next(view, i);
    }
    return result;
}

static bool
csane_tokens_empty(CsaneTokenView *view) {
    int32 first;
    if (view == NULL || view->tokens == NULL) {
        return true;
    }

    first = csane_tokens_next(view, view->range.first - 1);
    return first < view->range.first || first >= view->range.end;
}

int32
csane_tokens_split(CsaneTokenView *view, char *separator, int32 len,
                   TokenRange *items, int32 capacity) {
    int32 count = 0;
    int32 first;
    int32 i;

    if (view == NULL || view->tokens == NULL || separator == NULL || len <= 0
        || capacity < 0 || (capacity > 0 && items == NULL)
        || !token_range_is_valid(view->tokens, view->range)) {
        return -1;
    }
    if (csane_tokens_empty(view)) {
        return 0;
    }

    first = view->range.first;
    i = csane_tokens_scan_first(view);
    while (i < view->range.end) {
        Token *token = &view->tokens->tokens[i];
        if (token_is_open_delimiter(token)) {
            int32 close = csane_tokens_match(view, i);
            if (close < 0) {
                return -1;
            }

            i = close;
        } else if (token_is_close_delimiter(token)) {
            return -1;
        } else if (TOKEN_IS(token, separator, len)) {
            if (count < capacity) {
                items[count] = (TokenRange){first, i};
            }
            count += 1;
            first = i + 1;
        }
        i = csane_tokens_scan_next(view, i);
    }
    if (count < capacity) {
        items[count] = (TokenRange){first, view->range.end};
    }
    count += 1;
    return count;
}

int32
csane_tokens_arguments(CsaneTokenView *view, int32 open,
                       TokenRange *args, int32 capacity) {
    TokenRange content;
    CsaneTokenView inner;
    int32 count;

    if (view == NULL || view->tokens == NULL || capacity < 0
        || (capacity > 0 && args == NULL)
        || !csane_tokens_contains(view, open)
        || !TOKEN_IS(&view->tokens->tokens[open], "(")
        || !csane_tokens_group(view, open, &content, NULL)
        || !csane_tokens_subview(&inner, view, content)) {
        return -1;
    }
    if (csane_tokens_empty(&inner)) {
        return 0;
    }

    count = csane_tokens_split(&inner, SL(","), args, capacity);
    if (!BETWEEN(count, 0, capacity)) {
        return -1;
    }

    for (int32 i = 0; i < count; i += 1) {
        CsaneTokenView argument;
        if (!csane_tokens_subview(&argument, &inner, args[i])
            || csane_tokens_empty(&argument)) {
            return -1;
        }
    }
    return count;
}

static StrFlex16 *csane_token_assignments[] = {
    SFLIT16("="), SFLIT16("+="), SFLIT16("-="), SFLIT16("*="),
    SFLIT16("/="), SFLIT16("%="), SFLIT16("<<="), SFLIT16(">>="),
    SFLIT16("&="), SFLIT16("^="), SFLIT16("|="),
};

bool
csane_tokens_assignment(CsaneTokenView *view, TokenRange *left,
                        TokenRange *right, int32 *operator_idx) {
    int32 chosen;
    int32 i;
    TokenRange lhs;
    TokenRange rhs;
    CsaneTokenView lhs_view;
    CsaneTokenView rhs_view;

    if (view == NULL || view->tokens == NULL
        || !token_range_is_valid(view->tokens, view->range)) {
        return false;
    }

    chosen = view->range.end;
    i = csane_tokens_scan_first(view);
    while (i < view->range.end) {
        Token *token = &view->tokens->tokens[i];
        if (token_is_open_delimiter(token)) {
            int32 close = csane_tokens_match(view, i);
            if (close < 0) {
                return false;
            }

            i = close;
        } else if (token_is_close_delimiter(token)) {
            return false;
        } else if (chosen == view->range.end) {
            for (int32 j = 0; j < LENGTH(csane_token_assignments); j += 1) {
                StrFlex16 *op = csane_token_assignments[j];
                if (TOKEN_IS(token, op->data, op->len)) {
                    chosen = i;
                    break;
                }
            }
        }
        i = csane_tokens_scan_next(view, i);
    }
    if (chosen == view->range.end) {
        return false;
    }

    lhs = (TokenRange){view->range.first, chosen};
    rhs = (TokenRange){chosen + 1, view->range.end};
    if (!csane_tokens_subview(&lhs_view, view, lhs)
        || !csane_tokens_subview(&rhs_view, view, rhs)
        || csane_tokens_empty(&lhs_view) || csane_tokens_empty(&rhs_view)) {
        return false;
    }

    if (left) {
        *left = lhs;
    }
    if (right) {
        *right = rhs;
    }
    if (operator_idx) {
        *operator_idx = chosen;
    }
    return true;
}

SourceRange
csane_tokens_source(CsaneTokenView *view) {
    if (view == NULL || view->tokens == NULL) {
        return (SourceRange){0};
    }
    return token_range_source_range(view->tokens, view->range);
}

#endif /* CSANECHECK_TOKENS_C */
