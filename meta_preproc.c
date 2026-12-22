// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(META_PREPROC_C)
#define META_PREPROC_C

#if !defined(TESTING_meta_preproc)
#if defined(__INCLUDE_LEVEL__) && (__INCLUDE_LEVEL__ == 0)
#define TESTING_meta_preproc 1
#else
#define TESTING_meta_preproc 0
#endif
#endif

#include "cbase.h"
#include "meta.h"

static int32
preprocessor_logical_line_end_offset(Tokenization *tokenization, int32 offset) {
    if ((tokenization == NULL) || (offset < 0)
        || (offset > tokenization->text_len)) {
        return -1;
    }

    for (int32 i = offset; i < tokenization->text_len; i += 1) {
        int32 previous;

        if (tokenization->text[i] != '\n') {
            continue;
        }
        previous = i - 1;
        if ((previous >= offset) && (tokenization->text[previous] == '\r')) {
            previous -= 1;
        }
        if ((previous >= offset) && (tokenization->text[previous] == '\\')) {
            continue;
        }
        return i + 1;
    }
    return tokenization->text_len;
}

static bool
preprocessor_token_is_hash(Token *token) {
    return TOKEN_IS(token, "#") || TOKEN_IS(token, "%:");
}

bool
c_preprocessor_token_is_line_splice(Tokenization *tokenization,
                                    int32 token_index) {
    Token *token;
    int32 offset;

    if ((token_index < 0) || (token_index >= ARRAY_LEN(tokenization->tokens))) {
        return false;
    }

    token = &tokenization->tokens[token_index];
    if (!TOKEN_IS(token, "\\")) {
        return false;
    }

    offset = token->offset + token->len;
    if (offset >= tokenization->text_len) {
        return false;
    }
    if (tokenization->text[offset] == '\n') {
        return true;
    }
    return ((offset + 1) < tokenization->text_len)
           && (tokenization->text[offset] == '\r')
           && (tokenization->text[offset + 1] == '\n');
}

static bool
preprocessor_token_is_trivia(Tokenization *tokenization, int32 token_index) {
    return token_is_trivia(&tokenization->tokens[token_index])
           || c_preprocessor_token_is_line_splice(tokenization, token_index);
}

int32
c_preprocessor_next_token(Tokenization *tokenization, TokenRange range,
                          int32 token_index) {
    int32 result;

    if (!token_range_is_valid(tokenization, range)) {
        return -1;
    }

    if (token_index < range.first) {
        result = range.first;
    } else {
        result = token_index + 1;
    }
    while ((result < range.end)
           && preprocessor_token_is_trivia(tokenization, result)) {
        result += 1;
    }
    return result;
}

static TokenRange
preprocessor_trim_range(Tokenization *tokenization, TokenRange range) {
    int32 first;
    int32 last;

    if (!token_range_is_valid(tokenization, range)) {
        return (TokenRange){-1, -1};
    }

    first = c_preprocessor_next_token(tokenization, range, range.first - 1);
    if (first >= range.end) {
        return (TokenRange){range.end, range.end};
    }

    last = range.end - 1;
    while ((last >= range.first)
           && preprocessor_token_is_trivia(tokenization, last)) {
        last -= 1;
    }
    return (TokenRange){first, last + 1};
}

enum CPreprocessorDirectiveKind
c_preprocessor_directive_kind(Token *token) {
    if ((token == NULL) || (token->kind != TOKEN_IDENT)) {
        return C_PREPROCESSOR_DIRECTIVE_UNKNOWN;
    }
    if (TOKEN_IS(token, "define")) {
        return C_PREPROCESSOR_DIRECTIVE_DEFINE;
    }
    if (TOKEN_IS(token, "undef")) {
        return C_PREPROCESSOR_DIRECTIVE_UNDEF;
    }
    if (TOKEN_IS(token, "include")) {
        return C_PREPROCESSOR_DIRECTIVE_INCLUDE;
    }
    if (TOKEN_IS(token, "if")) {
        return C_PREPROCESSOR_DIRECTIVE_IF;
    }
    if (TOKEN_IS(token, "ifdef")) {
        return C_PREPROCESSOR_DIRECTIVE_IFDEF;
    }
    if (TOKEN_IS(token, "ifndef")) {
        return C_PREPROCESSOR_DIRECTIVE_IFNDEF;
    }
    if (TOKEN_IS(token, "elif")) {
        return C_PREPROCESSOR_DIRECTIVE_ELIF;
    }
    if (TOKEN_IS(token, "else")) {
        return C_PREPROCESSOR_DIRECTIVE_ELSE;
    }
    if (TOKEN_IS(token, "endif")) {
        return C_PREPROCESSOR_DIRECTIVE_ENDIF;
    }
    if (TOKEN_IS(token, "error")) {
        return C_PREPROCESSOR_DIRECTIVE_ERROR;
    }
    if (TOKEN_IS(token, "pragma")) {
        return C_PREPROCESSOR_DIRECTIVE_PRAGMA;
    }
    if (TOKEN_IS(token, "line")) {
        return C_PREPROCESSOR_DIRECTIVE_LINE;
    }
    return C_PREPROCESSOR_DIRECTIVE_UNKNOWN;
}

static bool
preprocessor_directive_from_source(Tokenization *tokenization,
                                   SourceRange source,
                                   CPreprocessorDirective *result) {
    CPreprocessorDirective directive = {0};
    TokenRange tokens;
    Token *keyword_token;
    int32 first;
    int32 keyword;

    if ((result == NULL) || (source.start < 0)
        || (source.start > source.end)
        || (source.end > tokenization->text_len)) {
        return false;
    }

    tokens.first = tokenization_token_at_or_after_offset(tokenization,
                                                         source.start);
    tokens.end = tokenization_token_at_or_after_offset(tokenization,
                                                       source.end);
    if (!token_range_is_valid(tokenization, tokens)) {
        return false;
    }

    first = c_preprocessor_next_token(tokenization, tokens, tokens.first - 1);
    if ((first >= tokens.end)
        || !preprocessor_token_is_hash(&tokenization->tokens[first])) {
        return false;
    }

    keyword = c_preprocessor_next_token(tokenization, tokens, first);
    directive.source = source;
    directive.tokens = tokens;
    directive.hash_token = first;
    directive.keyword_token = -1;
    directive.kind = C_PREPROCESSOR_DIRECTIVE_UNKNOWN;
    if (keyword < tokens.end) {
        directive.keyword_token = keyword;
        keyword_token = &tokenization->tokens[keyword];
        directive.kind = c_preprocessor_directive_kind(keyword_token);
    }
    *result = directive;
    return true;
}

bool
c_preprocessor_directive_at(Tokenization *tokenization, int32 token_index,
                            CPreprocessorDirective *result) {
    SourceRange source;
    Token *token;
    int32 start;
    int32 end;

    if ((tokenization == NULL) || (result == NULL)
        || (token_index < 0)
        || (token_index >= ARRAY_LEN(tokenization->tokens))) {
        return false;
    }

    token = &tokenization->tokens[token_index];
    if (!preprocessor_token_is_hash(token)) {
        return false;
    }

    start = tokenization_logical_line_start_offset(tokenization, token->offset);
    end = preprocessor_logical_line_end_offset(tokenization, start);
    if (end < 0) {
        return false;
    }

    source = (SourceRange){start, end};
    if (!preprocessor_directive_from_source(tokenization, source, result)) {
        return false;
    }
    return result->hash_token == token_index;
}

bool
c_preprocessor_directive_containing(Tokenization *tokenization,
                                    int32 token_index,
                                    CPreprocessorDirective *result) {
    SourceRange source;
    Token *token;
    int32 start;
    int32 end;

    if ((tokenization == NULL) || (result == NULL)
        || (token_index < 0)
        || (token_index >= ARRAY_LEN(tokenization->tokens))) {
        return false;
    }

    token = &tokenization->tokens[token_index];
    start = tokenization_logical_line_start_offset(tokenization, token->offset);
    end = preprocessor_logical_line_end_offset(tokenization, start);
    if (end < 0) {
        return false;
    }

    source = (SourceRange){start, end};
    return preprocessor_directive_from_source(tokenization, source, result);
}

bool
c_preprocessor_define_info(Tokenization *tokenization,
                           CPreprocessorDirective *directive,
                           CPreprocessorDefine *result) {
    CPreprocessorDefine info = {0};
    TokenRange tail;
    int32 name;
    int32 next;
    int32 syntax_end;
    int32 content_end;
    int32 name_end;
    int32 next_offset;
    bool adjacent;

    if ((tokenization == NULL) || (directive == NULL) || (result == NULL)
        || (directive->kind != C_PREPROCESSOR_DIRECTIVE_DEFINE)
        || !token_range_is_valid(tokenization, directive->tokens)) {
        return false;
    }

    name = c_preprocessor_next_token(tokenization, directive->tokens,
                                     directive->keyword_token);
    if ((name >= directive->tokens.end)
        || (tokenization->tokens[name].kind != TOKEN_IDENT)) {
        return false;
    }

    info.directive = *directive;
    info.name_token = name;
    info.open_paren_token = -1;
    info.close_paren_token = -1;
    info.parameter_list = (TokenRange){name + 1, name + 1};
    info.parameters = (TokenRange){name + 1, name + 1};
    next = c_preprocessor_next_token(tokenization, directive->tokens, name);
    name_end = tokenization->tokens[name].offset
               + tokenization->tokens[name].len;
    adjacent = false;
    if (next < directive->tokens.end) {
        int32 i;

        next_offset = tokenization->tokens[next].offset;
        adjacent = (name_end >= 0) && (name_end <= next_offset)
                   && (next_offset <= tokenization->text_len);
        i = name_end;
        while (adjacent && (i < next_offset)) {
            if (tokenization->text[i] != '\\') {
                adjacent = false;
                break;
            }
            i += 1;
            if ((i < next_offset) && (tokenization->text[i] == '\r')) {
                i += 1;
            }
            if ((i >= next_offset) || (tokenization->text[i] != '\n')) {
                adjacent = false;
                break;
            }
            i += 1;
        }
    }
    if ((next < directive->tokens.end)
        && TOKEN_IS(&tokenization->tokens[next], "(") && adjacent) {
        int32 close;

        close = token_range_matching_delimiter_forward(tokenization,
                                                       directive->tokens, next);
        if (close < 0) {
            return false;
        }

        info.function_like = true;
        info.open_paren_token = next;
        info.close_paren_token = close;
        info.parameter_list = (TokenRange){next, close + 1};
        info.parameters = (TokenRange){next + 1, close};
        syntax_end = close;
    } else {
        syntax_end = name;
    }

    tail = (TokenRange){syntax_end + 1, directive->tokens.end};
    info.replacement = preprocessor_trim_range(tokenization, tail);
    content_end = directive->source.end;
    if ((content_end > directive->source.start)
        && (tokenization->text[content_end - 1] == '\n')) {
        content_end -= 1;
        if ((content_end > directive->source.start)
            && (tokenization->text[content_end - 1] == '\r')) {
            content_end -= 1;
        }
    }
    info.replacement_source.start = tokenization->tokens[syntax_end].offset
                                    + tokenization->tokens[syntax_end].len;
    info.replacement_source.end = content_end;
    *result = info;
    return true;
}

int32
c_preprocessor_define_parameter_count(Tokenization *tokenization,
                                      CPreprocessorDefine *define) {
    TokenDelimiterDepth zero = {0};
    TokenRange parameters;
    int32 count;
    int32 comma;

    if ((tokenization == NULL) || (define == NULL) || !define->function_like
        || !token_range_is_valid(tokenization, define->parameters)) {
        return 0;
    }

    parameters = preprocessor_trim_range(tokenization, define->parameters);
    if (parameters.first >= parameters.end) {
        return 0;
    }

    count = 1;
    comma = token_range_next_text_at_depth(tokenization, parameters,
                                           parameters.first - 1, zero, SL(","));
    while (comma < parameters.end) {
        count += 1;
        comma = token_range_next_text_at_depth(tokenization, parameters,
                                               comma, zero, SL(","));
    }
    return count;
}

bool
c_preprocessor_define_parameter(Tokenization *tokenization,
                                CPreprocessorDefine *define,
                                int32 parameter_index, TokenRange *result) {
    TokenDelimiterDepth zero = {0};
    TokenRange parameters;
    int32 first;

    if ((tokenization == NULL) || (define == NULL) || (result == NULL)
        || (parameter_index < 0) || !define->function_like
        || !token_range_is_valid(tokenization, define->parameters)) {
        return false;
    }

    parameters = preprocessor_trim_range(tokenization, define->parameters);
    if (parameters.first >= parameters.end) {
        return false;
    }

    first = parameters.first;
    for (int32 i = 0; ; i += 1) {
        TokenRange parameter;
        int32 comma;

        comma = token_range_next_text_at_depth(tokenization, parameters,
                                               first - 1, zero, SL(","));
        parameter = (TokenRange){first, comma};
        if (comma >= parameters.end) {
            parameter.end = parameters.end;
        }
        parameter = preprocessor_trim_range(tokenization, parameter);
        if (i == parameter_index) {
            *result = parameter;
            return true;
        }
        if (comma >= parameters.end) {
            return false;
        }

        first = comma + 1;
    }
}

bool
c_preprocessor_include_info(Tokenization *tokenization,
                            CPreprocessorDirective *directive,
                            CPreprocessorInclude *result) {
    CPreprocessorInclude info = {0};
    Token *first_token;
    int32 first;

    if ((tokenization == NULL) || (directive == NULL) || (result == NULL)
        || (directive->kind != C_PREPROCESSOR_DIRECTIVE_INCLUDE)
        || !token_range_is_valid(tokenization, directive->tokens)) {
        return false;
    }

    first = c_preprocessor_next_token(tokenization, directive->tokens,
                                      directive->keyword_token);
    if (first >= directive->tokens.end) {
        return false;
    }

    first_token = &tokenization->tokens[first];
    info.directive = *directive;
    if ((first_token->kind == TOKEN_LITERAL) && (first_token->len > 0)
        && (first_token->text[0] == '"')) {
        int32 next;

        if ((first_token->len <= 2)
            || (first_token->text[first_token->len - 1] != '"')) {
            return false;
        }

        next = c_preprocessor_next_token(tokenization, directive->tokens,
                                         first);
        if (next < directive->tokens.end) {
            return false;
        }

        info.kind = C_PREPROCESSOR_INCLUDE_QUOTED;
        info.path_tokens = (TokenRange){first, first + 1};
        info.path_source = (SourceRange){
            first_token->offset + 1,
            first_token->offset + first_token->len - 1,
        };
        *result = info;
        return true;
    }

    if (TOKEN_IS(first_token, "<")) {
        int32 close = -1;
        int32 start;
        int32 end;
        int32 next;

        for (int32 i = first + 1; i < directive->tokens.end; i += 1) {
            if (TOKEN_IS(&tokenization->tokens[i], ">")) {
                close = i;
                break;
            }
        }
        if (close < 0) {
            return false;
        }

        start = first_token->offset + first_token->len;
        end = tokenization->tokens[close].offset;
        if (end <= start) {
            return false;
        }

        next = c_preprocessor_next_token(tokenization, directive->tokens,
                                         close);
        if (next < directive->tokens.end) {
            return false;
        }

        info.kind = C_PREPROCESSOR_INCLUDE_ANGLED;
        info.path_tokens = (TokenRange){first, close + 1};
        info.path_source = (SourceRange){start, end};
        *result = info;
        return true;
    }

    {
        TokenRange tail = {first, directive->tokens.end};
        TokenRange trimmed = preprocessor_trim_range(tokenization, tail);

        if (trimmed.first >= trimmed.end) {
            return false;
        }

        info.kind = C_PREPROCESSOR_INCLUDE_COMPUTED;
        info.path_tokens = trimmed;
        info.path_source = token_range_source_range(tokenization, trimmed);
        *result = info;
        return true;
    }
}

#if 0 == TESTING_meta_preproc
static inline void
meta_preproc_sink(void) {
    (void)c_preprocessor_directive_at;
    (void)c_preprocessor_directive_containing;
    (void)c_preprocessor_directive_kind;
    (void)c_preprocessor_define_info;
    (void)c_preprocessor_define_parameter;
    (void)c_preprocessor_define_parameter_count;
    (void)c_preprocessor_include_info;
}
#endif

#if TESTING_meta_preproc
#define CBASE_IMPLEMENT
#include "cbase.h"
#define CMETA_IMPLEMENT
#include "meta.h"

static int32
test_find_text(Tokenization *tokenization, char *text, int32 text_len) {
    TokenRange all;

    all = (TokenRange){0, ARRAY_LEN(tokenization->tokens)};
    return token_range_next_text(tokenization, all, -1, text, text_len);
}

static void
test_assert_range_text(Tokenization *tokenization, TokenRange range,
                       char *expected, int32 expected_len) {
    SourceRange source;

    source = token_range_source_range(tokenization, range);
    ASSERT_EQ(source.end - source.start, expected_len);
    ASSERT_EQ(tokenization->text + source.start, expected_len, expected);
    return;
}

static void
test_preprocessor_directive_kinds(void) {
    struct DirectiveCase {
        char *name;
        enum CPreprocessorDirectiveKind kind;
    } cases[] = {
        {"define", C_PREPROCESSOR_DIRECTIVE_DEFINE},
        {"undef", C_PREPROCESSOR_DIRECTIVE_UNDEF},
        {"include", C_PREPROCESSOR_DIRECTIVE_INCLUDE},
        {"if", C_PREPROCESSOR_DIRECTIVE_IF},
        {"ifdef", C_PREPROCESSOR_DIRECTIVE_IFDEF},
        {"ifndef", C_PREPROCESSOR_DIRECTIVE_IFNDEF},
        {"elif", C_PREPROCESSOR_DIRECTIVE_ELIF},
        {"else", C_PREPROCESSOR_DIRECTIVE_ELSE},
        {"endif", C_PREPROCESSOR_DIRECTIVE_ENDIF},
        {"error", C_PREPROCESSOR_DIRECTIVE_ERROR},
        {"pragma", C_PREPROCESSOR_DIRECTIVE_PRAGMA},
        {"line", C_PREPROCESSOR_DIRECTIVE_LINE},
    };

    for (int32 i = 0; i < LENGTH(cases); i += 1) {
        Token token = {0};

        token.kind = TOKEN_IDENT;
        token.text = cases[i].name;
        token.len = strlen32(cases[i].name);
        ASSERT(c_preprocessor_directive_kind(&token) == cases[i].kind);
    }

    {
        Token token = {0};

        token.kind = TOKEN_IDENT;
        token.text = "warning";
        token.len = strlen32(token.text);
        ASSERT(c_preprocessor_directive_kind(&token)
               == C_PREPROCESSOR_DIRECTIVE_UNKNOWN);
        token.kind = TOKEN_LITERAL;
        ASSERT(c_preprocessor_directive_kind(&token)
               == C_PREPROCESSOR_DIRECTIVE_UNKNOWN);
    }
    ASSERT(c_preprocessor_directive_kind(NULL)
           == C_PREPROCESSOR_DIRECTIVE_UNKNOWN);
    return;
}

static void
test_preprocessor_logical_directive_range(void) {
    char *text = "  #define ADD(a, b) ((a) + \\\n"
                 "                    (b))\n"
                 "int x;\n";
    char *expected_directive = "  #define ADD(a, b) ((a) + \\\n"
                               "                    (b))\n";
    Tokenization tokenization;
    CPreprocessorDirective directive;
    TokenRange all;
    int32 hash;
    int32 b;
    int32 x;

    tokenization = tokenize(text, strlen32(text));
    hash = test_find_text(&tokenization, SL("#"));
    b = test_find_text(&tokenization, SL("b"));
    all = (TokenRange){0, ARRAY_LEN(tokenization.tokens)};
    b = token_range_next_text(&tokenization, all, b, SL("b"));
    x = test_find_text(&tokenization, SL("int"));

    ASSERT(c_preprocessor_directive_at(&tokenization, hash, &directive));
    ASSERT(directive.kind == C_PREPROCESSOR_DIRECTIVE_DEFINE);
    ASSERT_EQ(directive.source.start, 0);
    ASSERT_EQ(directive.source.end, strlen32(expected_directive));
    ASSERT(c_preprocessor_directive_containing(&tokenization, b, &directive));
    ASSERT(directive.kind == C_PREPROCESSOR_DIRECTIVE_DEFINE);
    ASSERT(!c_preprocessor_directive_containing(&tokenization, x, &directive));
    ASSERT(!c_preprocessor_directive_at(&tokenization, b, &directive));
    free_tokenization(&tokenization);
    return;
}

static void
test_preprocessor_define_info(void) {
    char *text = "#define FN(a, b, ...) ((a) + (b))\n";
    char *expected_replacement = " ((a) + (b))";
    Tokenization tokenization;
    CPreprocessorDirective directive;
    CPreprocessorDefine define;
    TokenRange parameter;
    int32 hash;

    tokenization = tokenize(text, strlen32(text));
    hash = test_find_text(&tokenization, SL("#"));
    ASSERT(c_preprocessor_directive_at(&tokenization, hash, &directive));
    ASSERT(c_preprocessor_define_info(&tokenization, &directive, &define));
    ASSERT(define.function_like);
    ASSERT(TOKEN_IS(&tokenization.tokens[define.name_token], "FN"));
    ASSERT(TOKEN_IS(&tokenization.tokens[define.open_paren_token], "("));
    ASSERT(TOKEN_IS(&tokenization.tokens[define.close_paren_token], ")"));
    test_assert_range_text(&tokenization, define.parameter_list,
                           SL("(a, b, ...)"));
    ASSERT_EQ(c_preprocessor_define_parameter_count(&tokenization, &define), 3);

    ASSERT(c_preprocessor_define_parameter(&tokenization, &define, 0,
                                           &parameter));
    test_assert_range_text(&tokenization, parameter, SL("a"));
    ASSERT(c_preprocessor_define_parameter(&tokenization, &define, 1,
                                           &parameter));
    test_assert_range_text(&tokenization, parameter, SL("b"));
    ASSERT(c_preprocessor_define_parameter(&tokenization, &define, 2,
                                           &parameter));
    test_assert_range_text(&tokenization, parameter, SL("..."));
    ASSERT(!c_preprocessor_define_parameter(&tokenization, &define, 3,
                                            &parameter));
    test_assert_range_text(&tokenization, define.replacement,
                           SL("((a) + (b))"));
    ASSERT_EQ(define.replacement_source.end - define.replacement_source.start,
              strlen32(expected_replacement));
    ASSERT_EQ(tokenization.text + define.replacement_source.start,
              define.replacement_source.end - define.replacement_source.start,
              " ((a) + (b))");
    free_tokenization(&tokenization);
    return;
}

static void
test_preprocessor_object_and_function_spacing(void) {
    char *text = "#define OBJ (x)\n"
                 "#define FN(x) x\n"
                 "#define SPLICE\\\n"
                 "(x) x\n"
                 "#define COMMENT/* c */(x) x\n";
    Tokenization tokenization;
    TokenRange all;
    int32 cursor;
    bool expected[] = {false, true, true, false,};

    tokenization = tokenize(text, strlen32(text));
    all = (TokenRange){0, ARRAY_LEN(tokenization.tokens)};
    cursor = -1;
    for (int32 i = 0; i < LENGTH(expected); i += 1) {
        CPreprocessorDirective directive;
        CPreprocessorDefine define;
        int32 hash;

        hash = token_range_next_text(&tokenization, all, cursor, SL("#"));
        ASSERT_LT_VAR(hash, all.end);
        ASSERT(c_preprocessor_directive_at(&tokenization, hash, &directive));
        ASSERT(c_preprocessor_define_info(&tokenization, &directive, &define));
        ASSERT_EQ(define.function_like, expected[i]);
        cursor = directive.tokens.end - 1;
    }
    free_tokenization(&tokenization);
    return;
}

static void
test_preprocessor_empty_define_and_malformed(void) {
    char *text = "#define EMPTY\n#define ZERO()\n#define BROKEN(x\n";
    Tokenization tokenization;
    TokenRange all;
    int32 first_hash;
    int32 second_hash;
    int32 third_hash;
    CPreprocessorDirective directive;
    CPreprocessorDefine define;

    tokenization = tokenize(text, strlen32(text));
    all = (TokenRange){0, ARRAY_LEN(tokenization.tokens)};
    first_hash = token_range_next_text(&tokenization, all, -1, SL("#"));
    second_hash = token_range_next_text(&tokenization, all, first_hash,
                                        SL("#"));
    third_hash = token_range_next_text(&tokenization, all, second_hash,
                                       SL("#"));

    ASSERT(c_preprocessor_directive_at(&tokenization, first_hash, &directive));
    ASSERT(c_preprocessor_define_info(&tokenization, &directive, &define));
    ASSERT(!define.function_like);
    ASSERT(token_range_is_empty(&tokenization, define.replacement));

    ASSERT(c_preprocessor_directive_at(&tokenization, second_hash, &directive));
    ASSERT(c_preprocessor_define_info(&tokenization, &directive, &define));
    ASSERT(define.function_like);
    ASSERT_EQ(c_preprocessor_define_parameter_count(&tokenization, &define), 0);
    ASSERT(token_range_is_empty(&tokenization, define.replacement));

    ASSERT(c_preprocessor_directive_at(&tokenization, third_hash, &directive));
    ASSERT(!c_preprocessor_define_info(&tokenization, &directive, &define));
    free_tokenization(&tokenization);
    return;
}

static void
test_preprocessor_unknown_and_non_directive_hash(void) {
    char *text = "#warning hi\nx # define NOPE 1\n# 123 \"file.c\"\n";
    Tokenization tokenization;
    TokenRange all;
    CPreprocessorDirective directive;
    int32 first_hash;
    int32 second_hash;
    int32 third_hash;

    tokenization = tokenize(text, strlen32(text));
    all = (TokenRange){0, ARRAY_LEN(tokenization.tokens)};
    first_hash = token_range_next_text(&tokenization, all, -1, SL("#"));
    second_hash = token_range_next_text(&tokenization, all, first_hash,
                                        SL("#"));
    third_hash = token_range_next_text(&tokenization, all, second_hash,
                                       SL("#"));

    ASSERT(c_preprocessor_directive_at(&tokenization, first_hash, &directive));
    ASSERT(directive.kind == C_PREPROCESSOR_DIRECTIVE_UNKNOWN);
    ASSERT(!c_preprocessor_directive_at(&tokenization, second_hash,
                                        &directive));
    ASSERT(c_preprocessor_directive_at(&tokenization, third_hash, &directive));
    ASSERT(directive.kind == C_PREPROCESSOR_DIRECTIVE_UNKNOWN);
    free_tokenization(&tokenization);
    return;
}

static void
test_preprocessor_hash_digraph(void) {
    char *text = "%:define VALUE 3\r\n";
    int32 text_len = strlen32(text);
    Tokenization tokenization;
    CPreprocessorDirective directive;
    CPreprocessorDefine define;
    int32 hash;

    tokenization = tokenize(text, text_len);
    hash = test_find_text(&tokenization, SL("%:"));
    ASSERT(c_preprocessor_directive_at(&tokenization, hash, &directive));
    ASSERT(directive.kind == C_PREPROCESSOR_DIRECTIVE_DEFINE);
    ASSERT_EQ(directive.source.end, text_len);
    ASSERT(c_preprocessor_define_info(&tokenization, &directive, &define));
    ASSERT(TOKEN_IS(&tokenization.tokens[define.name_token], "VALUE"));
    test_assert_range_text(&tokenization, define.replacement, SL("3"));
    free_tokenization(&tokenization);
    return;
}

static void
test_preprocessor_skip_whitespace_tokens(void) {
    char *text = "  # define FN(a, \\\nb) a + b\nint x;\n";
    char *expected_directive = "  # define FN(a, \\\nb) a + b\n";
    Tokenization tokenization;
    CPreprocessorDirective directive;
    CPreprocessorDefine define;
    TokenRange parameter;
    int32 hash;

    tokenization = tokenize_with_flags(text, strlen32(text),
                                       TOKENIZE_SKIP_WHITESPACE);
    hash = test_find_text(&tokenization, SL("#"));
    ASSERT(c_preprocessor_directive_at(&tokenization, hash, &directive));
    ASSERT(directive.kind == C_PREPROCESSOR_DIRECTIVE_DEFINE);
    ASSERT_EQ(directive.source.start, 0);
    ASSERT_EQ(directive.source.end, strlen32(expected_directive));
    ASSERT(c_preprocessor_define_info(&tokenization, &directive, &define));
    ASSERT(define.function_like);
    ASSERT_EQ(c_preprocessor_define_parameter_count(&tokenization, &define), 2);
    ASSERT(c_preprocessor_define_parameter(&tokenization, &define, 1,
                                           &parameter));
    test_assert_range_text(&tokenization, parameter, SL("b"));
    test_assert_range_text(&tokenization, define.replacement,
                           SL("a + b"));
    free_tokenization(&tokenization);
    return;
}

static void
test_preprocessor_include_info(void) {
    char *text = "#include \"cy_meta/foo.h\" /* trailing */\n"
                 "#include <sys/types.h> // note\n"
                 "#include HEADER_MACRO\n"
                 "%:include \"dir/sub.h\"\n"
                 "#include\n"
                 "#include \"\"\n"
                 "#include <>\n"
                 "#include <unclosed.h\n"
                 "#include \"a.h\" extra\n"
                 "#include <a.h> extra\n"
                 "#define NOT_INCLUDE 1\n";
    Tokenization tokenization;
    TokenRange all;
    CPreprocessorDirective directive;
    CPreprocessorInclude include;
    int32 hash;

    tokenization = tokenize_with_flags(text, strlen32(text),
                                       TOKENIZE_SKIP_WHITESPACE);
    all = (TokenRange){0, ARRAY_LEN(tokenization.tokens)};

    hash = token_range_next_text(&tokenization, all, -1, SL("#"));
    ASSERT(c_preprocessor_directive_at(&tokenization, hash, &directive));
    ASSERT(c_preprocessor_include_info(&tokenization, &directive, &include));
    ASSERT_EQ(include.kind, C_PREPROCESSOR_INCLUDE_QUOTED);
    ASSERT_EQ(tokenization.text + include.path_source.start,
              include.path_source.end - include.path_source.start,
              "cy_meta/foo.h");

    hash = token_range_next_text(&tokenization, all, hash, SL("#"));
    ASSERT(c_preprocessor_directive_at(&tokenization, hash, &directive));
    ASSERT(c_preprocessor_include_info(&tokenization, &directive, &include));
    ASSERT_EQ(include.kind, C_PREPROCESSOR_INCLUDE_ANGLED);
    ASSERT_EQ(tokenization.text + include.path_source.start,
              include.path_source.end - include.path_source.start,
              "sys/types.h");

    hash = token_range_next_text(&tokenization, all, hash, SL("#"));
    ASSERT(c_preprocessor_directive_at(&tokenization, hash, &directive));
    ASSERT(c_preprocessor_include_info(&tokenization, &directive, &include));
    ASSERT_EQ(include.kind, C_PREPROCESSOR_INCLUDE_COMPUTED);
    ASSERT_EQ(tokenization.text + include.path_source.start,
              include.path_source.end - include.path_source.start,
              "HEADER_MACRO");

    hash = token_range_next_text(&tokenization, all, hash, SL("%:"));
    ASSERT(c_preprocessor_directive_at(&tokenization, hash, &directive));
    ASSERT(c_preprocessor_include_info(&tokenization, &directive, &include));
    ASSERT_EQ(include.kind, C_PREPROCESSOR_INCLUDE_QUOTED);
    ASSERT_EQ(tokenization.text + include.path_source.start,
              include.path_source.end - include.path_source.start,
              "dir/sub.h");

    for (int32 i = 0; i < 7; i += 1) {
        hash = token_range_next_text(&tokenization, all, hash, SL("#"));
        ASSERT(c_preprocessor_directive_at(&tokenization, hash, &directive));
        ASSERT(!c_preprocessor_include_info(&tokenization, &directive,
                                            &include));
    }

    free_tokenization(&tokenization);
    return;
}

int
main(void) {
    test_preprocessor_directive_kinds();
    test_preprocessor_logical_directive_range();
    test_preprocessor_define_info();
    test_preprocessor_include_info();
    test_preprocessor_object_and_function_spacing();
    test_preprocessor_empty_define_and_malformed();
    test_preprocessor_unknown_and_non_directive_hash();
    test_preprocessor_hash_digraph();
    test_preprocessor_skip_whitespace_tokens();
    return 0;
}

#endif /* TESTING_meta_preproc */

#endif /* META_PREPROC_C */
