// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSANECHECK_MEMBER_DEPTH_C)
#define CSANECHECK_MEMBER_DEPTH_C

#include "cbase.h"
#include "csck.h"
#include "csck_tokens.h"

/* Count postfix field accesses backwards. A call or subscript keeps the
 * chain attached to its operand, but fields inside arguments and indices do
 * not belong to the chain. Parentheses count only when their entire content
 * is a member expression (possibly preceded by unary operators). */
static int32
csane_member_depth_before(CsaneTokenView *view, int32 last, int32 *first,
                          int32 groups) {
    Tokenization *tokens = view->tokens;
    int32 depth = 0;

    *first = last;
    while (last >= view->range.first && last < view->range.end) {
        Token *token = &tokens->tokens[last];
        int32 previous;
        int32 open;

        if (TOKEN_IS(token, "]")) {
            open = csane_tokens_match(view, last);
            if (open < 0) {
                break;
            }
            last = csane_tokens_previous(view, open);
            continue;
        }
        if (TOKEN_IS(token, ")")) {
            CsaneTokenView inner;
            int32 inner_last;
            int32 inner_first;
            int32 inner_depth;
            int32 inner_start;

            open = csane_tokens_match(view, last);
            if (open < 0) {
                break;
            }
            previous = csane_tokens_previous(view, open);
            if (previous >= view->range.first
                && (tokens->tokens[previous].kind == TOKEN_IDENT
                    || TOKEN_IS(&tokens->tokens[previous], ")")
                    || TOKEN_IS(&tokens->tokens[previous], "]"))) {
                last = previous;
                continue;
            }
            if (groups >= 32
                || !csane_tokens_subview(&inner, view,
                                         (TokenRange){open + 1, last})) {
                break;
            }
            inner_start = csane_tokens_next(&inner, open);
            inner_last = csane_tokens_previous(&inner, last);
            if (inner_start >= last || inner_last < inner_start) {
                break;
            }
            inner_depth = csane_member_depth_before(&inner, inner_last,
                                                    &inner_first, groups + 1);
            if (inner_first != inner_start) {
                break;
            }
            depth += inner_depth;
            *first = open;
            break;
        }
        if (token->kind != TOKEN_IDENT) {
            break;
        }
        *first = last;
        previous = csane_tokens_previous(view, last);
        if (previous < view->range.first
            || (!TOKEN_IS(&tokens->tokens[previous], ".")
                && !TOKEN_IS(&tokens->tokens[previous], "->"))) {
            break;
        }
        last = csane_tokens_previous(view, previous);
        if (last < view->range.first
            || (tokens->tokens[last].kind != TOKEN_IDENT
                && !TOKEN_IS(&tokens->tokens[last], ")")
                && !TOKEN_IS(&tokens->tokens[last], "]")
                && !TOKEN_IS(&tokens->tokens[last], "}"))) {
            return -1;
        }

        depth += 1;
        if (depth >= 6) {
            break;
        }
    }
    /* Recognize grouped dereferences such as (*obj->member).field without
     * treating binary multiplication as a unary prefix. */
    if (*first >= view->range.first) {
        int32 previous = csane_tokens_previous(view, *first);
        while (previous >= view->range.first
               && (TOKEN_IS(&tokens->tokens[previous], "*")
                   || TOKEN_IS(&tokens->tokens[previous], "&")
                   || TOKEN_IS(&tokens->tokens[previous], "!")
                   || TOKEN_IS(&tokens->tokens[previous], "~"))) {
            int32 before = csane_tokens_previous(view, previous);
            if (before >= view->range.first
                && (tokens->tokens[before].kind == TOKEN_IDENT
                    || TOKEN_IS(&tokens->tokens[before], ")")
                    || TOKEN_IS(&tokens->tokens[before], "]"))) {
                break;
            }
            *first = previous;
            previous = before;
        }
    }
    return depth;
}

void
csane_member_depth_check(CsaneFile *file) {
    CsaneRegions *regions = file->regions;
    Tokenization *tokens = file->tokens;

    for (int32 i = 0; i < ARRAY_LEN(tokens->tokens); i += 1) {
        Token *token = &tokens->tokens[i];
        CsaneTokenView view;
        TokenRange source_tokens;
        int32 region;
        int32 previous;
        int32 next;
        int32 first;
        int32 depth;
        int32 components = 1;

        if (!TOKEN_IS(token, ".") && !TOKEN_IS(token, "->")) {
            continue;
        }
        region = csane_regions_at_token(regions, i);
        if (region < 0) {
            continue;
        }
        source_tokens = regions->items[region].tokens;
        if ((regions->items[region].kind != CSANE_REGION_CODE
             && regions->items[region].kind != CSANE_REGION_MACRO_REPLACEMENT)
            || !csane_tokens_view(&view, tokens, source_tokens)) {
            continue;
        }
        previous = csane_tokens_previous(&view, i);
        next = csane_tokens_next(&view, i);
        if (previous < view.range.first || next >= view.range.end
            || tokens->tokens[next].kind != TOKEN_IDENT) {
            continue;
        }
        depth = csane_member_depth_before(&view, previous, &first, 0);
        if (depth < 0) {
            continue;
        }
        if (depth == 4) {
            csane_rule_issue(file, token->offset,
                             SL("STYLE-MEMBER-DEPTH"),
                             "member access may have at most four "
                             "consecutive . or -> operators; use an alias "
                             "or flatten the structure");
        }
        for (int32 j = 0; j < tokens->tokens[next].len; j += 1) {
            if (tokens->tokens[next].text[j] == '_') {
                components += 1;
            }
        }
        /* depth is the number of accesses before this final field.
         * Include this access and each underscore-separated name part. */
        if (depth + 1 + components >= 8) {
            /* Check the terminal name, not a longer intermediate field.
             * Calls, subscripts and grouping may carry the chain onward. */
            int32 after = csane_tokens_next(&view, next);
            bool extended = false;

            while (after < view.range.end) {
                Token *following = &tokens->tokens[after];
                int32 open;
                int32 before;

                if (TOKEN_IS(following, ".") || TOKEN_IS(following, "->")) {
                    extended = true;
                    break;
                }
                if (TOKEN_IS(following, "[")
                    || TOKEN_IS(following, "(")) {
                    int32 close = csane_tokens_match(&view, after);

                    if (close < 0) {
                        break;
                    }
                    after = csane_tokens_next(&view, close);
                    continue;
                }
                if (!TOKEN_IS(following, ")")) {
                    break;
                }
                open = csane_tokens_match(&view, after);
                if (open < 0 || open >= first) {
                    break;
                }
                before = csane_tokens_previous(&view, open);
                if (before >= view.range.first
                    && (tokens->tokens[before].kind == TOKEN_IDENT
                        || TOKEN_IS(&tokens->tokens[before], ")")
                        || TOKEN_IS(&tokens->tokens[before], "]"))) {
                    break;
                }
                after = csane_tokens_next(&view, after);
            }
            if (!extended) {
                csane_rule_issue(file, tokens->tokens[next].offset,
                                 SL("STYLE-MEMBER-NAME-DEPTH"),
                                 "member access count plus final field name "
                                 "components must be less than eight; shorten "
                                 "the name or use an alias");
            }
        }
    }
    return;
}

#endif /* CSANECHECK_MEMBER_DEPTH_C */
