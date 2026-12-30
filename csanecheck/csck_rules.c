// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSANECHECK_RULES_C)
#define CSANECHECK_RULES_C

#include "cbase.h"
#include "csck.h"

static bool
csane_token_text(Token *token, char *text, int32 text_len) {
    return token->len == text_len
           && !memcmp64(token->text, text, text_len);
}

static bool
csane_fixture_path(char *path, int32 len) {
    for (int32 i = 0; i < len; i += 1) {
        if ((i == 0 || path[i - 1] == '/')
            && BEGINS_WITH(path + i, len - i, "tests/fixtures/")) {
            return true;
        }
    }
    return false;
}

void
csane_print_location(char *path, int32 path_len, int32 line, int32 column,
                     bool color) {
    if (color) {
        fmt_printf(RED("%.*s") ":" GREEN("%d") ":" BLUE("%d") ":",
                   path_len, path, line, column);
    } else {
        fmt_printf("%.*s:%d:%d:", path_len, path, line, column);
    }
}

void
csane_rule_issue(CsaneFile *file, int32 offset,
                 char *code, int32 code_len, char *message) {
    SourceLocation loc;
    if (csane_policy_rule_allowed(file->policy, file->path, file->path_len,
                                  code, code_len, NULL)) {
        return;
    }

    offset = CLAMP(offset, 0, file->tokens->text_len);
    loc = tokenization_source_location(file->tokens, offset);
    csane_print_location(file->path, file->path_len, loc.line, loc.column + 1,
                         file->color);
    fmt_printf(" error[%.*s]: %s\n", code_len, code, message);
    file->violations += 1;
    return;
}

static void
csane_rule_source(CsaneFile *file) {
    char *text = file->tokens->text;
    int32 len = file->tokens->text_len;
    int32 newline_run = 0;

    for (int32 start = 0; start < len;) {
        int32 end = start;
        int32 trailing;
        int32 tab = -1;
        while ((end < len) && (text[end] != '\n')) {
            if ((tab < 0) && (text[end] == '\t')) {
                tab = end;
            }
            end += 1;
        }
        trailing = end;
        while ((trailing > start)
               && ((text[trailing - 1] == ' ')
                   || (text[trailing - 1] == '\t')
                   || (text[trailing - 1] == '\r'))) {
            trailing -= 1;
        }
        if (file->column_limit > 0
            && end - start > file->column_limit) {
            int32 columns = 0;
            /* Count UTF-8 scalar starts. Treat invalid UTF-8 as bytes. */
            for (int32 i = start; i < end; i += 1) {
                if (((uint8)text[i] & 0xc0) != 0x80) {
                    columns += 1;
                }
            }
            if (columns > file->column_limit) {
                csane_rule_issue(file, start, SL("SRC-COLUMNS"),
                                 "line exceeds allowed column limit");
            }
        }
        if (tab >= 0) {
            csane_rule_issue(file, tab, SL("SRC-TABS"),
                             "tab character is forbidden");
        }
        if (trailing < end) {
            csane_rule_issue(file, trailing, SL("SRC-TRAILING"),
                             "trailing whitespace");
        }
        if (end < len) {
            if (end == start || (end == start + 1 && text[start] == '\r')) {
                newline_run += 1;
            } else {
                newline_run = 1;
            }
            if (newline_run >= 3) {
                csane_rule_issue(file, end, SL("SRC-EXCESS-NEWLINES"),
                                 "more than two consecutive newlines");
            }
        }
        start = end + (end < len);
    }
    if (file->is_ryu && (len > 0) && text[len - 1] != '\n') {
        csane_rule_issue(file, len - 1, SL("RYU-FINAL-NEWLINE"),
                         "missing final newline");
    }
    return;
}

/* A physical line counts once if it contains a real comment token after the
 * first comment in the file. Blank lines do not lower the density, and tokens
 * distinguish comments from comment-like characters in literals.
 */
static void
csane_rule_comment_ratio(CsaneFile *file) {
    Tokenization *tokens = file->tokens;
    char *text = tokens->text;
    int32 len = tokens->text_len;
    int32 limit;
    int32 physical_lines = 0;
    int32 lines = 0;
    int32 comments = 0;
    int32 cursor = 0;
    bool first_comment = true;

    if (!ENDS_WITH(file->path, file->path_len, ".h")
        && !ENDS_WITH(file->path, file->path_len, ".c")) {
        return;
    }

    for (int32 start = 0; start < len;) {
        int32 end = start;
        bool nonblank = false;
        bool commented = false;

        while (end < len && text[end] != '\n') {
            if (!char_is_horizontal_space(text[end])) {
                nonblank = true;
            }
            end += 1;
        }
        while (cursor < ARRAY_LEN(tokens->tokens)
               && tokens->tokens[cursor].offset < end) {
            if (tokens->tokens[cursor].kind == TOKEN_COMMENT) {
                Token *token = &tokens->tokens[cursor];
                if (first_comment) {
                    if ((token->len >= 2 && token->text[0] == '/'
                         && token->text[1] == '/')
                        || (token->len >= 2
                            && token->text[token->len - 2] == '*'
                            && token->text[token->len - 1] == '/')) {
                        first_comment = false;
                    }
                } else {
                    commented = true;
                }
            }
            cursor += 1;
        }
        physical_lines += 1;
        if (nonblank) {
            lines += 1;
            if (commented) {
                comments += 1;
            }
        }
        start = end + (end < len);
    }
    if (physical_lines < 100) {
        limit = 50;
    } else if (ENDS_WITH(file->path, file->path_len, ".h")) {
        limit = (physical_lines < 1000) ? 45 : 35;
    } else if (physical_lines < 1000) {
        limit = 15;
    } else if (physical_lines < 5000) {
        limit = 8;
    } else {
        limit = 4;
    }
    if (lines > 0 && (int64)comments*100 > (int64)limit*lines) {
        char message[160];
        fmt_snprintf(message, SIZEOF(message),
                     "%d of %d nonblank lines contain comments; "
                     "exceeds %d%% limit", comments, lines, limit);
        csane_rule_issue(file, 0, SL("SRC-COMMENT-RATIO"), message);
    }
    return;
}

/* Perl masks comments and quoted literals, then looks for directives at
 * physical line starts. Match that policy even inside a continued macro
 * replacement, without requiring the preprocessor to accept the directive.
 * Keep the lookup cursor monotonic so the scan is linear in source size.
 */
static bool
csane_source_masked(Tokenization *tokens, int32 *cursor, int32 offset) {
    Token *token;

    while (*cursor < ARRAY_LEN(tokens->tokens)
           && tokens->tokens[*cursor].offset
              + tokens->tokens[*cursor].len <= offset) {
        *cursor += 1;
    }
    if (*cursor >= ARRAY_LEN(tokens->tokens)) {
        return false;
    }

    token = &tokens->tokens[*cursor];
    if (token->offset > offset) {
        return false;
    }
    if (token->kind == TOKEN_COMMENT) {
        return true;
    }
    return token->kind == TOKEN_LITERAL
           && literal_quote_idx(token->text, token->len, 0) >= 0;
}

static bool
csane_source_horizontal(char c) {
    return c == ' ' || c == '\t';
}

/* Return the first character of the directive keyword, or -1. */

static bool
csane_source_keyword(char *text, int32 end, int32 index,
                     char *word, int32 word_len) {
    return index >= 0 && index + word_len <= end
           && !memcmp64(text + index, word, word_len)
           && (index + word_len == end
               || !char_is_identifier_body(text[index + word_len]));
}

/* Compiler detection belongs in platform_detection.h. Elsewhere, use the
 * CC_* booleans instead of checking whether compiler macros are defined.
 * Reading only conditional directive tokens also handles line continuations
 * and ignores compiler names inside comments and string literals.
 */
static char *
csane_compiler_flag(Token *token) {
    if (TOKEN_IS(token, "__clang__")) {
        return "CC_CLANG";
    }
    if (TOKEN_IS(token, "__GNUC__")) {
        return "CC_GCC";
    }
    if (TOKEN_IS(token, "__TINYC__")) {
        return "CC_TCC";
    }
    if (TOKEN_IS(token, "_MSC_VER")) {
        return "CC_MSVC";
    }
    return NULL;
}

static int32
csane_compiler_previous(Tokenization *tokens, int32 index) {
    index = tokenization_previous_significant(tokens, index);
    while (c_preprocessor_token_is_line_splice(tokens, index)) {
        index = tokenization_previous_significant(tokens, index);
    }
    return index;
}

static void
csane_rule_preprocessor(CsaneFile *file) {
    Tokenization *tokens = file->tokens;
    CPreprocAnalysis *pp = file->preprocessor;
    char *text = file->tokens->text;
    int32 len = file->tokens->text_len;
    int32 cursor = 0;

    for (int32 start = 0; start < len;) {
        int32 _i46_result;
        int32 end = start;
        int32 keyword;

        while (end < len && text[end] != '\n') {
            end += 1;
        }
        do {
            int32 *_i46_cursor = &cursor;

            char *nested_text = file->tokens->text;
            int32 i = start;
            while (i < end && (csane_source_horizontal(nested_text[i])
                               || csane_source_masked(file->tokens,
                                                      _i46_cursor, i))) {
                i += 1;
            }
            if (i >= end || nested_text[i] != '#') {
                _i46_result = -1;
                goto _i46_done;
            }
            i += 1;
            while (i < end && (csane_source_horizontal(nested_text[i])
                               || csane_source_masked(file->tokens,
                                                      _i46_cursor, i))) {
                i += 1;
            }
            if (i >= end || csane_source_masked(file->tokens, _i46_cursor, i)) {
                _i46_result = -1;
                goto _i46_done;
            }
            _i46_result = i;
            goto _i46_done;
            _i46_done: ;
        } while (false);
        keyword = _i46_result;
        if (csane_source_keyword(text, end, keyword, SL("ifdef"))
            || csane_source_keyword(text, end, keyword, SL("ifndef"))) {
            csane_rule_issue(file, start, SL("PP-DEFINED"),
                             "use #if defined or #if !defined");
        }
        /* The Ryu rule is a raw-line check in Perl, not a parsed-directive
         * check. Comments between # and endif therefore do not qualify.
         */
        if (file->is_ryu) {
            int32 i = start;
            while (i < end && char_is_horizontal_space(text[i])) {
                i += 1;
            }
            if (i < end && text[i] == '#') {
                i += 1;
                while (i < end && char_is_horizontal_space(text[i])) {
                    i += 1;
                }
                if (csane_source_keyword(text, end, i, SL("endif"))) {
                    for (int32 j = i + 5; j + 1 < end; j += 1) {
                        if (text[j] == '/' && text[j + 1] == '/') {
                            csane_rule_issue(file, j,
                                             SL("RYU-ENDIF-COMMENT"),
                                             "use a block comment after "
                                             "#endif");
                            break;
                        }
                    }
                }
            }
        }
        start = end + (end < len);
    }
    for (int32 i = 0; i < ARRAY_LEN(pp->directives); i += 1) {
        CPreprocDirective *directive = &pp->directives[i];
        bool direct = directive->kind == C_PREPROC_DIRECTIVE_IFDEF
                      || directive->kind == C_PREPROC_DIRECTIVE_IFNDEF;

        if (!direct && directive->kind != C_PREPROC_DIRECTIVE_IF
            && directive->kind != C_PREPROC_DIRECTIVE_ELIF) {
            continue;
        }
        for (int32 j = directive->keyword_token + 1;
             j < directive->tokens.end; j += 1) {
            Token *token = &tokens->tokens[j];
            char *flag;
            int32 previous;
            bool defined_macro = direct;

            if (token->kind != TOKEN_IDENT
                || (flag = csane_compiler_flag(token)) == NULL) {
                continue;
            }
            if (!defined_macro) {
                previous = csane_compiler_previous(tokens, j);
                if (previous >= 0
                    && TOKEN_IS(&tokens->tokens[previous], "(")) {
                    previous = csane_compiler_previous(tokens, previous);
                }
                defined_macro = previous >= 0
                                && previous > directive->keyword_token
                                && TOKEN_IS(&tokens->tokens[previous],
                                            "defined");
            }
            if (defined_macro) {
                char message[96];
                fmt_snprintf(message, SIZEOF(message),
                             "use %s instead of checking "
                             "compiler macro definedness",
                             flag);
                csane_rule_issue(file, token->offset,
                                 SL("PP-COMPILER-MACRO"), message);
            }
        }
    }
    /* Compare physical line-splice columns within each #define. The first
     * backslash establishes the column; other directives are unrelated.
     */
    for (int32 i = 0; i < ARRAY_LEN(pp->directives); i += 1) {
        CPreprocDirective *directive = &pp->directives[i];
        int32 column = -1;

        if (directive->kind != C_PREPROC_DIRECTIVE_DEFINE) {
            continue;
        }
        for (int32 start = directive->source.start;
             start < directive->source.end;) {
            int32 end = start;
            int32 backslash;

            while (end < directive->source.end && text[end] != '\n') {
                end += 1;
            }
            backslash = end - 1;
            if (backslash >= start && text[backslash] == '\r') {
                backslash -= 1;
            }
            if (backslash >= start && text[backslash] == '\\') {
                int32 current = backslash - start;
                if (column < 0) {
                    column = current;
                } else if (current != column) {
                    csane_rule_issue(file, backslash,
                                     SL("FMT-MACRO-BACKSLASH-ALIGN"),
                                     "align macro continuation backslashes "
                                     "in the same column");
                }
            }
            start = end + (end < directive->source.end);
        }
    }
    return;
}

/* Avoid treating an isolated macro alias or keyword table entry as a
 * sizeof operator. The next token must be a plausible unary operand.
 */

static void
csane_rule_sizeof(CsaneFile *file) {
    if (file->is_ryu) {
        return;
    }

    for (int32 i = 0; i < ARRAY_LEN(file->tokens->tokens); i += 1) {
        Token *token = &file->tokens->tokens[i];
        bool _i47_predicate = !csane_token_text(token, SL("sizeof"));
        if (!_i47_predicate) {
            _i47_predicate = token->kind != TOKEN_IDENT;
        }
        if (!_i47_predicate) {
            bool _i47_result;
            do {
                int32 _i47_token_idx = i;

                CPreprocAnalysis *pp = file->preprocessor;
                int32 directive_idx;
                CPreprocDirective *directive;
                CPreprocDefine define;
                Token *name;

                if (pp->token_directives == NULL) {
                    _i47_result = false;
                    goto _i47_done;
                }
                directive_idx = pp->token_directives[_i47_token_idx];
                if (directive_idx < 0
                    || directive_idx >= ARRAY_LEN(pp->directives)) {
                    _i47_result = false;
                    goto _i47_done;
                }
                directive = &pp->directives[directive_idx];
                if (directive->kind != C_PREPROC_DIRECTIVE_DEFINE
                    || !c_preprocessor_define_info(file->tokens, directive,
                                                   &define)
                    || define.name_token < 0) {
                    _i47_result = false;
                    goto _i47_done;
                }
                name = &file->tokens->tokens[define.name_token];
                _i47_result = csane_token_text(name, SL("SIZEOF"));
                goto _i47_done;
                _i47_done: ;
            } while (false);
            _i47_predicate = _i47_result;
        }
        if (!_i47_predicate) {
            bool _i48_result;
            do {
                int32 _i48_idx = i;

                Tokenization *tokens = file->tokens;
                int32 next = tokenization_next_significant(tokens, _i48_idx);
                Token *nested_token = NULL;
                if (next >= ARRAY_LEN(tokens->tokens)) {
                    _i48_result = false;
                    goto _i48_done;
                }
                if ((file->preprocessor->token_roles != NULL)
                    && (file->preprocessor->token_directives != NULL)
                    && (file->preprocessor->token_roles[_i48_idx]
                        == C_PP_TOKEN_MACRO_REPLACEMENT)
                    && (file->preprocessor->token_directives[_i48_idx]
                        != file->preprocessor->token_directives[next])) {
                    _i48_result = false;
                    goto _i48_done;
                }
                nested_token = &tokens->tokens[next];
                if ((nested_token->kind == TOKEN_IDENT)
                    || (nested_token->kind == TOKEN_LITERAL)) {
                    _i48_result = true;
                    goto _i48_done;
                }
                _i48_result = csane_token_text(nested_token, SL("("))
                       || csane_token_text(nested_token, SL("*"))
                       || csane_token_text(nested_token, SL("&"))
                       || csane_token_text(nested_token, SL("+"))
                       || csane_token_text(nested_token, SL("-"))
                       || csane_token_text(nested_token, SL("!"))
                       || csane_token_text(nested_token, SL("~"));
                goto _i48_done;
                _i48_done: ;
            } while (false);
            _i47_predicate = !_i48_result;
        }
        if (_i47_predicate) {
            continue;
        }
        /* Perl checks directive conditions and macro names as raw code too.
         * Exclude only the SIZEOF wrapper's own definition and vendored Ryu.
         */
        csane_rule_issue(file, token->offset, SL("PP-SIZEOF"),
                         "use SIZEOF instead of sizeof");
    }
    return;
}

/* API checks use original tokens, even when unrelated syntax is opaque.
 * A function-like name is only a call when it is not a member, declarator,
 * macro parameter, or named top-level function declaration/definition.
 */
static bool
csane_api_known_type(CsaneFile *file, int32 index) {
    Token *token;
    if (index < 0 || index >= ARRAY_LEN(file->tokens->tokens)) {
        return false;
    }

    token = &file->tokens->tokens[index];
    return csane_type_name(token)
           || csane_type_hints_typedef(file->type_hints, token);
}

enum CsaneApiUse
csane_api_classify(CsaneFile *file, int32 index) {
    enum CsaneApiUse _i49_result;
    Tokenization *tokens = file->tokens;
    Token *name = &tokens->tokens[index];
    int32 next;
    int32 call_open;
    int32 before;
    TokenRange range;

    if (name->kind != TOKEN_IDENT) {
        return CSANE_API_NOT_CALL;
    }

    if (file->preprocessor->token_roles != NULL) {
        enum CPreprocTokenRole role = file->preprocessor->token_roles[index];
        if (role == C_PP_TOKEN_DIRECTIVE
            || role == C_PP_TOKEN_MACRO_PARAMETERS) {
            return CSANE_API_NOT_CALL;
        }
    }
    next = tokenization_next_significant(tokens, index);
    if (next >= ARRAY_LEN(tokens->tokens)) {
        return CSANE_API_NOT_CALL;
    }

    if (TOKEN_IS(&tokens->tokens[next], ")")) {
        int32 opening = tokenization_previous_significant(tokens, index);
        if (opening < 0 || !TOKEN_IS(&tokens->tokens[opening], "(")) {
            return CSANE_API_NOT_CALL;
        }

        next = tokenization_next_significant(tokens, next);
    }
    if (next >= ARRAY_LEN(tokens->tokens)
        || !TOKEN_IS(&tokens->tokens[next], "(")) {
        return CSANE_API_NOT_CALL;
    }

    call_open = next;
    if (file->preprocessor->token_roles != NULL) {
        enum CPreprocTokenRole role = file->preprocessor->token_roles[index];
        if (role == C_PP_TOKEN_MACRO_REPLACEMENT
            && file->preprocessor->token_directives[index]
               != file->preprocessor->token_directives[call_open]) {
            return CSANE_API_UNRESOLVED;
        }
    }
    before = tokenization_previous_significant(tokens, index);
    if (before >= 0
        && (TOKEN_IS(&tokens->tokens[before], ".")
            || TOKEN_IS(&tokens->tokens[before], "->"))) {
        return CSANE_API_NOT_CALL;
    }

    range = (TokenRange){0, ARRAY_LEN(tokens->tokens)};
    if (token_range_matching_delimiter_forward(tokens, range, call_open) < 0) {
        return CSANE_API_UNRESOLVED;
    }

    do {
        int32 nested_before;
        int32 _i49_name = index;

        Tokenization *nested_tokens = file->tokens;
        int32 in_result_token;
        {
            CsaneFile *in_file = file;
            int32 in_idx = _i49_name;

            Tokenization *nested_tokens_2 = in_file->tokens;
            int32 previous = tokenization_previous_significant(nested_tokens_2,
                                                               in_idx);
            while (previous >= 0 && in_file->preprocessor->token_roles != NULL
                   && in_file->preprocessor->token_roles[previous]
                          == C_PP_TOKEN_DIRECTIVE) {
                previous = tokenization_previous_significant(nested_tokens_2,
                                                             previous);
            }
            in_result_token = previous;
        }
        nested_before = in_result_token;
        if (nested_before < 0) {
            _i49_result = CSANE_API_DIRECT_CALL;
            goto _i49_done;
        }
        if (csane_api_known_type(file, nested_before)) {
            _i49_result = CSANE_API_NOT_CALL;
            goto _i49_done;
        }
        if (TOKEN_IS(&nested_tokens->tokens[nested_before], "*")) {
            int32 earlier = tokenization_previous_significant(nested_tokens,
                                                              nested_before);
            if (earlier >= 0
                && (csane_api_known_type(file, earlier)
                    || TOKEN_IS(&nested_tokens->tokens[earlier], "("))) {
                _i49_result = CSANE_API_NOT_CALL;
                goto _i49_done;
            }
        }
        for (int32 i = 0; i < ARRAY_LEN(file->toplevel->items); i += 1) {
            CsaneTopItem *item = &file->toplevel->items[i];
            if (item->name_token == _i49_name
                && (item->kind == CSANE_TOP_FUNCTION_DEFINITION
                    || item->kind == CSANE_TOP_FUNCTION_DECLARATION)) {
                _i49_result = CSANE_API_NOT_CALL;
                goto _i49_done;
            }
        }
        if (nested_tokens->tokens[nested_before].kind == TOKEN_IDENT
            && !TOKEN_IS(&nested_tokens->tokens[nested_before], "return")
            && !TOKEN_IS(&nested_tokens->tokens[nested_before], "case")
            && !TOKEN_IS(&nested_tokens->tokens[nested_before], "sizeof")) {
            _i49_result = CSANE_API_UNRESOLVED;
            goto _i49_done;
        }
        _i49_result = CSANE_API_DIRECT_CALL;
        goto _i49_done;
        _i49_done: ;
    } while (false);
    return _i49_result;
}

/* CG039: libc's printf-family calls belong in cbase wrappers, not in
 * project code. This includes ISO C, POSIX/GNU, and wide-character forms.
 * Match exact identifiers so project formatters such as fmt_printf and
 * str_printf are unaffected. */
static void
csane_rule_calls(CsaneFile *file) {
    for (int32 i = 0; i < ARRAY_LEN(file->tokens->tokens); i += 1) {
        Token *token = &file->tokens->tokens[i];
        bool never;
        CsanePaths *names = &file->policy->cbase_names;
        bool restricted;
        bool libc_printf;

        if (token->kind != TOKEN_IDENT) {
            continue;
        }
        never = csane_token_name_in(token, &file->policy->never_names);
        restricted = !file->in_cbase && csane_token_name_in(token, names);
        libc_printf = !file->in_cbase
                      && (TOKEN_IS(token, "printf")
                          || TOKEN_IS(token, "fprintf")
                          || TOKEN_IS(token, "sprintf")
                          || TOKEN_IS(token, "snprintf")
                          || TOKEN_IS(token, "vprintf")
                          || TOKEN_IS(token, "vfprintf")
                          || TOKEN_IS(token, "vsprintf")
                          || TOKEN_IS(token, "vsnprintf")
                          || TOKEN_IS(token, "dprintf")
                          || TOKEN_IS(token, "vdprintf")
                          || TOKEN_IS(token, "asprintf")
                          || TOKEN_IS(token, "vasprintf")
                          || TOKEN_IS(token, "wprintf")
                          || TOKEN_IS(token, "fwprintf")
                          || TOKEN_IS(token, "swprintf")
                          || TOKEN_IS(token, "vwprintf")
                          || TOKEN_IS(token, "vfwprintf")
                          || TOKEN_IS(token, "vswprintf"));
        if ((!never && !restricted && !libc_printf)
            || csane_api_classify(file, i) != CSANE_API_DIRECT_CALL) {
            continue;
        }
        if (never) {
            csane_rule_issue(file, token->offset, SL("API-NEVER"),
                             "function must never be used");
        } else if (restricted) {
            csane_rule_issue(file, token->offset, SL("API-CBASE-ONLY"),
                             "function is allowed only inside cbase");
        } else {
            csane_rule_issue(file, token->offset, SL("API-LIBC-PRINTF"),
                             "use cbase formatting instead of libc printf");
        }
    }
}

/* Project-specific words from forbid-word. Comments and string literals are
 * single tokens and never match; macro definitions are checked. */
static void
csane_rule_forbidden_words(CsaneFile *file) {
    Tokenization *tokens = file->tokens;
    CsanePolicy *policy = file->policy;
    char resolved[PATH_MAX];
    int32 resolved_len;

    if (ARRAY_LEN(policy->forbidden_words) <= 0
        || realpath(file->path, resolved) == NULL) {
        return;
    }

    resolved_len = strnlen32(resolved, PATH_MAX);
    for (int32 i = 0; i < ARRAY_LEN(policy->forbidden_words); i += 1) {
        CsaneForbiddenWord *rule = &policy->forbidden_words[i];

        if (!csane_policy_word_forbidden(rule, resolved, resolved_len)) {
            continue;
        }
        for (int32 j = 0; j < ARRAY_LEN(tokens->tokens); j += 1) {
            Token *token = &tokens->tokens[j];

            if (TOKEN_IS(token, rule->word, rule->word_len)) {
                csane_rule_issue(file, token->offset,
                                 SL("STYLE-FORBIDDEN-WORD"),
                                 rule->message.data);
            }
        }
    }
    return;
}

static bool
csane_zero_member(Token *token) {
    return TOKEN_IS(token, ".") || TOKEN_IS(token, "->");
}

/* Variable, member or called name compared on the left of the operator, or -1.
 * The right operand of % and - is not the compared value. */
static int32
csane_zero_name_left(CsaneTokenView *view, int32 op) {
    Token *tokens = view->tokens->tokens;
    int32 name = csane_tokens_previous(view, op);
    int32 before;

    if (name >= view->range.first && TOKEN_IS(&tokens[name], ")")) {
        name = csane_tokens_previous(view, csane_tokens_match(view, name));
    }
    if (name < view->range.first || tokens[name].kind != TOKEN_IDENT) {
        return -1;
    }

    before = csane_tokens_previous(view, name);
    while (before >= view->range.first && csane_zero_member(&tokens[before])) {
        int32 owner = csane_tokens_previous(view, before);

        while (owner >= view->range.first
               && (TOKEN_IS(&tokens[owner], "]")
                   || TOKEN_IS(&tokens[owner], ")"))) {
            owner = csane_tokens_previous(view,
                                          csane_tokens_match(view, owner));
        }
        if (owner < view->range.first) {
            return -1;
        }

        /* A parenthesized owner, as in (*p).name, has no identifier. */
        before = owner;
        if (tokens[owner].kind == TOKEN_IDENT) {
            before = csane_tokens_previous(view, owner);
        }
    }
    if (before >= view->range.first
        && (TOKEN_IS(&tokens[before], "%") || TOKEN_IS(&tokens[before], "-"))) {
        return -1;
    }
    return name;
}

/* Variable, member or called name compared on the right of the operator,
 * or -1. */
static int32
csane_zero_name_right(CsaneTokenView *view, int32 op) {
    Token *tokens = view->tokens->tokens;
    int32 name = csane_tokens_next(view, op);
    int32 after;

    if (name >= view->range.end || tokens[name].kind != TOKEN_IDENT) {
        return -1;
    }

    after = csane_tokens_next(view, name);
    while (after < view->range.end) {
        if (TOKEN_IS(&tokens[after], "[")) {
            int32 close = csane_tokens_match(view, after);

            if (close < 0) {
                return -1;
            }
            name = close;
        } else if (csane_zero_member(&tokens[after])) {
            name = csane_tokens_next(view, after);
            if (name >= view->range.end) {
                return -1;
            }
        } else {
            break;
        }
        after = csane_tokens_next(view, name);
    }
    if (after < view->range.end && TOKEN_IS(&tokens[after], "(")) {
        int32 close = csane_tokens_match(view, after);

        if (close < 0) {
            return -1;
        }
        after = csane_tokens_next(view, close);
    }
    if (tokens[name].kind != TOKEN_IDENT
        || (after < view->range.end
            && (TOKEN_IS(&tokens[after], "%") || TOKEN_IS(&tokens[after], "-")
                || TOKEN_IS(&tokens[after], "[")
                || TOKEN_IS(&tokens[after], "(")
                || csane_zero_member(&tokens[after])))) {
        return -1;
    }
    return name;
}

/* Names from forbid-zero-equality must be compared with <= 0, not == 0. */
static void
csane_rule_zero_equality(CsaneFile *file) {
    Tokenization *tokens = file->tokens;
    CsanePatterns *patterns = &file->policy->zero_equalities;
    TokenRange range = {0, ARRAY_LEN(tokens->tokens)};
    CsaneTokenView view;

    if (ARRAY_LEN(patterns->items) <= 0
        || !csane_tokens_view(&view, tokens, range)) {
        return;
    }

    for (int32 i = 0; i < range.end; i += 1) {
        int32 left;
        int32 right;
        int32 name = -1;
        char *text;
        int32 text_len;

        if (!TOKEN_IS(&tokens->tokens[i], "==")) {
            continue;
        }
        left = csane_tokens_previous(&view, i);
        right = csane_tokens_next(&view, i);
        if (right < range.end && TOKEN_IS(&tokens->tokens[right], "0")) {
            name = csane_zero_name_left(&view, i);
        } else if (left >= 0 && TOKEN_IS(&tokens->tokens[left], "0")) {
            name = csane_zero_name_right(&view, i);
        }
        if (name < 0) {
            continue;
        }

        text_len = tokens->tokens[name].len;
        text = xstrndup(tokens->tokens[name].text, text_len);
        if (csane_policy_match(patterns, text, text_len)) {
            csane_rule_issue(file, tokens->tokens[i].offset,
                             SL("STYLE-ZERO-EQUALITY"),
                             "use <= 0 instead of == 0 for this name");
        }
        free2(text, text_len + 1);
    }
    return;
}

/* Copy the source with comments and the contents of quoted literals blanked.
 * Offsets are preserved. A comment spanning several lines becomes one line. */
static char *
csane_separation_code(Tokenization *tokens) {
    char *code = xstrndup(tokens->text, tokens->text_len);
    bool in_comment = false;

    for (int32 i = 0; i < ARRAY_LEN(tokens->tokens); i += 1) {
        Token *token = &tokens->tokens[i];
        int32 start = token->offset;
        int32 end = token->offset + token->len;

        if (token->kind == TOKEN_COMMENT) {
            if (!in_comment) {
                in_comment = BEGINS_WITH(token->text, token->len, "/*");
                start += 2;
            }
            if (in_comment && end - start >= 2
                && code[end - 2] == '*' && code[end - 1] == '/') {
                in_comment = false;
            }
            start = token->offset;
        } else if (token->kind == TOKEN_LITERAL) {
            int32 quote = literal_quote_idx(token->text, token->len, 0);

            if (quote < 0) {
                continue;
            }
            start += quote + 1;
            end -= 1;
        } else if (!in_comment) {
            continue;
        }
        for (int32 j = start; j < end; j += 1) {
            code[j] = ' ';
        }
    }
    return code;
}

/* Spaces and line continuations: an empty line inside a macro definition still
 * needs its backslash. */
static bool
csane_separation_blank(char c) {
    return char_is_horizontal_space(c) || c == '\n' || c == '\\';
}

static int32
csane_separation_skip(char *text, int32 start, int32 end) {
    while (start < end && csane_separation_blank(text[start])) {
        start += 1;
    }
    return start;
}

/* End of the line, extended while parentheses or brackets are open. An empty
 * line or a directive ends it anyway, which limits unbalanced sources. */
static int32
csane_separation_line_end(char *code, int32 len, int32 start) {
    int32 depth = 0;
    int32 end;

    for (end = start; end < len; end += 1) {
        int32 next;

        if (code[end] == '(' || code[end] == '[') {
            depth += 1;
        } else if (code[end] == ')' || code[end] == ']') {
            depth -= 1;
        }
        if (code[end] != '\n') {
            continue;
        }
        next = end + 1;
        while (next < len && char_is_horizontal_space(code[next])) {
            next += 1;
        }
        if (depth <= 0 || next >= len
            || code[next] == '\n' || code[next] == '#') {
            break;
        }
    }
    return end;
}

static bool
csane_separation_possible(CsanePatterns *patterns, char *text, int32 len) {
    CsanePattern *item;

    if (ARRAY_LEN(patterns->items) != 1) {
        return true;
    }

    item = &patterns->items[0];
    if (item->literal_len <= 0
        || memchr64(item->literal, ' ', item->literal_len)) {
        return true;
    }

    return memmem64(text, len, item->literal, item->literal_len) != NULL;
}

/* Line pairs from separate-lines. Lines holding only comments are skipped, so
 * they do not replace the empty line. */
static void
csane_rule_separate_lines(CsaneFile *file) {
    CsaneLineSeparation *rules = file->policy->line_separations;
    char *text = file->tokens->text;
    int32 len = file->tokens->text_len;
    int32 end;
    int32 previous = -1;
    int32 previous_len = 0;
    char *code;
    bool possible = false;

    if (ARRAY_LEN(rules) <= 0
        || csane_calls_generated(file->path, file->path_len)) {
        return;
    }

    for (int32 i = 0; i < ARRAY_LEN(rules); i += 1) {
        if (csane_separation_possible(&rules[i].before, text, len)
            && csane_separation_possible(&rules[i].after, text, len)) {
            possible = true;
            break;
        }
    }
    if (!possible) {
        return;
    }

    code = csane_separation_code(file->tokens);
    for (int32 start = 0; start < len; start = end + 1) {
        int32 first;
        int32 last;

        end = csane_separation_line_end(code, len, start);
        first = csane_separation_skip(code, start, end);
        if (first >= end) {
            if (csane_separation_skip(text, start, end) >= end) {
                previous = -1;
            }
            continue;
        }

        last = end;
        while (csane_separation_blank(code[last - 1])) {
            last -= 1;
        }
        code[last] = '\0';
        for (int32 i = 0; previous >= 0 && i < ARRAY_LEN(rules); i += 1) {
            if (csane_policy_match(&rules[i].before,
                                   code + previous, previous_len)
                && csane_policy_match(&rules[i].after,
                                      code + first, last - first)) {
                csane_rule_issue(file, first, SL("FMT-SEPARATE-LINES"),
                                 rules[i].message.data);
                break;
            }
        }
        previous = first;
        previous_len = last - first;
    }
    free2(code, len + 1);
    return;
}

/* Analysis passes require only the source and its local token structures.
 * The ordering within each pass retains
 * the legacy dispatch order and its rule-specific exemptions. */
static CsaneRule csane_rules[] = {
    {SL("SRC"), csane_rule_source, CSANE_PASS_SOURCE,
     CSANE_TARGET_LINES, false},
    {SL("SRC-COMMENT-RATIO"), csane_rule_comment_ratio,
     CSANE_PASS_SOURCE, CSANE_TARGET_LINES, false},
    {SL("PP"), csane_rule_preprocessor, CSANE_PASS_TOKEN,
     CSANE_TARGET_DIRECTIVES, false},
    {SL("PP-SIZEOF"), csane_rule_sizeof, CSANE_PASS_TOKEN,
     CSANE_TARGET_SIZEOF, false},
    {SL("AST-DECL-ONE"), csane_declarations_check, CSANE_PASS_TOKEN,
     CSANE_TARGET_DECL_ONE, false},
    {SL("STYLE-POSTPONED-INIT"), csane_declarations_postponed_check,
     CSANE_PASS_TOKEN, CSANE_TARGET_DECLARATIONS, false},
    {SL("STYLE-STRUCT-ARRAY-LENGTH-ORDER"), csane_member_order_check,
     CSANE_PASS_TOKEN, CSANE_TARGET_STRUCT_MEMBERS, false},
    {SL("API"), csane_rule_calls, CSANE_PASS_TOKEN,
     CSANE_TARGET_APIS, true},
    {SL("STYLE-FORBIDDEN-WORD"), csane_rule_forbidden_words,
     CSANE_PASS_TOKEN, CSANE_TARGET_LINES, false},
    {SL("STYLE-ZERO-EQUALITY"), csane_rule_zero_equality,
     CSANE_PASS_TOKEN, CSANE_TARGET_LINES, false},
    {SL("FMT-SEPARATE-LINES"), csane_rule_separate_lines,
     CSANE_PASS_TOKEN, CSANE_TARGET_LINES, false},
    {SL("CONTROL"), csane_control_check, CSANE_PASS_TOKEN,
     CSANE_TARGET_CONTROL, false},
    {SL("STYLE-FINAL-DO-WHILE-ZERO"), csane_control_final_do_check,
     CSANE_PASS_TOKEN, CSANE_TARGET_FUNCTIONS, false},
    {SL("LAYOUT"), csane_layout_check, CSANE_PASS_TOKEN,
     CSANE_TARGET_OPERATORS, false},
    {SL("FMT-STRING-SPLIT"), csane_string_literals_check,
     CSANE_PASS_TOKEN, CSANE_TARGET_STRING_LITERALS, false},
    {SL("ASSIGN-EQ"), csane_layout_assignment_check, CSANE_PASS_TOKEN,
     CSANE_TARGET_ASSIGNMENTS, false},
    {SL("FUNC-HEADERS"), csane_declarations_headers, CSANE_PASS_TOKEN,
     CSANE_TARGET_FUNC_HEADERS, false},
    {SL("STYLE-STATIC-ONCE"), csane_single_use_check, CSANE_PASS_TOKEN,
     CSANE_TARGET_STATIC_SINGLE_USE, false},
    {SL("STYLE-STATIC-NULL-GUARD"), csane_static_null_check,
     CSANE_PASS_TOKEN, CSANE_TARGET_STATIC_SINGLE_USE, false},
    {SL("CALL-BASIC"), csane_calls_token_check, CSANE_PASS_TOKEN,
     CSANE_TARGET_CALLS, false},
    {SL("STYLE-STRLEN32-REPEAT"), csane_calls_strlen_check,
     CSANE_PASS_TOKEN, CSANE_TARGET_FUNCTIONS, false},
    {SL("STYLE-EXPRESSIONS"), csane_expression_style_check,
     CSANE_PASS_TOKEN, CSANE_TARGET_STYLE_CALLS, false},
    {SL("STYLE-BOUNDS"), csane_bounds_check, CSANE_PASS_TOKEN,
     CSANE_TARGET_STATEMENTS, false},
    {SL("STYLE-CLAMP"), csane_bounds_clamp_check, CSANE_PASS_TOKEN,
     CSANE_TARGET_STATEMENTS, false},
    {SL("STYLE-STATUS"), csane_status_check, CSANE_PASS_TOKEN,
     CSANE_TARGET_STYLE_STATUS, false},
    {SL("STYLE-STATUS-SCOPE"), csane_status_scope_check, CSANE_PASS_TOKEN,
     CSANE_TARGET_STYLE_STATUS, false},
    {SL("CALL-WRAP"), csane_wrap_call_check, CSANE_PASS_TOKEN,
     CSANE_TARGET_CALL_WRAP, false},
    {SL("ASSIGN-WRAP"), csane_wrap_check, CSANE_PASS_TOKEN,
     CSANE_TARGET_ASSIGN_WRAP, false},
};

void
csane_rules_prepare(CsaneFile *file) {
    ASSERT(file != NULL);
    ASSERT(file->tokens != NULL);
    file->violations = 0;
    file->in_cbase = csane_policy_in_cbase(file->policy,
                                           file->path, file->path_len);
    file->is_ryu = csane_policy_in_ryu(file->policy,
                                       file->path, file->path_len);
    file->column_limit = csane_policy_columns(file->policy,
                                              file->path, file->path_len);
}

void
csane_rules_run(CsaneFile *file, enum CsanePass pass) {
    bool fixture;

    ASSERT(file != NULL);
    fixture = csane_fixture_path(file->path, file->path_len);
    for (int32 i = 0; i < LENGTH(csane_rules); i += 1) {
        CsaneRule *rule = &csane_rules[i];
        if (rule->pass == pass
            && (!fixture || rule->include_fixtures)) {
            rule->check(file);
        }
    }
}

/* Each group reports its own eligible and unresolved local targets.
 * File exclusions are distinct from zero eligible targets. */

int32
csane_rules_incomplete(CsaneFile *file, bool report, bool report_unresolved,
                       CsaneRuleCounts *totals) {
    int32 incomplete = 0;
    CsaneRuleCounts sum = {0};

    for (int32 i = 0; i < LENGTH(csane_rules); i += 1) {
        char *status;
        bool excluded;
        CsaneRule *rule = &csane_rules[i];
        CsaneRuleCounts counts = csane_coverage_rule(file, rule->target,
                                                     rule->id, rule->id_len,
                                                     report_unresolved);
        bool in_result_excluded;
        do {
            int32 len = file->path_len;
            bool generated = ENDS_WITH(file->path, len, ".meta.h");
            if (csane_fixture_path(file->path, file->path_len)
                && !rule->include_fixtures) {
                in_result_excluded = true;
                break;
            }
            if (generated
                && (STREQUAL(rule->id, rule->id_len, "LAYOUT")
                    || STREQUAL(rule->id, rule->id_len, "AST-DECL-ONE")
                    || STREQUAL(rule->id, rule->id_len, "FUNC-HEADERS")
                    || STREQUAL(rule->id, rule->id_len, "CALL-BASIC")
                    || STREQUAL(rule->id, rule->id_len, "CALL-WRAP")
                    || STREQUAL(rule->id, rule->id_len, "ASSIGN-WRAP"))) {
                in_result_excluded = true;
                break;
            }
            if (file->is_ryu
                && (STREQUAL(rule->id, rule->id_len, "LAYOUT")
                    || STREQUAL(rule->id, rule->id_len, "AST-DECL-ONE")
                    || STREQUAL(rule->id, rule->id_len, "CONTROL")
                    || STREQUAL(rule->id, rule->id_len, "PP-SIZEOF")
                    || STREQUAL(rule->id, rule->id_len, "STYLE-BOUNDS")
                    || STREQUAL(rule->id, rule->id_len, "ASSIGN-EQ")
                    || STREQUAL(rule->id, rule->id_len, "ASSIGN-WRAP"))) {
                in_result_excluded = true;
                break;
            }
            in_result_excluded = false;
        } while (false);
        excluded = in_result_excluded;
        status = "checked";

        if (excluded) {
            counts.excluded = counts.eligible;
            counts.checked = 0;
            counts.unresolved = 0;
        }
        sum.eligible += counts.eligible;
        sum.checked += counts.checked;
        sum.excluded += counts.excluded;
        sum.unresolved += counts.unresolved;
        if (excluded) {
            status = "excluded";
        } else if (counts.unresolved > 0) {
            status = counts.checked > 0 ? "partial" : "not_checked";
            incomplete += 1;
        }
        if (report) {
            fmt_printf("rule_coverage file=%.*s group=%.*s ",
                       file->path_len, file->path, rule->id_len, rule->id);
            fmt_printf("status=%s pass=%d ", status, (int32)rule->pass);
            fmt_printf("eligible=%d checked=%d excluded=%d unresolved=%d\n",
                       counts.eligible, counts.checked, counts.excluded,
                       counts.unresolved);
        }
    }
    if (totals) {
        *totals = sum;
    }
    return incomplete;
}

#endif /* CSANECHECK_RULES_C */
