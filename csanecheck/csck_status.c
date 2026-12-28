// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSANECHECK_STATUS_C)
#define CSANECHECK_STATUS_C

#include "cbase.h"
#include "csck.h"
#include "csck_tokens.h"

static bool
csane_status_is(CsaneFile *file, int32 token_idx, char *text, int32 text_len) {
    return token_idx >= 0 && token_idx < ARRAY_LEN(file->tokens->tokens)
           && TOKEN_IS(&file->tokens->tokens[token_idx], text, text_len);
}

/* A status member, label, or preprocessor occurrence is not a reference to
 * the local variable. Keep the source-order references independently of the
 * statement parser: uses in if/return and nested blocks must be visible. */
static bool
csane_status_reference(CsaneFile *file, int32 token_idx, TokenRange body) {
    Token *token = &file->tokens->tokens[token_idx];
    int32 previous;
    int32 next;

    if (token->kind != TOKEN_IDENT || !TOKEN_IS(token, "status")) {
        return false;
    }
    if (file->preprocessor->token_directives != NULL
        && file->preprocessor->token_directives[token_idx] >= 0) {
        return false;
    }

    previous = tokenization_previous_significant(file->tokens, token_idx);
    next = tokenization_next_significant(file->tokens, token_idx);
    if ((previous >= body.first
         && (csane_status_is(file, previous, SL("."))
             || csane_status_is(file, previous, SL("->"))))
        || (next < body.end && csane_status_is(file, next, SL(":")))) {
        return false;
    }
    return true;
}

static bool
csane_status_declaration(CsaneFile *file, int32 token, TokenRange body) {
    int32 previous = tokenization_previous_significant(file->tokens, token);
    int32 next = tokenization_next_significant(file->tokens, token);
    return previous >= body.first && next < body.end
           && csane_status_is(file, previous, SL("int32"))
           && csane_status_is(file, next, SL(";"));
}

/* Find the adjacent call/check pair in source tokens. Statement parsing can
 * lose sibling relationships near conditional branches and large functions,
 * so require exact token adjacency and stay inside the same code region. */
void
csane_status_check(CsaneFile *file) {
    CsaneTokenView view = csane_tokens_full(file->tokens);
    char resolved[PATH_MAX];
    bool cystemas = false;

    if (file->toplevel == NULL || file->regions == NULL) {
        return;
    }

    if (!file->in_cbase && realpath(file->path, resolved) != NULL) {
        int32 resolved_len = strlen32(resolved);
        int32 longest = -1;
        for (int32 i = 0;
             i < ARRAY_LEN(file->policy->project_roots.strings.items); i += 1) {
            StrFlex *root = file->policy->project_roots.strings.items[i];
            if (root->len > longest && resolved_len > root->len
                && BEGINS_WITH(resolved, resolved_len, root->data, root->len)
                && resolved[root->len] == '/') {
                char header[PATH_MAX];
                int32 len = SNPRINTF(header, "%s/src/cy_public.h", root->data);
                cystemas = len > 0 && len < SIZEOF(header)
                           && util_file_exists(header);
                longest = root->len;
            }
        }
    }
    for (int32 top_i =
        0; top_i < ARRAY_LEN(file->toplevel->items); top_i += 1) {
        CsaneTopItem *top = &file->toplevel->items[top_i];
        TokenRange body;

        do {
            TokenRange nested_body;
            int32 count = 0;
            int32 *refs;
            int32 used = 0;
            int32 declarations = 0;
            bool matches;

            if (top->kind != CSANE_TOP_FUNCTION_DEFINITION) {
                goto _i55_done;
            }
            nested_body = top->body;
            for (int32 i = nested_body.first; i < nested_body.end; i += 1) {
                count += csane_status_reference(file, i, nested_body);
            }
            if (count < 3 || !(count & 1)) {
                goto _i55_done;
            }
            refs = malloc2(count*SIZEOF(*refs));
            if (refs == NULL) {
                goto _i55_done;
            }
            for (int32 i = nested_body.first; i < nested_body.end; i += 1) {
                if (csane_status_reference(file, i, nested_body)) {
                    refs[used++] = i;
                }
            }
            for (int32 i = 0; i < count; i += 1) {
                declarations += csane_status_declaration(file, refs[i],
                                                         nested_body);
            }
            matches = declarations == 1
                      && csane_status_declaration(file, refs[0], nested_body);
            for (int32 i = 1; matches && i < count; i += 2) {
                bool in_result_pair;
                do {
                    int32 in_assignment = refs[i];
                    int32 in_use = refs[i + 1];

                    int32 next =
                        tokenization_next_significant(file->tokens,
                                                      in_assignment);
                    int32 terminators = 0;
                    SourceLocation a;
                    SourceLocation b;

                    if (next >= nested_body.end
                        || !csane_status_is(file, next, SL("="))) {
                        in_result_pair = false;
                        break;
                    }
                    for (int32 sep_i = next + 1; sep_i < in_use; sep_i += 1) {
                        terminators += csane_status_is(file, sep_i,
                                                       SL(";"));
                    }
                    /* A second completed statement can have side effects that
                     * would be
                      * reordered by inlining the assignment into the following
                      * use. */
                    if (terminators != 1) {
                        in_result_pair = false;
                        break;
                    }
                    a = tokenization_token_location(file->tokens,
                                                    in_assignment);
                    b = tokenization_token_location(file->tokens, in_use);
                    in_result_pair = b.line == a.line + 1;
                } while (false);
                matches = in_result_pair;
            }
            if (matches) {
                csane_rule_issue(file, file->tokens->tokens[refs[0]].offset,
                                 SL("STYLE-STATUS-TEMP"),
                                 "inline int32 status assignment/use pairs");
            }
            free2(refs, count*SIZEOF(*refs));
            _i55_done: ;
        } while (false);
        if (top->kind != CSANE_TOP_FUNCTION_DEFINITION) {
            continue;
        }
        body = top->body;
        for (int32 j = body.first; j < body.end; j += 1) {
            int32 previous;
            int32 eq;
            int32 call;
            int32 open;
            int32 close;
            int32 semicolon;
            int32 check;
            int32 name;
            int32 compare;
            int32 zero;
            int32 region;
            TokenRange condition;
            bool initialized;
            bool assert_check;

            if (!csane_status_is(file, j, SL("status"))) {
                continue;
            }
            region = csane_regions_at_token(file->regions, j);
            if (region < 0 || file->regions->items[region].kind
                              != CSANE_REGION_CODE) {
                continue;
            }
            previous = tokenization_previous_significant(file->tokens, j);
            initialized = csane_status_is(file, previous, SL("int32"));
            if (initialized) {
                previous = tokenization_previous_significant(file->tokens,
                                                             previous);
            }
            if (!csane_status_is(file, previous, SL(";"))
                && !csane_status_is(file, previous, SL("{"))
                && !csane_status_is(file, previous, SL("}"))
                && !csane_status_is(file, previous, SL(":"))
                && !(file->preprocessor != NULL
                     && file->preprocessor->token_directives != NULL
                     && previous >= 0
                     && file->preprocessor->token_directives[previous] >= 0)) {
                continue;
            }
            eq = tokenization_next_significant(file->tokens, j);
            call = tokenization_next_significant(file->tokens, eq);
            open = tokenization_next_significant(file->tokens, call);
            if (!csane_status_is(file, eq, SL("="))
                || call >= body.end
                || file->tokens->tokens[call].kind != TOKEN_IDENT
                || !csane_status_is(file, open, SL("("))) {
                continue;
            }
            close = csane_tokens_match(&view, open);
            if (close < 0 || close >= body.end) {
                continue;
            }
            semicolon = tokenization_next_significant(file->tokens, close);
            if (!csane_status_is(file, semicolon, SL(";"))) {
                continue;
            }
            check = tokenization_next_significant(file->tokens, semicolon);
            assert_check = csane_status_is(file, check, SL("ASSERT_EQ"));
            if ((!assert_check
                 && (initialized || !csane_status_is(file, check, SL("if"))))
                || csane_regions_at_token(file->regions, check) != region) {
                continue;
            }
            open = tokenization_next_significant(file->tokens, check);
            if (!csane_status_is(file, open, SL("("))) {
                continue;
            }
            close = csane_tokens_match(&view, open);
            if (close < 0 || close >= body.end) {
                continue;
            }
            condition = (TokenRange){open + 1, close};
            if (!assert_check) {
                condition = csane_tokens_unwrap(&view, condition);
            }
            name = token_range_first_significant(file->tokens, condition);
            compare = tokenization_next_significant(file->tokens, name);
            zero = tokenization_next_significant(file->tokens, compare);
            if (csane_status_is(file, name, SL("status"))
                && csane_status_is(file, compare,
                                   assert_check ? "," : "<", 1)
                && csane_status_is(file, zero, SL("0"))
                && tokenization_next_significant(file->tokens, zero)
                   >= condition.end) {
                if (assert_check) {
                    semicolon = tokenization_next_significant(file->tokens,
                                                              close);
                    if (csane_status_is(file, semicolon, SL(";"))
                        && csane_regions_at_token(file->regions, semicolon)
                           == region) {
                        char *message = cystemas
                            ? "use CY_RUN(function_call()) instead of "
                              "ASSERT_EQ(status, 0)"
                            : "use RUN(function_call()) instead of "
                              "ASSERT_EQ(status, 0)";
                        csane_rule_issue(file, file->tokens->tokens[j].offset,
                                         SL("STYLE-STATUS-RUN"), message);
                    }
                } else {
                    csane_rule_issue(file, file->tokens->tokens[j].offset,
                                     SL("STYLE-STATUS-IF"),
                                     "combine status assignment with the "
                                     "following if (status < 0) check");
                }
            }
        }
    }
}

/* An int32 status variable, with a name ending in "status", must be declared
 * in the outermost scope of the function. Macro bodies are not checked, and
 * each preprocessor branch starts at the nesting of its conditional. */
void
csane_status_scope_check(CsaneFile *file) {
    Tokenization *tokens = file->tokens;
    CsaneTokenView view = csane_tokens_full(tokens);
    int32 *branch_depths = NULL;

    if (file->toplevel == NULL || file->preprocessor == NULL
        || file->preprocessor->token_directives == NULL
        || csane_calls_generated(file->path, file->path_len)) {
        return;
    }

    for (int32 i = 0; i < ARRAY_LEN(file->toplevel->items); i += 1) {
        CsaneTopItem *top = &file->toplevel->items[i];
        int32 previous_directive = -1;
        int32 depth = 0;
        int32 parens = 0;

        if (top->kind != CSANE_TOP_FUNCTION_DEFINITION) {
            continue;
        }

        ARRAY_CLEAR(branch_depths);
        for (int32 j = top->body.first; j < top->body.end; j += 1) {
            Token *token = &tokens->tokens[j];
            int32 directive = file->preprocessor->token_directives[j];
            int32 previous;
            int32 next;

            if (directive >= 0) {
                if (directive == previous_directive) {
                    continue;
                }
                previous_directive = directive;
                switch (file->preprocessor->directives[directive].kind) {
                case C_PREPROCESSOR_DIRECTIVE_IF:
                case C_PREPROCESSOR_DIRECTIVE_IFDEF:
                case C_PREPROCESSOR_DIRECTIVE_IFNDEF:
                    ARRAY_PUSH(branch_depths, depth);
                    break;
                case C_PREPROCESSOR_DIRECTIVE_ELIF:
                case C_PREPROCESSOR_DIRECTIVE_ELSE:
                    if (ARRAY_LEN(branch_depths) > 0) {
                        depth = branch_depths[ARRAY_LEN(branch_depths) - 1];
                    }
                    break;
                case C_PREPROCESSOR_DIRECTIVE_ENDIF:
                    if (ARRAY_LEN(branch_depths) > 0) {
                        ARRAY_SET_COUNT(branch_depths,
                                        ARRAY_LEN(branch_depths) - 1);
                    }
                    break;
                case C_PREPROCESSOR_DIRECTIVE_UNDEF:
                case C_PREPROCESSOR_DIRECTIVE_INCLUDE:
                case C_PREPROCESSOR_DIRECTIVE_DEFINE:
                case C_PREPROCESSOR_DIRECTIVE_UNKNOWN:
                case C_PREPROCESSOR_DIRECTIVE_ERROR:
                case C_PREPROCESSOR_DIRECTIVE_LINE:
                case C_PREPROCESSOR_DIRECTIVE_PRAGMA:
                default:
                    break;
                }
                continue;
            }

            if (TOKEN_IS(token, "{")) {
                int32 close = csane_tokens_match(&view, j);

                previous = tokenization_previous_significant(tokens, j);
                if (previous >= 0
                    && tokens->tokens[previous].kind == TOKEN_IDENT
                    && !csane_status_is(file, previous, SL("struct"))
                    && !csane_status_is(file, previous, SL("union"))) {
                    previous = tokenization_previous_significant(tokens,
                                                                 previous);
                }
                if (BETWEEN(close, j, top->body.end)
                    && (csane_status_is(file, previous, SL("struct"))
                        || csane_status_is(file, previous, SL("union")))) {
                    /* Skip the members of a local type. */
                    j = close;
                    continue;
                }
                depth += 1;
            } else if (TOKEN_IS(token, "}")) {
                depth -= 1;
            } else if (TOKEN_IS(token, "(")) {
                parens += 1;
            } else if (TOKEN_IS(token, ")")) {
                parens -= 1;
            }

            if (token->kind != TOKEN_IDENT
                || !ENDS_WITH(token->text, token->len, "status")) {
                continue;
            }

            previous = tokenization_previous_significant(tokens, j);
            next = tokenization_next_significant(tokens, j);
            if (!csane_status_is(file, previous, SL("int32"))) {
                continue;
            }
            if (parens > 0) {
                /* A for loop variable, but not a function pointer argument. */
                if (!csane_status_is(file, next, SL("="))) {
                    continue;
                }
            } else if (depth <= 1
                       || (!csane_status_is(file, next, SL(";"))
                           && !csane_status_is(file, next, SL("="))
                           && !csane_status_is(file, next, SL(",")))) {
                continue;
            }
            csane_rule_issue(file, token->offset, SL("STYLE-STATUS-SCOPE"),
                             "declare int32 status variables at the top of the"
                             " function, not in a nested scope");
        }
    }
    ARRAY_FREE(branch_depths);
    return;
}

#endif /* CSANECHECK_STATUS_C */
