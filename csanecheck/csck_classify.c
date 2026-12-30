// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSANECHECK_CLASSIFY_C)
#define CSANECHECK_CLASSIFY_C

#include "cbase.h"
#include "csck_classify.h"

static StrFlex16 *csane_class_primitives[] = {
    SFLIT16("void"), SFLIT16("bool"), SFLIT16("char"), SFLIT16("short"),
    SFLIT16("int"), SFLIT16("long"), SFLIT16("float"), SFLIT16("double"),
    SFLIT16("f64"), SFLIT16("signed"), SFLIT16("unsigned"), SFLIT16("ldouble"),
    SFLIT16("int8"), SFLIT16("int16"), SFLIT16("int32"), SFLIT16("int64"),
    SFLIT16("uint8"), SFLIT16("uint16"), SFLIT16("uint32"), SFLIT16("uint64"),
    SFLIT16("size_t"), SFLIT16("ssize_t"), SFLIT16("intptr_t"),
    SFLIT16("uintptr_t"),
    SFLIT16("ptrdiff_t"), SFLIT16("wchar_t"), SFLIT16("char8_t"),
    SFLIT16("char16_t"), SFLIT16("char32_t"), SFLIT16("_Bool"),
    SFLIT16("_Complex"), SFLIT16("_Atomic"),
};

static StrFlex16 *csane_class_qualifiers[] = {
    SFLIT16("const"), SFLIT16("volatile"), SFLIT16("static"), SFLIT16("extern"),
    SFLIT16("register"), SFLIT16("inline"), SFLIT16("restrict"),
    SFLIT16("typedef"), SFLIT16("struct"), SFLIT16("union"), SFLIT16("enum"),
    SFLIT16("_Atomic"), SFLIT16("_Thread_local"),
};

static bool
csane_class_word(Token *token, char *word, int32 word_len) {
    return token->kind == TOKEN_IDENT && TOKEN_IS(token, word, word_len);
}

enum CsaneNameKind
csane_name_kind(Token *token) {
    bool primitive = false;
    bool upper = false;
    bool lower = false;

    if ((token == NULL) || token->kind != TOKEN_IDENT || token->len <= 0) {
        return CSANE_NAME_OTHER;
    }

    for (int32 i = 0; i < LENGTH(csane_class_primitives); i += 1) {
        StrFlex16 *word = csane_class_primitives[i];
        if (csane_class_word(token, word->data, word->len)) {
            primitive = true;
            break;
        }
    }
    if (primitive) {
        return CSANE_NAME_PRIMITIVE;
    }
    /* The documented lowercase macro exception is not a type. */
    if (csane_class_word(token, SL("error"))) {
        return CSANE_NAME_MACRO;
    }

    for (int32 i = 0; i < token->len; i += 1) {
        char c = token->text[i];
        upper |= c >= 'A' && c <= 'Z';
        lower |= c >= 'a' && c <= 'z';
    }
    if (upper && !lower) {
        return CSANE_NAME_MACRO;
    }
    if (upper && token->text[0] >= 'A' && token->text[0] <= 'Z') {
        return CSANE_NAME_TYPE;
    }
    return CSANE_NAME_IDENTIFIER;
}

bool
csane_type_name(Token *token) {
    enum CsaneNameKind kind = csane_name_kind(token);
    return kind == CSANE_NAME_TYPE || kind == CSANE_NAME_PRIMITIVE;
}

static int32
csane_significant(Tokenization *tokens, TokenRange range, int32 from) {
    if (from < range.first) {
        from = range.first;
    }
    for (int32 i = from; i < range.end; i += 1) {
        if (!token_is_trivia(&tokens->tokens[i])
            && tokens->tokens[i].kind != TOKEN_PREPROC) {
            return i;
        }
    }
    return range.end;
}

enum CsaneLocalKind
csane_classify_statement(Tokenization *tokens, TokenRange range) {
    int32 i;

    if ((tokens == NULL) || range.first < 0
        || range.end > ARRAY_LEN(tokens->tokens)
        || range.first >= range.end) {
        return CSANE_LOCAL_UNKNOWN;
    }

    i = csane_significant(tokens, range, range.first);
    while (i < range.end) {
        bool qualifier = false;
        for (int32 j = 0; j < LENGTH(csane_class_qualifiers); j += 1) {
            StrFlex16 *word = csane_class_qualifiers[j];
            if (csane_class_word(&tokens->tokens[i], word->data, word->len)) {
                qualifier = true;
                break;
            }
        }
        if (!qualifier) {
            break;
        }
        i = csane_significant(tokens, range, i + 1);
    }
    if (i < range.end
        && (csane_type_name(&tokens->tokens[i])
            || csane_name_kind(&tokens->tokens[i]) == CSANE_NAME_MACRO)) {
        int32 next = csane_significant(tokens, range, i + 1);
        if (next < range.end
            && (tokens->tokens[next].kind == TOKEN_IDENT
                || TOKEN_IS(&tokens->tokens[next], "*"))) {
            return CSANE_LOCAL_DECLARATION;
        }
    }
    return CSANE_LOCAL_UNKNOWN;
}

enum CsaneLocalKind
csane_classify_invocation(Tokenization *tokens, TokenRange range, int32 name) {
    int32 next;
    enum CsaneNameKind kind;

    if ((tokens == NULL) || range.first < 0
        || range.end > ARRAY_LEN(tokens->tokens)
        || name < range.first || name >= range.end
        || tokens->tokens[name].kind != TOKEN_IDENT) {
        return CSANE_LOCAL_UNKNOWN;
    }

    next = csane_significant(tokens, range, name + 1);
    if (next >= range.end || !TOKEN_IS(&tokens->tokens[next], "(")) {
        return CSANE_LOCAL_UNKNOWN;
    }

    kind = csane_name_kind(&tokens->tokens[name]);
    if (kind == CSANE_NAME_MACRO) {
        return CSANE_LOCAL_MACRO_INVOCATION;
    }
    if (kind == CSANE_NAME_PRIMITIVE || kind == CSANE_NAME_TYPE) {
        return CSANE_LOCAL_UNKNOWN;
    }

    /* A declaration header is not a call expression. */
    for (int32 i = name - 1; i >= range.first; i -= 1) {
        Token *previous = &tokens->tokens[i];

        if (token_is_trivia(previous) || previous->kind == TOKEN_PREPROC) {
            continue;
        }
        if (csane_type_name(previous)) {
            return CSANE_LOCAL_UNKNOWN;
        }

        break;
    }
    return CSANE_LOCAL_CALL;
}

#endif /* CSANECHECK_CLASSIFY_C */
