// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(META_PREPROC_EVAL_C)
#define META_PREPROC_EVAL_C

#include "cbase.h"
#include "meta.h"

static CMacroBinding *
pp_binding(CMacroEnvironment *env, Token name) {
    for (int32 i = ARRAY_LEN(env->bindings); i > 0; i -= 1) {
        CMacroBinding *item = &env->bindings[i - 1];
        if (item->name.kind == name.kind
            && TOKEN_IS(item->name, name.text, name.len)) {
            return item;
        }
    }
    return NULL;
}

static CMacroBinding
pp_lookup(CMacroEnvironment *env, Token name) {
    CMacroBinding *item = pp_binding(env, name);
    enum CMacroState state = C_MACRO_UNDEFINED;
    bool reserved = name.len >= 2 && name.text[0] == '_'
                    && (name.text[1] == '_' || is_upper(name.text[1]));
    if (item) {
        return *item;
    }

    if (name.kind == TOKEN_IDENT && (env->unknown_defaults || reserved)) {
        state = C_MACRO_UNKNOWN;
    }
    return (CMacroBinding){
        .name = name,
        .state = state,
    };
}

void
c_macro_set(CMacroEnvironment *env, CMacroBinding value) {
    CMacroBinding *item = pp_binding(env, value.name);
    if (item) {
        *item = value;
    } else {
        ARRAY_PUSH(env->bindings, value);
    }
}

void
c_macro_environment_free(CMacroEnvironment *env) {
    ARRAY_FREE(env->bindings);
    *env = (CMacroEnvironment){0};
}

/* Join one feasible exit into the accumulated branch exits. */
static void
pp_join(CMacroEnvironment *result, CMacroEnvironment *arm, bool first) {
    if (first) {
        result->unknown_defaults = arm->unknown_defaults;
        result->has_include = arm->has_include;
        result->has_include_context = arm->has_include_context;
        for (int32 i = 0; i < ARRAY_LEN(arm->bindings); i += 1) {
            ARRAY_PUSH(result->bindings, arm->bindings[i]);
        }
        return;
    }

    for (int32 i = 0; i < ARRAY_LEN(arm->bindings); i += 1) {
        Token name = arm->bindings[i].name;
        if (!pp_binding(result, name)) {
            CMacroBinding prior = pp_lookup(result, name);
            ARRAY_PUSH(result->bindings, prior);
        }
    }
    for (int32 i = 0; i < ARRAY_LEN(result->bindings); i += 1) {
        CMacroBinding *a = &result->bindings[i];
        CMacroBinding b = pp_lookup(arm, a->name);
        if (a->state != b.state) {
            a->state = C_MACRO_UNKNOWN;
        }
        if (a->value.kind != b.value.kind || a->value.len != b.value.len
            || (a->value.len && !TOKEN_IS(a->value, b.value.text,
                                          b.value.len))) {
            a->value = (Token){0};
        }
    }
}

static Token
pp_expand(CMacroEnvironment *env, Token token) {
    for (int32 i = 0; token.kind == TOKEN_IDENT && i < 64; i += 1) {
        CMacroBinding item = pp_lookup(env, token);
        if (item.state == C_MACRO_UNDEFINED) {
            return (Token){
                .kind = TOKEN_LITERAL,
                .text = "0",
                .len = 1,
            };
        }
        if (item.state != C_MACRO_DEFINED) {
            return (Token){0};
        }

        token = item.value;
    }
    return token;
}

typedef struct PpCursor {
    Tokenization *tokens;
    TokenRange range;
    int32 index;
} PpCursor;

static Token
pp_peek(PpCursor *c) {
    if (c->index >= c->range.end) {
        return (Token){.text = ""};
    }
    return c->tokens->tokens[c->index];
}

static Token
pp_take(PpCursor *c) {
    Token token = pp_peek(c);
    if (c->index < c->range.end) {
        c->index = c_preprocessor_next_token(c->tokens, c->range, c->index);
    }
    return token;
}

static bool
pp_integer_suffix_valid(char *suffix) {
    bool has_u = false;
    int32 l_count = 0;
    char l_char = '\0';

    for (char *p = suffix; *p != '\0'; p += 1) {
        if ((*p == 'u') || (*p == 'U')) {
            if (has_u) {
                return false;
            }

            has_u = true;
        } else if ((*p == 'l') || (*p == 'L')) {
            if ((l_count == 2) || ((l_count == 1) && (*p != l_char))) {
                return false;
            }
            if ((l_count == 1) && (p[-1] != l_char)) {
                return false;
            }

            l_char = *p;
            l_count += 1;
        } else {
            return false;
        }
    }
    return true;
}

static bool
pp_angle_operand_is_literal(CMacroEnvironment *env, Token path) {
    Tokenization parts = tokenize(path.text, path.len);
    bool literal = true;

    for (int32 n = 0; n < ARRAY_LEN(parts.tokens); n += 1) {
        Token part = parts.tokens[n];
        if ((part.kind == TOKEN_IDENT
             && pp_lookup(env, part).state != C_MACRO_UNDEFINED)
            || token_is_trivia(&part)) {
            literal = false;
            break;
        }
    }
    free_tokenization(&parts);
    return literal;
}

static int64
pp_eval_has_include(PpCursor *c, CMacroEnvironment *env) {
    Token t;
    Token path;
    enum CPreprocessorIncludeKind kind;

    if ((env->has_include == NULL) || !TOKEN_IS(pp_take(c), "(")) {
        return -1;
    }

    t = pp_take(c);
    if ((t.kind == TOKEN_LITERAL) && (t.len > 2) && (t.text[0] == '"')
        && (t.text[t.len - 1] == '"')) {
        kind = C_PREPROCESSOR_INCLUDE_QUOTED;
        path = (Token){
            .text = t.text + 1,
            .len = t.len - 2,
        };
    } else if (TOKEN_IS(t, "<")) {
        int32 start = t.offset + t.len;
        int32 end = -1;
        while (c->index < c->range.end) {
            Token next = pp_take(c);
            if (TOKEN_IS(next, ">")) {
                end = next.offset;
                break;
            }
        }
        if (end <= start) {
            return -1;
        }

        kind = C_PREPROCESSOR_INCLUDE_ANGLED;
        path = (Token){
            .text = c->tokens->text + start,
            .len = end - start,
        };
    } else if (t.kind == TOKEN_IDENT) {
        path = pp_expand(env, t);
        if ((path.kind != TOKEN_LITERAL) || (path.len < 3)) {
            return -1;
        }

        if ((path.text[0] == '"') && (path.text[path.len - 1] == '"')) {
            kind = C_PREPROCESSOR_INCLUDE_QUOTED;
        } else if ((path.text[0] == '<') && (path.text[path.len - 1] == '>')) {
            if (!pp_angle_operand_is_literal(env, path)) {
                return -1;
            }

            kind = C_PREPROCESSOR_INCLUDE_ANGLED;
        } else {
            return -1;
        }
        path.text += 1;
        path.len -= 2;
    } else {
        return -1;
    }
    if (!TOKEN_IS(pp_take(c), ")")
        || (memchr64(path.text, '\n', path.len) != NULL)) {
        return -1;
    }
    return env->has_include(env->has_include_context, path, kind);
}

/* Unsupported operands or syntax make the whole condition unknown. */
static int64
pp_expression(PpCursor *c, CMacroEnvironment *env, int32 minimum, int32 depth) {
    Token t;
    int64 value;
    if (depth >= 64) {
        return -1;
    }

    t = pp_take(c);
    if (TOKEN_IS(t, "!")) {
        value = pp_expression(c, env, 11, depth + 1);
        if (value >= 0) {
            value = !value;
        }
    } else if (TOKEN_IS(t, "(")) {
        value = pp_expression(c, env, 1, depth + 1);
        if (!TOKEN_IS(pp_take(c), ")")) {
            return -1;
        }
    } else if (TOKEN_IS(t, "defined")) {
        enum CMacroState state;
        bool parens;
        t = pp_take(c);
        parens = TOKEN_IS(t, "(");
        if (parens) {
            t = pp_take(c);
        }
        if (t.kind != TOKEN_IDENT || (parens && !TOKEN_IS(pp_take(c), ")"))) {
            return -1;
        }

        if (TOKEN_IS(t, "__has_include") && (env->has_include != NULL)) {
            value = 1;
        } else {
            state = pp_lookup(env, t).state;
            value = state == C_MACRO_UNKNOWN ? -1 : state == C_MACRO_DEFINED;
        }
    } else if (TOKEN_IS(t, "__has_include")) {
        value = pp_eval_has_include(c, env);
    } else {
        char literal[96];
        char *end;
        uint64 number;
        t = pp_expand(env, t);
        value = -1;
        if (token_is_number(&t) && (t.len < SIZEOF(literal))) {
            /* strtoull needs a terminated token, including seeded values. */
            memcpy64(literal, t.text, t.len);
            literal[t.len] = '\0';
            errno = 0;
            number = strtoull(literal, &end, 0);
            if (!errno && (number <= INT64_MAX)
                && pp_integer_suffix_valid(end)) {
                value = (int64)number;
            }
        }
    }
    while (c->index < c->range.end) {
        int64 right;
        Token op = pp_peek(c);
        enum CBinaryOp binary = c_token_binary_op(&op);
        int32 precedence = c_binary_op_precedence(binary);
        if (precedence < minimum) {
            break;
        }
        pp_take(c);
        right = pp_expression(c, env, precedence + 1, depth + 1);
        if (binary == C_BINARY_OP_LOGICAL_OR) {
            if ((value > 0) || (right > 0)) {
                value = 1;
            } else if ((value < 0) || (right < 0)) {
                value = -1;
            } else {
                value = 0;
            }
        } else if (binary == C_BINARY_OP_LOGICAL_AND) {
            if ((value == 0) || (right == 0)) {
                value = 0;
            } else if ((value < 0) || (right < 0)) {
                value = -1;
            } else {
                value = 1;
            }
        } else if ((value < 0) || (right < 0)) {
            value = -1;
        } else if (binary == C_BINARY_OP_EQ) {
            value = value == right;
        } else if (binary == C_BINARY_OP_NE) {
            value = value != right;
        } else if (binary == C_BINARY_OP_LT) {
            value = value < right;
        } else if (binary == C_BINARY_OP_LE) {
            value = value <= right;
        } else if (binary == C_BINARY_OP_GT) {
            value = value > right;
        } else if (binary == C_BINARY_OP_GE) {
            value = value >= right;
        } else {
            return -1;
        }
    }
    return value;
}

typedef struct PpWalk {
    CPreprocessorAnalysis *analysis;
    Token identity;
    CIncludeVisitor include;
    void *context;
} PpWalk;

static bool
pp_walk(PpWalk *walk, CMacroEnvironment *env, int32 start, int32 end,
        bool possible, int32 depth) {
    CPreprocessorAnalysis *a = walk->analysis;
    Tokenization *tokens = a->tokenization;
    if (depth >= 128) {
        return false;
    }

    for (int32 i = start; i < end; i += 1) {
        CPreprocessorDirective *d = &a->directives[i];
        PpCursor c = {
            tokens,
            d->tokens,
            c_preprocessor_next_token(tokens, d->tokens, d->keyword_token),
        };
        switch (d->kind) {
        case C_PREPROCESSOR_DIRECTIVE_IF:
        case C_PREPROCESSOR_DIRECTIVE_IFDEF:
        case C_PREPROCESSOR_DIRECTIVE_IFNDEF: {
            /* Opening branches are ordered by directive index. */
            int32 lo = 0;
            int32 hi = ARRAY_LEN(a->branches);
            CMacroEnvironment joined = {0};
            bool forked = false;
            bool ok = true;
            int32 stop;
            while (lo < hi) {
                int32 mid = lo + (hi - lo)/2;
                if (a->branches[mid].directive_index < i) {
                    lo = mid + 1;
                } else {
                    hi = mid;
                }
            }
            stop = a->groups[a->branches[lo].group_index].endif_directive;
            for (int32 j = lo; j >= 0; j = a->branches[j].next_branch) {
                CPreprocessorBranch branch = a->branches[j];
                int32 next = branch.next_branch < 0
                             ? stop
                             : a->branches[branch.next_branch].directive_index;
                int64 truth = 1;
                d = &a->directives[branch.directive_index];
                c.range = d->tokens;
                c.index = c_preprocessor_next_token(tokens, c.range,
                                                    d->keyword_token);
                if (d->kind == C_PREPROCESSOR_DIRECTIVE_IFDEF
                    || d->kind == C_PREPROCESSOR_DIRECTIVE_IFNDEF) {
                    enum CMacroState state;
                    Token name = pp_take(&c);
                    if (name.kind != TOKEN_IDENT || c.index != c.range.end) {
                        ok = false;
                        break;
                    }
                    state = pp_lookup(env, name).state;
                    truth = state == C_MACRO_UNKNOWN
                            ? -1
                            : ((state == C_MACRO_DEFINED)
                               == (d->kind == C_PREPROCESSOR_DIRECTIVE_IFDEF));
                } else if (d->kind != C_PREPROCESSOR_DIRECTIVE_ELSE) {
                    if (c.index == c.range.end) {
                        ok = false;
                        break;
                    }
                    truth = pp_expression(&c, env, 1, 0);
                    if (c.index != c.range.end) {
                        truth = -1;
                    }
                }
                if (truth && (forked || truth < 0)) {
                    CMacroEnvironment arm = {0};
                    pp_join(&arm, env, true);
                    ok = pp_walk(walk, &arm, branch.directive_index + 1,
                                 next, true, depth + 1);
                    pp_join(&joined, &arm, !forked);
                    c_macro_environment_free(&arm);
                    forked = true;
                } else if (truth > 0) {
                    ok = pp_walk(walk, env, branch.directive_index + 1,
                                 next, possible, depth + 1);
                }
                if (!ok || truth > 0) {
                    break;
                }
                if (next == stop && forked) {
                    pp_join(&joined, env, false);
                }
            }
            if (forked) {
                c_macro_environment_free(env);
                *env = joined;
            }
            if (!ok) {
                return false;
            }

            i = stop;
            break;
        }
        case C_PREPROCESSOR_DIRECTIVE_DEFINE: {
            CMacroBinding item = {.state = C_MACRO_DEFINED};
            CPreprocessorDefine def;
            if (!c_preprocessor_define_info(tokens, d, &def)) {
                return false;
            }

            item.name = tokens->tokens[def.name_token];
            if (!def.function_like
                && def.replacement.first < def.replacement.end) {
                /* Reuse the include operand classifier on the replacement. */
                CPreprocessorInclude info;
                CPreprocessorDirective operand = *d;
                operand.kind = C_PREPROCESSOR_DIRECTIVE_INCLUDE;
                operand.keyword_token = def.name_token;
                if (c_preprocessor_include_info(tokens, &operand, &info)
                    && info.kind == C_PREPROCESSOR_INCLUDE_ANGLED) {
                    item.value = (Token){
                        .kind = TOKEN_LITERAL,
                        .text = tokens->text + info.path_source.start - 1,
                        .len = 2 + (info.path_source.end
                                    - info.path_source.start),
                    };
                } else if (def.replacement.end == def.replacement.first + 1) {
                    item.value = tokens->tokens[def.replacement.first];
                }
            }
            c_macro_set(env, item);
            break;
        }
        case C_PREPROCESSOR_DIRECTIVE_UNDEF: {
            Token name = pp_take(&c);
            if (name.kind != TOKEN_IDENT || c.index != c.range.end) {
                return false;
            }

            c_macro_set(env, (CMacroBinding){.name = name});
            break;
        }
        case C_PREPROCESSOR_DIRECTIVE_INCLUDE: {
            Token path;
            CPreprocessorInclude info;
            if (!c_preprocessor_include_info(tokens, d, &info)) {
                return false;
            }

            path = (Token){
                .text = tokens->text + info.path_source.start,
                .len = info.path_source.end - info.path_source.start,
            };
            if (info.kind == C_PREPROCESSOR_INCLUDE_COMPUTED) {
                path = pp_expand(env, pp_take(&c));
                if (c.index != c.range.end || path.kind != TOKEN_LITERAL
                    || path.len < 3) {
                    return false;
                }

                if (path.text[0] == '"' && path.text[path.len - 1] == '"') {
                    info.kind = C_PREPROCESSOR_INCLUDE_QUOTED;
                } else if (path.text[0] == '<'
                           && path.text[path.len - 1] == '>') {
                    /* Identifiers inside a macro-produced angle operand
                     * can expand again before header lookup. */
                    if (!pp_angle_operand_is_literal(env, path)) {
                        return false;
                    }

                    info.kind = C_PREPROCESSOR_INCLUDE_ANGLED;
                } else {
                    return false;
                }
                path.text += 1;
                path.len -= 2;
            }
            if (memchr64(path.text, '\n', path.len) != NULL) {
                return false;
            }
            if (!walk->include(walk->context, env, d, path, info.kind,
                               possible)) {
                return false;
            }

            break;
        }
        case C_PREPROCESSOR_DIRECTIVE_PRAGMA: {
            Token pragma = pp_take(&c);
            if (((TOKEN_IS(pragma, "clang") || TOKEN_IS(pragma, "GCC"))
                 && TOKEN_IS(pp_take(&c), "diagnostic"))
                || TOKEN_IS(pragma, "warning")
                || TOKEN_IS(pragma, "intrinsic")) {
                break;
            }
            if (TOKEN_IS(pragma, "once") && c.index == c.range.end) {
                c_macro_set(env, (CMacroBinding){
                    .name = walk->identity,
                    .state = C_MACRO_DEFINED,
                });
            } else {
                return false;
            }
            break;
        }
        case C_PREPROCESSOR_DIRECTIVE_LINE:
        case C_PREPROCESSOR_DIRECTIVE_ERROR:
            break;
        case C_PREPROCESSOR_DIRECTIVE_UNKNOWN:
            if ((d->keyword_token >= 0)
                && TOKEN_IS(tokens->tokens[d->keyword_token], "warning")) {
                break;
            }
            return false;
        case C_PREPROCESSOR_DIRECTIVE_ELIF:
        case C_PREPROCESSOR_DIRECTIVE_ELSE:
        case C_PREPROCESSOR_DIRECTIVE_ENDIF:
        default:
            /* Unknown directives can introduce files or alter macro state. */
            return false;
        }
    }
    return true;
}

bool
c_preprocessor_evaluate(CPreprocessorAnalysis *analysis, CMacroEnvironment *env,
                        char *file_id, bool possible, CIncludeVisitor include,
                        void *context) {
    Token id;
    enum CMacroState seen;
    PpWalk walk;
    if (analysis == NULL || analysis->tokenization == NULL || env == NULL
        || file_id == NULL || include == NULL
        || ARRAY_LEN(analysis->issues)) {
        return false;
    }

    /* Raw analysis keeps physical tokens. Joining token spellings across
     * a splice (e.g. a macro name) requires translation-phase tokenization. */
    for (int32 i = 0; i < analysis->tokenization->text_len; i += 1) {
        char *text = analysis->tokenization->text;
        int32 next = i + 1;
        if (text[i] != '\\' || next >= analysis->tokenization->text_len) {
            continue;
        }
        if (text[next] == '\r') {
            next += 1;
        }
        if (next < analysis->tokenization->text_len - 1 && text[next] == '\n'
            && i > 0 && !is_space(text[i - 1])
            && !is_space(text[next + 1])) {
            return false;
        }
    }
    for (int32 i = 0; i < ARRAY_LEN(analysis->directives); i += 1) {
        CPreprocessorDirective *d = &analysis->directives[i];
        if ((d->kind == C_PREPROCESSOR_DIRECTIVE_ELSE
             || d->kind == C_PREPROCESSOR_DIRECTIVE_ENDIF)
            && c_preprocessor_next_token(analysis->tokenization, d->tokens,
                                         d->keyword_token) != d->tokens.end) {
            return false;
        }

        if (d->kind == C_PREPROCESSOR_DIRECTIVE_UNKNOWN
            && d->keyword_token >= 0) {
            Token keyword = analysis->tokenization->tokens[d->keyword_token];
            if (TOKEN_IS(keyword, "elifdef") || TOKEN_IS(keyword, "elifndef")) {
                return false;
            }
        }
    }
    /* A collapsed directive token has no structural analysis. */
    for (int32 i = 0; i < ARRAY_LEN(analysis->tokenization->tokens); i += 1) {
        if (analysis->tokenization->tokens[i].kind == TOKEN_PREPROC) {
            return false;
        }
    }
    id = (Token){
        .kind = TOKEN_LITERAL,
        .text = file_id,
        .len = strlen32(file_id),
    };
    seen = pp_lookup(env, id).state;
    if (seen == C_MACRO_DEFINED) {
        return true;
    }
    if (seen == C_MACRO_UNKNOWN) {
        return false;
    }

    walk = (PpWalk){analysis, id, include, context};
    return pp_walk(&walk, env, 0, ARRAY_LEN(analysis->directives), possible, 0);
}
#endif
