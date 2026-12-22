// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(META_SCOPE_C)
#define META_SCOPE_C

#include "cbase.h"
#include "meta.h"
#include "meta_ast.h"

bool
c_ast_init(CAst *ast, Tokenization *tokenization) {
    if ((ast == NULL) || (tokenization == NULL)
        || (ARRAY_LEN(tokenization->tokens) < 0)) {
        return false;
    }

    *ast = (CAst){0};
    ast->tokenization = tokenization;
    ast->current_scope = -1;
    c_ast_scope_push(ast);
    return true;
}

void
c_ast_free(CAst *ast) {
    if (ast == NULL) {
        return;
    }

    ARRAY_FREE(ast->declarators);
    ARRAY_FREE(ast->declarations);
    ARRAY_FREE(ast->enumerators);
    ARRAY_FREE(ast->records);
    ARRAY_FREE(ast->expressions);
    ARRAY_FREE(ast->arguments);
    ARRAY_FREE(ast->statements);
    ARRAY_FREE(ast->externals);
    ARRAY_FREE(ast->issues);
    ARRAY_FREE(ast->scopes);
    ARRAY_FREE(ast->bindings);

    *ast = (CAst){0};
    ast->current_scope = -1;
    return;
}

int32
c_ast_scope_push(CAst *ast) {
    int32 index;

    ASSERT(ast != NULL);
    index = ARRAY_LEN(ast->scopes);
    ARRAY_PUSH(ast->scopes, (CScope){.parent = ast->current_scope});
    ast->current_scope = index;
    return index;
}

bool
c_ast_scope_pop(CAst *ast) {
    if ((ast == NULL) || (ast->current_scope <= 0)) {
        return false;
    }

    ast->current_scope = ast->scopes[ast->current_scope].parent;
    return true;
}

static bool
c_ast_valid_identifier(char *text, int32 len) {
    if ((text == NULL) || (len <= 0) || !is_ident_start((uint8)text[0])) {
        return false;
    }

    for (int32 i = 1; i < len; i += 1) {
        if (!is_ident((uint8)text[i])) {
            return false;
        }
    }
    return true;
}

bool
c_ast_bind(CAst *ast, int32 name, enum CNameClass name_class) {
    Token *token;

    if ((ast == NULL) || (ast->tokenization == NULL)
        || (ast->current_scope < 0) || (name < 0)
        || (name >= ARRAY_LEN(ast->tokenization->tokens))
        || (ast->tokenization->tokens[name].kind != TOKEN_IDENT)
        || (name_class <= C_NAME_UNKNOWN)
        || (name_class > C_NAME_MACRO)) {
        return false;
    }

    token = &ast->tokenization->tokens[name];
    ARRAY_PUSH(ast->bindings, (CBinding){
        .name_text = token->text,
        .name_len = token->len,
        .scope = ast->current_scope,
        .name_token = name,
        .name_class = name_class,
    });
    return true;
}

bool
c_ast_bind_text(CAst *ast, char *name, int32 name_len,
                enum CNameClass name_class) {
    if ((ast == NULL) || (ast->tokenization == NULL)
        || (ast->current_scope < 0) || !c_ast_valid_identifier(name, name_len)
        || (name_class <= C_NAME_UNKNOWN)
        || (name_class > C_NAME_MACRO)) {
        return false;
    }

    ARRAY_PUSH(ast->bindings, (CBinding){
        .name_text = name,
        .name_len = name_len,
        .scope = ast->current_scope,
        .name_token = -1,
        .name_class = name_class,
    });
    return true;
}

static enum CNameClass
c_ast_lookup_text_internal(CAst *ast, char *name, int32 name_len, bool tag) {
    if ((ast == NULL) || (ast->tokenization == NULL) || (name == NULL)
        || (name_len <= 0)) {
        return C_NAME_UNKNOWN;
    }

    for (int32 scope = ast->current_scope; scope >= 0;
         scope = ast->scopes[scope].parent) {
        for (int32 i = ARRAY_LEN(ast->bindings) - 1; i >= 0; i -= 1) {
            CBinding *binding = &ast->bindings[i];
            bool is_tag = binding->name_class >= C_NAME_TAG_STRUCT
                          && binding->name_class <= C_NAME_TAG_ENUM;
            if ((binding->scope == scope) && (is_tag == tag)
                && (binding->name_len == name_len)
                && (memcmp64(name, binding->name_text, name_len) == 0)) {
                return binding->name_class;
            }
        }
    }
    if (!tag && (STREQUAL(name, name_len, "f64")
                 || STREQUAL(name, name_len, "ldouble"))) {
        return C_NAME_TYPEDEF;
    }
    return C_NAME_UNKNOWN;
}

static enum CNameClass
c_ast_lookup_internal(CAst *ast, int32 name, bool tag) {
    Token *token;

    if ((ast == NULL) || (ast->tokenization == NULL) || (name < 0)
        || (name >= ARRAY_LEN(ast->tokenization->tokens))) {
        return C_NAME_UNKNOWN;
    }

    token = &ast->tokenization->tokens[name];
    if (token->kind != TOKEN_IDENT) {
        return C_NAME_UNKNOWN;
    }
    return c_ast_lookup_text_internal(ast, token->text, token->len, tag);
}

enum CNameClass
c_ast_lookup(CAst *ast, int32 name) {
    return c_ast_lookup_internal(ast, name, false);
}

enum CNameClass
c_ast_lookup_tag(CAst *ast, int32 name) {
    return c_ast_lookup_internal(ast, name, true);
}

enum CNameClass
c_ast_lookup_text(CAst *ast, char *name, int32 name_len) {
    return c_ast_lookup_text_internal(ast, name, name_len, false);
}

enum CNameClass
c_ast_lookup_tag_text(CAst *ast, char *name, int32 name_len) {
    return c_ast_lookup_text_internal(ast, name, name_len, true);
}

#endif /* META_SCOPE_C */
