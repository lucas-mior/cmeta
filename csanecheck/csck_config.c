// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSANECHECK_CONFIG_C)
#define CSANECHECK_CONFIG_C

#include "cbase.h"
#include "csck.h"

static StrFlex16 *csane_default_never[] = {
    SFLIT16("stpcpy"), SFLIT16("stpncpy"), SFLIT16("strcat"), SFLIT16("strchr"),
    SFLIT16("strcpy"), SFLIT16("strcspn"), SFLIT16("strdup"),
    SFLIT16("strncat"), SFLIT16("strncpy"), SFLIT16("strndup"),
    SFLIT16("strpbrk"), SFLIT16("strrchr"), SFLIT16("strspn"),
    SFLIT16("strstr"), SFLIT16("strtok"), SFLIT16("strtok_r"),
    SFLIT16("strxfrm"), SFLIT16("strxfrm_l"), SFLIT16("strsep"),
    SFLIT16("isalnum"), SFLIT16("isalpha"), SFLIT16("isascii"),
    SFLIT16("isblank"), SFLIT16("iscntrl"), SFLIT16("isdigit"),
    SFLIT16("isgraph"), SFLIT16("islower"), SFLIT16("isprint"),
    SFLIT16("ispunct"), SFLIT16("isspace"), SFLIT16("isupper"),
    SFLIT16("isxdigit"),
};

static StrFlex16 *csane_default_cbase[] = {
    SFLIT16("assert"), SFLIT16("memccpy"), SFLIT16("memchr"), SFLIT16("memcmp"),
    SFLIT16("memcpy"), SFLIT16("memmove"), SFLIT16("memset"), SFLIT16("strlen"),
    SFLIT16("strncmp"), SFLIT16("strnlen"),
};

static bool
csane_number(char *text, int32 text_len, int32 *out) {
    char *end;
    long value;
    if (text == NULL || text_len <= 0) {
        return false;
    }

    errno = 0;
    value = strtol(text, &end, 10);
    if (errno != 0 || end != text + text_len || value < 1
        || value >= INT32_MAX) {
        return false;
    }

    *out = (int32)value;
    return true;
}

static bool
csane_regex_meta(char c) {
    return c == '.' || c == '[' || c == '\\' || c == '(' || c == ')'
           || c == '*' || c == '+' || c == '?' || c == '{' || c == '}'
           || c == '|' || c == '^' || c == '$';
}

static int32
csane_regex_skip_bracket(char *text, int32 len, int32 start) {
    int32 i = start + 1;

    if (i < len && text[i] == '^') {
        i += 1;
    }
    if (i < len && text[i] == ']') {
        i += 1;
    }
    while (i < len && text[i] != ']') {
        if (text[i] == '[' && i + 1 < len
            && (text[i + 1] == ':' || text[i + 1] == '.'
                || text[i + 1] == '=')) {
            char tag = text[i + 1];

            i += 2;
            while (i + 1 < len && (text[i] != tag || text[i + 1] != ']')) {
                i += 1;
            }
            if (i + 1 < len) {
                i += 2;
                continue;
            }
        }
        i += 1;
    }
    return i < len ? i + 1 : len;
}

/* Extract the longest top-level literal substring required by a POSIX ERE.
 * Conservative: returns empty if top-level alternation is present, or if
 * any construct could make characters optional. */
static void
csane_regex_literal(char *text, int32 len, char **out, int32 *out_len,
                    bool *out_anchored) {
    char *buf;
    int32 run_len = 0;
    bool run_anchored = false;
    bool at_start = false;
    char *best = NULL;
    int32 best_len = 0;
    bool best_anchored = false;
    int32 i = 0;

    *out = NULL;
    *out_len = 0;
    *out_anchored = false;
    if (text == NULL || len <= 0) {
        return;
    }

    buf = malloc2(len + 1);
    while (i < len) {
        char c = text[i];

        if (c == '|') {
            free2(best, best_len + 1);
            free2(buf, len + 1);
            return;
        }

        if (c == '(') {
            int32 depth = 1;

            if (run_len > best_len
                || (run_len == best_len && run_anchored && !best_anchored)) {
                free2(best, best_len + 1);
                best = xstrndup(buf, run_len);
                best_len = run_len;
                best_anchored = run_anchored;
            }
            run_len = 0;
            run_anchored = false;
            at_start = false;
            i += 1;
            while (i < len && depth > 0) {
                if (text[i] == '\\' && i + 1 < len) {
                    i += 2;
                    continue;
                }
                if (text[i] == '[') {
                    i = csane_regex_skip_bracket(text, len, i);
                    continue;
                }
                if (text[i] == '(') {
                    depth += 1;
                } else if (text[i] == ')') {
                    depth -= 1;
                }
                i += 1;
            }
            continue;
        }
        if (c == '[') {
            if (run_len > best_len
                || (run_len == best_len && run_anchored && !best_anchored)) {
                free2(best, best_len + 1);
                best = xstrndup(buf, run_len);
                best_len = run_len;
                best_anchored = run_anchored;
            }
            run_len = 0;
            run_anchored = false;
            at_start = false;
            i = csane_regex_skip_bracket(text, len, i);
            continue;
        }
        if (c == '{') {
            if (run_len > best_len
                || (run_len == best_len && run_anchored && !best_anchored)) {
                free2(best, best_len + 1);
                best = xstrndup(buf, run_len);
                best_len = run_len;
                best_anchored = run_anchored;
            }
            run_len = 0;
            run_anchored = false;
            at_start = false;
            i += 1;
            while (i < len && text[i] != '}') {
                i += 1;
            }
            if (i < len) {
                i += 1;
            }
            continue;
        }
        if (c == '^' && i == 0) {
            at_start = true;
            i += 1;
            continue;
        }
        if (c == '.' || c == '^' || c == '$' || c == '*' || c == '+'
            || c == '?' || c == ')' || c == '}') {
            if (run_len > best_len
                || (run_len == best_len && run_anchored && !best_anchored)) {
                free2(best, best_len + 1);
                best = xstrndup(buf, run_len);
                best_len = run_len;
                best_anchored = run_anchored;
            }
            run_len = 0;
            run_anchored = false;
            at_start = false;
            i += 1;
            continue;
        }
        if (c == '\\') {
            if (i + 1 >= len || !csane_regex_meta(text[i + 1])) {
                if (run_len > best_len
                    || (run_len == best_len && run_anchored
                        && !best_anchored)) {
                    free2(best, best_len + 1);
                    best = xstrndup(buf, run_len);
                    best_len = run_len;
                    best_anchored = run_anchored;
                }
                run_len = 0;
                run_anchored = false;
                at_start = false;
                i += i + 1 < len ? 2 : 1;
                continue;
            }
            c = text[i + 1];
            i += 2;
        } else {
            i += 1;
        }
        if (i < len && (text[i] == '?' || text[i] == '*' || text[i] == '{')) {
            if (run_len > best_len
                || (run_len == best_len && run_anchored && !best_anchored)) {
                free2(best, best_len + 1);
                best = xstrndup(buf, run_len);
                best_len = run_len;
                best_anchored = run_anchored;
            }
            run_len = 0;
            run_anchored = false;
            at_start = false;
            continue;
        }
        if (run_len <= 0) {
            run_anchored = at_start;
        }
        buf[run_len] = c;
        run_len += 1;
        at_start = false;
        if (i < len && text[i] == '+') {
            if (run_len > best_len
                || (run_len == best_len && run_anchored && !best_anchored)) {
                free2(best, best_len + 1);
                best = xstrndup(buf, run_len);
                best_len = run_len;
                best_anchored = run_anchored;
            }
            run_len = 0;
            run_anchored = false;
            i += 1;
        }
    }
    if (run_len > best_len
        || (run_len == best_len && run_anchored && !best_anchored)) {
        free2(best, best_len + 1);
        best = xstrndup(buf, run_len);
        best_len = run_len;
        best_anchored = run_anchored;
    }
    free2(buf, len + 1);
    *out = best;
    *out_len = best_len;
    *out_anchored = best_anchored;
    return;
}

bool
csane_policy_add_regex(CsanePatterns *patterns,
                       char *text, int32 text_len,
                       char *id, int32 id_len,
                       char *function, int32 function_len,
                       int32 columns) {
    CsanePattern pattern = {0};
#if OS_UNIX
    int result;
#endif

    if (ARRAY_LEN(patterns->items) == INT32_MAX
        || (ARRAY_LEN(patterns->items) == ARRAY_CAPACITY(patterns->items)
            && ARRAY_CAPACITY(patterns->items) > INT32_MAX/2)) {
        return false;
    }
#if OS_UNIX
    result = regcomp(&pattern.compiled, text, REG_EXTENDED | REG_NOSUB);
    if (result != 0) {
        char description[256];
        regerror(result, &pattern.compiled, description, SIZEOF(description));
        error2("invalid regex '%.*s': %s\n", text_len, text, description);
        return false;
    }
#else
    error2("POSIX regular expressions are unavailable: %.*s\n", text_len, text);
    return false;
#endif
    if (function) {
#if OS_UNIX
        result = regcomp(&pattern.function_compiled, function,
                         REG_EXTENDED | REG_NOSUB);
        if (result != 0) {
            char description[256];
            regerror(result, &pattern.function_compiled, description,
                     SIZEOF(description));
            error2("invalid regex '%.*s': %s\n",
                   function_len, function, description);
            regfree(&pattern.compiled);
            return false;
        }
#endif
        pattern.has_function = true;
    }
    if (id) {
        pattern.rule_id = xstrndup(id, id_len);
        pattern.rule_id_len = id_len;
    }
    csane_regex_literal(text, text_len,
                        &pattern.literal, &pattern.literal_len,
                        &pattern.literal_anchored);
    pattern.columns = columns;
    ARRAY_PUSH(patterns->items, pattern);
    return true;
}

static void
csane_patterns_free(CsanePatterns *patterns) {
    for (int32 i = 0; i < ARRAY_LEN(patterns->items); i += 1) {
        CsanePattern *item = &patterns->items[i];
#if OS_UNIX
        regfree(&item->compiled);
        if (item->has_function) {
            regfree(&item->function_compiled);
        }
#endif
        free2(item->rule_id, item->rule_id_len + 1);
        free2(item->literal, item->literal_len + 1);
    }
    ARRAY_FREE(patterns->items);
    *patterns = (CsanePatterns){0};
    return;
}

static bool
csane_match(CsanePattern *pattern, char *path, int32 path_len) {
    while (path_len >= 2 && path[0] == '.' && path[1] == '/') {
        path += 2;
        path_len -= 2;
    }
    if (pattern->literal_len > 0) {
        if (pattern->literal_anchored) {
            if (!BEGINS_WITH(path, path_len,
                             pattern->literal, pattern->literal_len)) {
                return false;
            }
        } else if (memmem64(path, path_len,
                            pattern->literal, pattern->literal_len) == NULL) {
            return false;
        }
    }
#if OS_UNIX
    return regexec(&pattern->compiled, path, 0, NULL, 0) == 0;
#else
    (void)pattern;
    (void)path;
    return false;
#endif
}

bool
csane_policy_match(CsanePatterns *patterns, char *path, int32 path_len) {
    for (int32 i = 0; i < ARRAY_LEN(patterns->items); i += 1) {
        if (csane_match(&patterns->items[i], path, path_len)) {
            return true;
        }
    }
    return false;
}

/* The name pattern is a POSIX regex and therefore needs a terminated copy
 * of the borrowed token text. Its length is already known. */
static bool
csane_pattern_name_matches(CsanePattern *pattern, Token *name) {
    char *text = xstrndup(name->text, name->len);
    bool matches;
#if OS_UNIX
    matches = regexec(&pattern->function_compiled, text, 0, NULL, 0) == 0;
#else
    matches = false;
#endif
    free2(text, name->len + 1);
    return matches;
}

bool
csane_policy_rule_allowed(CsanePolicy *policy, char *path, int32 path_len,
                          char *rule_id, int32 rule_id_len, Token *function) {
    for (int32 i = 0; i < ARRAY_LEN(policy->rule_exemptions.items); i += 1) {
        CsanePattern *pattern = &policy->rule_exemptions.items[i];
        if (STREQUAL(pattern->rule_id, pattern->rule_id_len,
                     rule_id, rule_id_len)
            && csane_match(pattern, path, path_len)) {
            if (!pattern->has_function) {
                return true;
            }
            if (function
                && csane_pattern_name_matches(pattern, function)) {
                return true;
            }
        }
    }
    return false;
}

/* Unlike allow-function-rule, allow-macro-rule matches the invoked macro
 * name at file scope, not an enclosing function declaration. */
bool
csane_policy_macro_allowed(CsanePolicy *policy, char *path, int32 path_len,
                           char *rule_id, int32 rule_len, Token *macro) {
    for (int32 i = 0; i < ARRAY_LEN(policy->macro_exemptions.items); i += 1) {
        CsanePattern *pattern = &policy->macro_exemptions.items[i];
        if (STREQUAL(pattern->rule_id, pattern->rule_id_len,
                     rule_id, rule_len)
            && csane_match(pattern, path, path_len)
            && csane_pattern_name_matches(pattern, macro)) {
            return true;
        }
    }
    return false;
}

/* A typedef exception is matched against its alias, not against an
 * enclosing function or every declaration in the same source file. */
bool
csane_policy_typedef_allowed(CsanePolicy *policy,
                             char *path, int32 path_len,
                             char *rule_id, int32 rule_id_len,
                             Token *alias) {
    for (int32 i = 0; i < ARRAY_LEN(policy->typedef_exemptions.items); i += 1) {
        CsanePattern *pattern = &policy->typedef_exemptions.items[i];
        if (STREQUAL(pattern->rule_id, pattern->rule_id_len,
                     rule_id, rule_id_len)
            && csane_match(pattern, path, path_len)
            && csane_pattern_name_matches(pattern, alias)) {
            return true;
        }
    }
    return false;
}

int32
csane_policy_columns(CsanePolicy *policy, char *path, int32 path_len) {
    char resolved[PATH_MAX];
    int32 columns = policy->default_columns;

    if (csane_policy_match(&policy->no_columns, path, path_len)) {
        return 0;
    }

    /* Match the legacy Perl checker's canonical cecup/src path, not the
     * diagnostic spelling (which may be just ./src/file.c).
     */
    if (realpath(path, resolved) != NULL
        && memmem64(resolved, strnlen32(resolved, PATH_MAX),
                    SL("/cecup/src/")) != NULL) {
        columns = 100;
    }
    for (int32 i = 0; i < ARRAY_LEN(policy->column_overrides.items); i += 1) {
        CsanePattern *item = &policy->column_overrides.items[i];
        if (csane_match(item, path, path_len)) {
            columns = item->columns;
        }
    }
    return columns;
}

static bool
csane_path_prefix(char *path, int32 path_len, char *prefix, int32 prefix_len) {
    if (!BEGINS_WITH(path, path_len, prefix, prefix_len)) {
        return false;
    }
    return path_len == prefix_len || path[prefix_len] == '/';
}

/* Length of the deepest directory containing the path, or -1 if none does. */
static int32
csane_paths_deepest(CsanePaths *directories, char *path, int32 path_len) {
    int32 deepest = -1;

    for (int32 i = 0; i < strflex16_list_len(&directories->strings); i += 1) {
        StrFlex16 *directory = directories->strings.items[i];

        if (directory->len > deepest
            && csane_path_prefix(path, path_len,
                                 directory->data, directory->len)) {
            deepest = directory->len;
        }
    }
    return deepest;
}

/* The path must be resolved, like the directories of the rule. */
bool
csane_policy_word_forbidden(CsaneForbiddenWord *rule,
                            char *path, int32 path_len) {
    return csane_paths_deepest(&rule->forbidden, path, path_len)
           > csane_paths_deepest(&rule->allowed, path, path_len);
}

bool
csane_policy_add_root(CsanePolicy *policy, char *path, int32 path_len) {
    char resolved[PATH_MAX];
    int32 resolved_len;

    if (realpath(path, resolved) == NULL) {
        error2("%.*s: cannot resolve cbase directory\n", path_len, path);
        return false;
    }

    resolved_len = strnlen32(resolved, PATH_MAX);
    return csane_paths_add(&policy->cbase_roots, resolved, resolved_len);
}

/* As a fallback for isolated --file analysis, canonical directory segments
 * retain the original convention even without a project root in the cwd.
 */
static bool
csane_cbase_segment(char *path, int32 path_len) {
    return memmem64(path, path_len, SL("/cbase/")) != NULL;
}

bool
csane_policy_in_cbase(CsanePolicy *policy, char *path, int32 path_len) {
    char resolved[PATH_MAX];
    int32 resolved_len;

    (void)path_len;
    if (realpath(path, resolved) == NULL) {
        return false;
    }

    resolved_len = strnlen32(resolved, PATH_MAX);
    for (int32 i = 0;
         i < strflex16_list_len(&policy->cbase_roots.strings); i += 1) {
        if (csane_path_prefix(resolved, resolved_len,
                              policy->cbase_roots.strings.items[i]->data,
                              policy->cbase_roots.strings.items[i]->len)) {
            return true;
        }
    }
    return csane_cbase_segment(resolved, resolved_len);
}

bool
csane_policy_in_ryu(CsanePolicy *policy, char *path, int32 path_len) {
    char resolved[PATH_MAX];
    int32 resolved_len;

    (void)path_len;
    if (realpath(path, resolved) == NULL) {
        return false;
    }

    resolved_len = strnlen32(resolved, PATH_MAX);
    for (int32 i = 0;
         i < strflex16_list_len(&policy->cbase_roots.strings); i += 1) {
        char *root = policy->cbase_roots.strings.items[i]->data;
        int32 length = policy->cbase_roots.strings.items[i]->len;
        if (resolved_len <= length + 5
            || !BEGINS_WITH(resolved, resolved_len, root, length)
            || !BEGINS_WITH(resolved + length, resolved_len - length,
                            "/ryu/")) {
            continue;
        }
        if (memchr64(resolved + length + 5, '/',
                     resolved_len - length - 5) != NULL) {
            return false;
        }
        return true;
    }
    if (csane_cbase_segment(resolved, resolved_len)) {
        for (int32 i = 0; i + 5 < resolved_len; i += 1) {
            if (resolved[i] == '/' && resolved[i + 1] == 'r'
                && resolved[i + 2] == 'y' && resolved[i + 3] == 'u'
                && resolved[i + 4] == '/') {
                for (int32 j = i + 5; j < resolved_len; j += 1) {
                    if (resolved[j] == '/') {
                        return false;
                    }
                }
                return true;
            }
        }
    }
    return false;
}

static char *
csane_join_path(char *root, int32 a, char *name, int32 b, int32 *path_len) {
    char *path = malloc2(a + b + 2);
    memcpy64(path, root, a);
    path[a] = '/';
    memcpy64(path + a + 1, name, b);
    *path_len = a + b + 1;
    path[*path_len] = '\0';
    return path;
}

static bool
csane_exists(char *path, int32 path_len) {
    struct stat st;
    ASSERT_EQ(path[path_len], '\0');
    return stat(path, &st) == 0;
}

static bool
csane_load_names(CsanePaths *names, char *path, int32 path_len) {
    char *text = NULL;
    int32 len = read_entire_file(path, &text);
    bool ok = true;
    int32 start = 0;

    if (len < 0 || text == NULL) {
        error2("%.*s: unable to read policy names\n", path_len, path);
        return false;
    }

    csane_paths_free(names);
    for (int32 i = 0; i <= len; i += 1) {
        int32 begin;
        int32 end;

        if (i < len && text[i] != '\n') {
            continue;
        }
        begin = start;
        end = i;
        while (begin < end && (text[begin] == ' ' || text[begin] == '\t')) {
            begin += 1;
        }
        if (begin < end && text[begin] != '#') {
            int32 word_end = begin;
            while (word_end < end && text[word_end] != ' '
                   && text[word_end] != '\t' && text[word_end] != '\r') {
                word_end += 1;
            }
            if (!csane_paths_add(names, text + begin, word_end - begin)) {
                ok = false;
                break;
            }
        }
        start = i + 1;
    }
    free2(text, len + 1);
    return ok;
}

/* Load an automatically discovered policy file, if it exists, only once. */
static bool
csane_policy_load(CsanePolicy *policy, char *path, int32 path_len) {
    char resolved[PATH_MAX];
    int32 resolved_len;

    if (policy->skip_project_config || !csane_exists(path, path_len)) {
        return true;
    }
    if (realpath(path, resolved) == NULL) {
        return false;
    }

    resolved_len = strnlen32(resolved, PATH_MAX);
    for (int32 i = 0; i < strflex16_list_len(&policy->configs.strings);
         i += 1) {
        StrFlex16 *config = policy->configs.strings.items[i];

        if (STREQUAL(config->data, config->len, resolved, resolved_len)) {
            return true;
        }
    }
    return csane_paths_add(&policy->configs, resolved, resolved_len)
           && csane_policy_config(policy, resolved, resolved_len);
}

/* Load project-level policy configuration and register cbase roots. This also
 * supports projects using cbase as a standalone source directory.
 */
bool
csane_policy_project(CsanePolicy *policy, char *project, int32 project_len) {
    char resolved[PATH_MAX];
    bool ok = true;
    char *cbase;
    char *names;
    int32 cbase_len;
    int32 names_len;
    int32 resolved_len;

    if (realpath(project, resolved) == NULL) {
        error2("%.*s: cannot resolve project directory\n",
               project_len, project);
        return false;
    }

    resolved_len = strnlen32(resolved, PATH_MAX);
    if (!csane_paths_add(&policy->project_roots, resolved, resolved_len)) {
        error2("%.*s: cannot resolve project directory\n",
               project_len, project);
        return false;
    }

    cbase = csane_join_path(project, project_len, SL("cbase"), &cbase_len);
    if (csane_exists(cbase, cbase_len)) {
        ok = csane_policy_add_root(policy, cbase, cbase_len) && ok;
    } else {
        names = csane_join_path(project, project_len, SL("cbase.h"),
                                &names_len);
        if (csane_exists(names, names_len)) {
            ok = csane_policy_add_root(policy, project, project_len) && ok;
        }
        free2(names, names_len + 1);
    }
    names = csane_join_path(project, project_len, SL("piscou.1"), &names_len);
    if (csane_exists(names, names_len)) {
        int32 config_len;
        char *config = csane_join_path(project, project_len, SL("config.h"),
                                       &config_len);
        if (csane_exists(config, config_len)) {
            ok = csane_policy_add_regex(&policy->no_columns,
                                        SL("(^|/)config\\.h$"),
                                        NULL, 0, NULL, 0, 0)
                 && ok;
        }
        free2(config, config_len + 1);
    }
    free2(names, names_len + 1);
    names = csane_join_path(cbase, cbase_len, SL("csanecheck.conf"),
                            &names_len);
    if (!csane_exists(names, names_len)) {
        free2(names, names_len + 1);
        names = csane_join_path(project, project_len, SL("csanecheck.conf"),
                                &names_len);
    }
    ok = csane_policy_load(policy, names, names_len) && ok;
    free2(names, names_len + 1);

    /* cbase/ may be shared among projects, so rules that make sense only for
     * one of them have their own file. */
    names = csane_join_path(project, project_len,
                            SL(".csanecheck-extras.conf"), &names_len);
    ok = csane_policy_load(policy, names, names_len) && ok;
    free2(names, names_len + 1);
    free2(cbase, cbase_len + 1);
    return ok;
}

bool
csane_policy_source(CsanePolicy *policy, char *source, int32 source_len) {
    char directory[PATH_MAX];
    char resolved[PATH_MAX];
    char *slash = NULL;
    int32 len = source_len;
    int32 resolved_len;

    if (len >= PATH_MAX) {
        return false;
    }

    memcpy64(directory, source, len);
    directory[len] = '\0';
    for (int32 i = 0; i < len; i += 1) {
        if (directory[i] == '/') {
            slash = directory + i;
        }
    }
    if (slash == NULL) {
        directory[0] = '.';
        directory[1] = '\0';
    } else if (slash == directory) {
        directory[1] = '\0';
    } else {
        *slash = '\0';
    }
    if (realpath(directory, resolved) == NULL) {
        return true;
    }

    resolved_len = strnlen32(resolved, PATH_MAX);
    for (;;) {
        char *names;
        char *cbase;
        int32 names_len;
        int32 cbase_len;
        int32 leaf_len;
        bool found;
        char *extras;
        int32 extras_len;

        /* An explicit source inside a conventional source directory still
         * establishes its project, even without policy name files. This
         * keeps anchored exclusions project-relative outside that cwd.
         */
        char *leaf = resolved;
        for (int32 i = 0; i < resolved_len; i += 1) {
            if (resolved[i] == '/') {
                leaf = resolved + i + 1;
            }
        }
        leaf_len = resolved_len - (int32)(leaf - resolved);
        if (STREQUAL(leaf, leaf_len, "src")
            || STREQUAL(leaf, leaf_len, "test")
            || STREQUAL(leaf, leaf_len, "tests")
            || STREQUAL(leaf, leaf_len, "examples")
            || STREQUAL(leaf, leaf_len, "tools")
            || STREQUAL(leaf, leaf_len, "cyblocks")
            || STREQUAL(leaf, leaf_len, "cbase")) {
            if (leaf > resolved + 1) {
                bool added;

                leaf[-1] = '\0';
                added = csane_paths_add(&policy->project_roots, resolved,
                                        (int32)(leaf - resolved) - 1);
                leaf[-1] = '/';
                if (!added) {
                    return false;
                }
            }
        }
        names = csane_join_path(resolved, resolved_len,
                                SL("csanecheck.conf"), &names_len);
        cbase = csane_join_path(resolved, resolved_len,
                                SL("cbase/csanecheck.conf"), &cbase_len);
        extras = csane_join_path(resolved, resolved_len,
                                 SL(".csanecheck-extras.conf"), &extras_len);
        found = csane_exists(names, names_len)
                || csane_exists(cbase, cbase_len)
                || csane_exists(extras, extras_len);
        free2(extras, extras_len + 1);
        free2(names, names_len + 1);
        free2(cbase, cbase_len + 1);
        if (!found) {
            names = csane_join_path(resolved, resolved_len,
                                    SL("cbase.h"), &names_len);
            cbase = csane_join_path(resolved, resolved_len,
                                    SL("cbase/cbase.h"), &cbase_len);
            found = csane_exists(names, names_len)
                    || csane_exists(cbase, cbase_len);
            free2(names, names_len + 1);
            free2(cbase, cbase_len + 1);
        }
        if (found) {
            return csane_policy_project(policy, resolved, resolved_len);
        }

        len = resolved_len;
        while (len > 1 && resolved[len - 1] != '/') {
            len -= 1;
        }
        if (len <= 1) {
            break;
        }
        resolved[len - 1] = '\0';
        resolved_len = len - 1;
    }
    return true;
}

bool
csane_policy_init(CsanePolicy *policy) {
    *policy = (CsanePolicy){.default_columns = 80};
    for (int32 i = 0; i < LENGTH(csane_default_never); i += 1) {
        if (!csane_paths_add(&policy->never_names,
                             csane_default_never[i]->data,
                             csane_default_never[i]->len)) {
            csane_policy_free(policy);
            return false;
        }
    }
    for (int32 i = 0; i < LENGTH(csane_default_cbase); i += 1) {
        if (!csane_paths_add(&policy->cbase_names,
                             csane_default_cbase[i]->data,
                             csane_default_cbase[i]->len)) {
            csane_policy_free(policy);
            return false;
        }
    }
    return true;
}

static void
csane_forbidden_word_free(CsaneForbiddenWord *rule) {
    free2(rule->word, rule->word_len + 1);
    csane_paths_free(&rule->forbidden);
    csane_paths_free(&rule->allowed);
    str_free(&rule->message);
    return;
}

static void
csane_line_separation_free(CsaneLineSeparation *rule) {
    csane_patterns_free(&rule->before);
    csane_patterns_free(&rule->after);
    str_free(&rule->message);
    return;
}

void
csane_policy_free(CsanePolicy *policy) {
    csane_paths_free(&policy->function_annotations);
    csane_paths_free(&policy->never_names);
    csane_paths_free(&policy->cbase_names);
    csane_paths_free(&policy->cbase_roots);
    csane_paths_free(&policy->project_roots);
    csane_paths_free(&policy->configs);
    csane_patterns_free(&policy->excludes);
    csane_patterns_free(&policy->no_columns);
    csane_patterns_free(&policy->column_overrides);
    csane_patterns_free(&policy->rule_exemptions);
    csane_patterns_free(&policy->macro_exemptions);
    csane_patterns_free(&policy->typedef_exemptions);
    csane_patterns_free(&policy->zero_equalities);
    for (int32 i = 0; i < ARRAY_LEN(policy->param_breaks); i += 1) {
        CsaneParamBreak *rule = &policy->param_breaks[i];

        free_tokenization(&rule->pattern);
        str_free(&rule->message);
    }
    ARRAY_FREE(policy->param_breaks);
    for (int32 i = 0; i < ARRAY_LEN(policy->param_pairs); i += 1) {
        CsaneParamPair *rule = &policy->param_pairs[i];

        csane_patterns_free(&rule->names);
        free_tokenization(&rule->pattern);
    }
    ARRAY_FREE(policy->param_pairs);
    csane_patterns_free(&policy->pair_ends);
    for (int32 i = 0; i < ARRAY_LEN(policy->forbidden_words); i += 1) {
        csane_forbidden_word_free(&policy->forbidden_words[i]);
    }
    ARRAY_FREE(policy->forbidden_words);
    for (int32 i = 0; i < ARRAY_LEN(policy->line_separations); i += 1) {
        csane_line_separation_free(&policy->line_separations[i]);
    }
    ARRAY_FREE(policy->line_separations);
    *policy = (CsanePolicy){0};
    return;
}

/* Return the next word's length, or zero if no word remains.  Tokens are
 * terminated in place for the existing regex and filesystem interfaces. */
static int32
csane_word(char *line, int32 line_len, int32 *offset, char **word) {
    int32 start = *offset;
    int32 end;

    *word = NULL;
    while (start < line_len && (line[start] == ' ' || line[start] == '\t'
           || line[start] == '\r')) {
        start += 1;
    }
    end = start;
    while (end < line_len && line[end] != ' ' && line[end] != '\t'
           && line[end] != '\r' && line[end] != '\0') {
        end += 1;
    }
    *offset = end;
    if (end == start) {
        return 0;
    }

    *word = line + start;
    if (end < line_len) {
        line[end] = '\0';
        *offset += 1;
    }
    return end - start;
}

/* Parse the operand of break-params, a prefix of a C parameter list:
 *     CySystem *sys, f64 t, | f64 *restrict ?
 * Only identifiers, '*' and the wildcard '?' may form a parameter. */
static bool
csane_policy_add_break(CsanePolicy *policy, char *text, int32 text_len) {
    CsaneParamBreak rule = {0};
    Tokenization *pattern = &rule.pattern;
    TokenRange before;
    SourceRange source;
    int32 bar = -1;
    bool empty = true; /* No token of the current parameter was seen yet. */
    bool valid = true;

    *pattern = tokenize_copy(text, text_len, 0);
    for (int32 i = tokenization_next_significant(pattern, -1);
         valid && i < ARRAY_LEN(pattern->tokens);
         i = tokenization_next_significant(pattern, i)) {
        Token *token = &pattern->tokens[i];

        if (TOKEN_IS(token, ",")) {
            valid = !empty;
            empty = true;
        } else if (TOKEN_IS(token, "|")) {
            valid = empty && bar < 0
                    && tokenization_previous_significant(pattern, i) >= 0;
            bar = i;
        } else {
            valid = token->kind == TOKEN_IDENT || TOKEN_IS(token, "*")
                    || TOKEN_IS(token, "?");
            empty = false;
        }
    }
    if (!valid || empty || bar < 0) {
        free_tokenization(pattern);
        return false;
    }

    before = token_range_trim_trivia(pattern, (TokenRange){0, bar});
    source = token_range_source_range(pattern, before);
    str_printf(&rule.message,
               "first parameter line break must be right after '%.*s'",
               source.end - source.start, pattern->text + source.start);
    ARRAY_PUSH(policy->param_breaks, rule);
    return true;
}

/* Parse the operands of pair-params, a regex and a single C parameter:
 *     ^[a-z] f64 *restrict ?
 * The parameter must have one '?', which stands for the matched name. */
static bool
csane_policy_add_pair(CsanePolicy *policy, char *text, int32 text_len) {
    CsaneParamPair rule = {0};
    Tokenization *pattern = &rule.pattern;
    char *names;
    int32 offset = 0;
    int32 names_len = csane_word(text, text_len, &offset, &names);
    int32 wildcards = 0;
    bool valid = true;

    if (names_len <= 0 || offset >= text_len) {
        return false;
    }

    *pattern = tokenize_copy(text + offset, text_len - offset, 0);
    for (int32 i = tokenization_next_significant(pattern, -1);
         valid && i < ARRAY_LEN(pattern->tokens);
         i = tokenization_next_significant(pattern, i)) {
        Token *token = &pattern->tokens[i];

        if (TOKEN_IS(token, "?")) {
            wildcards += 1;
        } else {
            valid = token->kind == TOKEN_IDENT || TOKEN_IS(token, "*");
        }
    }
    if (!valid || wildcards != 1
        || !csane_policy_add_regex(&rule.names, names, names_len,
                                   NULL, 0, NULL, 0, 0)) {
        free_tokenization(pattern);
        return false;
    }

    ARRAY_PUSH(policy->param_pairs, rule);
    return true;
}

static bool
csane_identifier(char *name, int32 len) {
    if (name == NULL || len == 0
        || !((name[0] >= 'A' && name[0] <= 'Z')
             || (name[0] >= 'a' && name[0] <= 'z') || name[0] == '_')) {
        return false;
    }

    for (int32 i = 1; i < len; i += 1) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
              || (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
    }
    return true;
}

static StrFlex16 *csane_known_rules[] = {
    SFLIT16("API-NEVER"),
    SFLIT16("API-CBASE-ONLY"),
    SFLIT16("API-LIBC-PRINTF"),
    SFLIT16("PP-DEFINED"),
    SFLIT16("PP-COMPILER-MACRO"),
    SFLIT16("PP-SIZEOF"),
    SFLIT16("FMT-MACRO-BACKSLASH-ALIGN"),
    SFLIT16("FMT-INDENT-DEPTH"),
    SFLIT16("SRC-TABS"),
    SFLIT16("SRC-TRAILING"),
    SFLIT16("SRC-EXCESS-NEWLINES"),
    SFLIT16("SRC-COLUMNS"),
    SFLIT16("SRC-COMMENT-RATIO"),
    SFLIT16("RYU-ENDIF-COMMENT"),
    SFLIT16("RYU-FINAL-NEWLINE"),
    SFLIT16("AST-DECL-ONE"),
    SFLIT16("AST-BRACES"),
    SFLIT16("AST-SWITCH-ALIGN"),
    SFLIT16("AST-ARTIFICIAL-BLOCK"),
    SFLIT16("AST-ARTIFICIAL-BLOCK-LARGE"),
    SFLIT16("STYLE-POINTER-NOT"),
    SFLIT16("STYLE-POINTER-NE-NULL"),
    SFLIT16("STYLE-FREE2-GUARD"),
    SFLIT16("STYLE-FREE2-STRLEN"),
    SFLIT16("STYLE-ARRAY-ZERO"),
    SFLIT16("STYLE-ASSERT-ASSIGN"),
    SFLIT16("STYLE-ASSERT-BOOL-INIT"),
    SFLIT16("STYLE-ASSERT-REL"),
    SFLIT16("STYLE-ASSERT-EQ"),
    SFLIT16("STYLE-ASSERT-ARRAY-LEN"),
    SFLIT16("STYLE-ASSERT-STREQUAL"),
    SFLIT16("STYLE-ASSERT-FINITE"),
    SFLIT16("STYLE-ASSERT-BOUNDS"),
    SFLIT16("STYLE-BETWEEN"),
    SFLIT16("STYLE-CLAMP"),
    SFLIT16("STYLE-ASSERT-CLOSE-ZERO"),
    SFLIT16("STYLE-ASSERT-CLOSE"),
    SFLIT16("STYLE-SL-LEN"),
    SFLIT16("STYLE-LITERAL-LENGTH"),
    SFLIT16("STYLE-LENGTH-LITERAL"),
    SFLIT16("STYLE-STRLEN32-LITERAL"),
    SFLIT16("STYLE-STRLEN32-REDUNDANT"),
    SFLIT16("STYLE-STRLEN32-INT64-CAST"),
    SFLIT16("STYLE-OPT-STRLEN32"),
    SFLIT16("STYLE-STREQUAL"),
    SFLIT16("STYLE-STRCMP"),
    SFLIT16("STYLE-COUNT-NONZERO"),
    SFLIT16("STYLE-BITWISE-NONZERO"),
    SFLIT16("STYLE-SELF-SUBTRACT-FINITE"),
    SFLIT16("STYLE-FINITE-WRAPPER"),
    SFLIT16("STYLE-STRING-LENGTH-GUARD"),
    SFLIT16("STYLE-IF-LEN-ZERO"),
    SFLIT16("STYLE-SPRINTF-ARRAY"),
    SFLIT16("STYLE-PRINTF"),
    SFLIT16("STYLE-STATUS-TEMP"),
    SFLIT16("STYLE-STATUS-IF"),
    SFLIT16("STYLE-STATUS-RUN"),
    SFLIT16("STYLE-STATUS-SCOPE"),
    SFLIT16("STYLE-CY-RUN-CALL"),
    SFLIT16("STYLE-STATIC-ONCE"),
    SFLIT16("STYLE-POSTPONED-INIT"),
    SFLIT16("STYLE-STATIC-NULL-GUARD"),
    SFLIT16("STYLE-STRUCT-ARRAY-LENGTH-ORDER"),
    SFLIT16("STYLE-FINAL-DO-WHILE-ZERO"),
    SFLIT16("STYLE-DO-WHILE-ZERO-COND-BREAK"),
    SFLIT16("STYLE-MANUAL-2D-INDEX"),
    SFLIT16("STYLE-ARRAY-ACCESSOR-INT64-CAST"),
    SFLIT16("STYLE-TERNARY-SAME-COND"),
    SFLIT16("STYLE-TERNARY-NESTED"),
    SFLIT16("FMT-MULTIPLY"),
    SFLIT16("FMT-BINARY-SPACING"),
    SFLIT16("FMT-ASSIGN-SPACING"),
    SFLIT16("FMT-ASSIGN-EQ"),
    SFLIT16("FMT-FOR-WRAP"),
    SFLIT16("FMT-IF-WRAP"),
    SFLIT16("FMT-IF-ASSIGN-WRAP"),
    SFLIT16("FMT-IF-COMPARATOR-WRAP"),
    SFLIT16("FMT-IF-ASSIGN-COMPARATOR-WRAP"),
    SFLIT16("FMT-CALL-FIRST"),
    SFLIT16("FMT-ARRAY-FIRST"),
    SFLIT16("FMT-ARRAY-ALIGN"),
    SFLIT16("FMT-ARRAY-WRAP"),
    SFLIT16("FMT-ARITH-WRAP"),
    SFLIT16("FMT-ARITH-ALIGN"),
    SFLIT16("FMT-TERNARY-WRAP"),
    SFLIT16("FMT-TERNARY-ALIGN"),
    SFLIT16("FMT-CALL-FIRST-TOPLEVEL"),
    SFLIT16("FMT-CALL-FIRST-MACRO"),
    SFLIT16("FMT-FUNC-ALIGN"),
    SFLIT16("FMT-FUNC-DECL-FIRST"),
    SFLIT16("FMT-FUNC-DEF-FIRST"),
    SFLIT16("FMT-FUNC-WRAP"),
    SFLIT16("FMT-PARAM-BREAK"),
    SFLIT16("FMT-PARAM-PAIRS"),
    SFLIT16("FMT-STRING-SPLIT"),
    SFLIT16("FMT-LITERAL-ALIGN"),
    SFLIT16("FMT-ARG-ALIGN"),
    SFLIT16("STYLE-SP-SOA"),
    SFLIT16("FMT-FORMAT-LINE"),
    SFLIT16("FMT-FORMAT-SPLIT"),
    SFLIT16("FMT-FORMAT-ARGS-WRAP"),
    SFLIT16("FMT-RELATED-ARGS"),
    SFLIT16("FMT-CLAMP-ARGS"),
    SFLIT16("FMT-ASSERT-CLOSE-ARGS"),
    SFLIT16("FMT-STRING-PAIR"),
    SFLIT16("FMT-CALL-WRAP"),
    SFLIT16("FMT-CALL-FEWER-LINES"),
    SFLIT16("FMT-ASSIGN-WRAP"),
    SFLIT16("FMT-ASSIGN-CALL-WRAP"),
    SFLIT16("FMT-COMMA-SPACING"),
    SFLIT16("FMT-MEMBER-SPACING"),
    SFLIT16("FMT-UNARY-SPACING"),
    SFLIT16("FMT-CAST-SPACING"),
    SFLIT16("FMT-POINTER-SPACING"),
    SFLIT16("FMT-CALL-SPACING"),
    SFLIT16("FMT-TRAILING-COMMA"),
    SFLIT16("FMT-NESTED-BRACES"),
    SFLIT16("FMT-OPEN-BRACE-NEWLINE"),
    SFLIT16("FMT-CASE-NEWLINE"),
    SFLIT16("FMT-DECL-NEWLINE"),
    SFLIT16("FMT-EARLY-RETURN-NEWLINE"),
    SFLIT16("FMT-SEPARATE-LINES"),
    SFLIT16("STYLE-INCDEC"),
    SFLIT16("STYLE-FORBIDDEN-WORD"),
    SFLIT16("STYLE-ZERO-EQUALITY"),
    SFLIT16("FMT-SIZEOF-FIRST"),
    SFLIT16("STYLE-SIZEOF-LITERAL"),
    SFLIT16("STYLE-SIZEOF-LENGTH"),
    SFLIT16("STYLE-SIZEOF-INT64-CAST"),
    SFLIT16("STYLE-FREE2-INT64-CAST"),
    SFLIT16("STYLE-MALLOC2-INT64-CAST"),
    SFLIT16("STYLE-PARAM-IJK"),
    SFLIT16("STYLE-ERROR-NAME"),
    SFLIT16("STYLE-VAR-NAME-DEPTH"),
    SFLIT16("STYLE-DECL-PARAM-NAME"),
    SFLIT16("STYLE-FUNC-NAME-DEPTH"),
    SFLIT16("STYLE-STRING-HELPER"),
    SFLIT16("STYLE-MEMBER-DEPTH"),
    SFLIT16("STYLE-MEMBER-NAME-DEPTH"),
    SFLIT16("TYPE-CONST-SIGNATURE"),
    SFLIT16("TYPE-STDINT-T"),
    SFLIT16("TYPE-ENUM-TYPEDEF"),
    SFLIT16("TYPE-UNION-TYPEDEF"),
    SFLIT16("TYPE-POINTER-TYPEDEF"),
};

static bool
csane_known_rule(char *id, int32 id_len) {
    for (int32 i = 0; i < LENGTH(csane_known_rules); i += 1) {
        StrFlex16 *known = csane_known_rules[i];
        if (STREQUAL(id, id_len, known->data, known->len)) {
            return true;
        }
    }
    return false;
}

/* Policy filenames are resolved relative to the config file itself, making
 * --config portable when the executable is invoked from another directory.
 */
static char *
csane_config_path(char *filename, int32 filename_len,
                  char *path, int32 path_len,
                  int32 *result_len) {
    int32 slash = -1;
    char *result;

    if (path[0] == '/') {
        *result_len = path_len;
        return xstrndup(path, path_len);
    }

    for (int32 i = 0; i < filename_len; i += 1) {
        if (filename[i] == '/') {
            slash = i;
        }
    }
    if (slash < 0) {
        *result_len = path_len;
        return xstrndup(path, path_len);
    }

    *result_len = slash + 1 + path_len;
    result = malloc2(*result_len + 1);
    memcpy64(result, filename, slash + 1);
    memcpy64(result + slash + 1, path, path_len);
    result[*result_len] = '\0';
    return result;
}

/* Parse the operands of forbid-word: WORD DIR... [!DIR...]
 * Directories are relative to the config file and must exist, so that a
 * renamed directory does not silently disable the rule. */
static bool
csane_policy_add_word(CsanePolicy *policy,
                      char *filename, int32 filename_len,
                      char *text, int32 text_len) {
    CsaneForbiddenWord rule = {0};
    char *word;
    int32 offset = 0;
    int32 word_len = csane_word(text, text_len, &offset, &word);
    bool valid = csane_identifier(word, word_len);

    if (!valid) {
        return false;
    }

    rule.word = xstrndup(word, word_len);
    rule.word_len = word_len;
    str_printf(&rule.message, "'%.*s' is forbidden in this directory",
                              word_len, word);
    while (valid
           && (word_len = csane_word(text, text_len, &offset, &word)) > 0) {
        CsanePaths *directories = &rule.forbidden;
        char resolved[PATH_MAX];
        char *path;
        int32 path_len;

        if (word[0] == '!') {
            directories = &rule.allowed;
            word += 1;
            word_len -= 1;
        }
        path = csane_config_path(filename, filename_len,
                                 word, word_len, &path_len);
        valid = word_len > 0 && realpath(path, resolved) != NULL
                && csane_paths_add(directories, resolved,
                                   strnlen32(resolved, PATH_MAX));
        free2(path, path_len + 1);
    }
    if (!valid || strflex16_list_len(&rule.forbidden.strings) <= 0) {
        csane_forbidden_word_free(&rule);
        return false;
    }

    ARRAY_PUSH(policy->forbidden_words, rule);
    return true;
}

/* Add the operands of separate-lines: REGEX REGEX */
static bool
csane_policy_add_separation(CsanePolicy *policy,
                            char *before, int32 before_len,
                            char *after, int32 after_len) {
    CsaneLineSeparation rule = {0};

    if (!csane_policy_add_regex(&rule.before, before, before_len,
                                NULL, 0, NULL, 0, 0)
        || !csane_policy_add_regex(&rule.after, after, after_len,
                                   NULL, 0, NULL, 0, 0)) {
        csane_line_separation_free(&rule);
        return false;
    }

    str_printf(&rule.message,
               "add an empty line between lines matching '%.*s' and '%.*s'",
               before_len, before, after_len, after);
    ARRAY_PUSH(policy->line_separations, rule);
    return true;
}

bool
csane_policy_config(CsanePolicy *policy, char *filename, int32 filename_len) {
    char *text = NULL;
    int32 len = read_entire_file(filename, &text);
    bool ok = true;
    int32 start = 0;
    int32 lineno = 1;

    if (len < 0 || text == NULL) {
        error2("%.*s: unable to read csanecheck policy\n",
               filename_len, filename);
        return false;
    }

    for (int32 i = 0; i <= len; i += 1) {
        bool _i13_result;
        bool _i13_predicate;
        if (i < len && text[i] != '\n') {
            continue;
        }
        text[i] = '\0';
        do {
            char *_i13_line = text + start;
            int32 _i13_line_len = i - start;

            int32 offset = 0;
            char *key;
            char *first;
            char *second;
            char *extra;
            char *fourth;
            int32 key_len = csane_word(_i13_line, _i13_line_len, &offset, &key);
            int32 first_len;
            int32 second_len;
            int32 extra_len;
            int32 columns;
            bool valid = false;

            if (key == NULL || key[0] == '#') {
                _i13_result = true;
                goto _i13_done;
            }
            if (STREQUAL(key, key_len, "break-params")) {
                _i13_result = csane_policy_add_break(policy,
                                                     _i13_line + offset,
                                                     _i13_line_len - offset);
                if (!_i13_result) {
                    error2("%.*s:%d: break-params expects leading parameters"
                           " with one '|' after a comma\n",
                           filename_len, filename, lineno);
                }
                goto _i13_done;
            }
            if (STREQUAL(key, key_len, "pair-params")) {
                _i13_result = csane_policy_add_pair(policy,
                                                    _i13_line + offset,
                                                    _i13_line_len - offset);
                if (!_i13_result) {
                    error2("%.*s:%d: pair-params expects a regex and one"
                           " parameter with one '?'\n",
                           filename_len, filename, lineno);
                }
                goto _i13_done;
            }
            if (STREQUAL(key, key_len, "forbid-word")) {
                _i13_result = csane_policy_add_word(policy,
                                                    filename, filename_len,
                                                    _i13_line + offset,
                                                    _i13_line_len - offset);
                if (!_i13_result) {
                    error2("%.*s:%d: forbid-word expects an identifier and"
                           " existing directories (DIR or !DIR)\n",
                           filename_len, filename, lineno);
                }
                goto _i13_done;
            }
            first_len = csane_word(_i13_line, _i13_line_len, &offset, &first);
            second_len = csane_word(_i13_line, _i13_line_len, &offset, &second);
            extra_len = csane_word(_i13_line, _i13_line_len, &offset, &extra);
            csane_word(_i13_line, _i13_line_len, &offset, &fourth);
            if (STREQUAL(key, key_len, "exclude")
                && first && (second == NULL)) {
                valid = csane_policy_add_regex(&policy->excludes,
                                               first, first_len,
                                               NULL, 0, NULL, 0, 0);
            } else if (STREQUAL(key, key_len, "no-column-limit")
                && first && (second == NULL)) {
                valid = csane_policy_add_regex(&policy->no_columns,
                                               first, first_len,
                                               NULL, 0, NULL, 0, 0);
            } else if (STREQUAL(key, key_len, "column-limit") && first
                       && (second == NULL)
                       && csane_number(first, first_len, &columns)) {
                policy->default_columns = columns;
                valid = true;
            } else if (STREQUAL(key, key_len, "columns")
                       && first && second && (extra == NULL)
                       && csane_number(second, second_len, &columns)) {
                valid = csane_policy_add_regex(&policy->column_overrides,
                                               first, first_len,
                                               NULL, 0, NULL, 0, columns);
            } else if (STREQUAL(key, key_len, "allow-rule")
                       && first && second && (extra == NULL)
                       && csane_known_rule(first, first_len)) {
                valid = csane_policy_add_regex(&policy->rule_exemptions,
                                               second, second_len,
                                               first, first_len, NULL, 0, 0);
            } else if (STREQUAL(key, key_len, "allow-function-rule")
                       && first && second && extra && (fourth == NULL)
                       && csane_known_rule(first, first_len)) {
                valid = csane_policy_add_regex(&policy->rule_exemptions,
                                               second, second_len,
                                               first, first_len,
                                               extra, extra_len, 0);
            } else if (STREQUAL(key, key_len, "allow-typedef-rule")
                       && first && second && extra && (fourth == NULL)
                       && STREQUAL(first, first_len, "TYPE-POINTER-TYPEDEF")) {
                valid = csane_policy_add_regex(&policy->typedef_exemptions,
                                               second, second_len,
                                               first, first_len,
                                               extra, extra_len, 0);
            } else if (STREQUAL(key, key_len, "allow-macro-rule")
                       && first && second && extra && (fourth == NULL)
                       && (STREQUAL(first, first_len,
                                    "FMT-CALL-FIRST-TOPLEVEL")
                           || STREQUAL(first, first_len,
                                       "STYLE-MANUAL-2D-INDEX"))) {
                valid = csane_policy_add_regex(&policy->macro_exemptions,
                                               second, second_len,
                                               first, first_len,
                                               extra, extra_len, 0);
            } else if (STREQUAL(key, key_len, "forbid-zero-equality")
                       && first && (second == NULL)) {
                valid = csane_policy_add_regex(&policy->zero_equalities,
                                               first, first_len,
                                               NULL, 0, NULL, 0, 0);
            } else if (STREQUAL(key, key_len, "pair-end")
                       && first && (second == NULL)) {
                valid = csane_policy_add_regex(&policy->pair_ends,
                                               first, first_len,
                                               NULL, 0, NULL, 0, 0);
            } else if (STREQUAL(key, key_len, "separate-lines")
                       && first && second && (extra == NULL)) {
                valid = csane_policy_add_separation(policy,
                                                    first, first_len,
                                                    second, second_len);
            } else if (STREQUAL(key, key_len, "function-annotation")
                       && csane_identifier(first, first_len)
                       && (second == NULL)) {
                valid = csane_paths_add(&policy->function_annotations,
                                        first, first_len);
            } else if (STREQUAL(key, key_len, "never-use")
                       && csane_identifier(first, first_len)
                       && (second == NULL)) {
                valid = csane_paths_add(&policy->never_names, first, first_len);
            } else if (STREQUAL(key, key_len, "cbase-only")
                       && csane_identifier(first, first_len)
                       && (second == NULL)) {
                valid = csane_paths_add(&policy->cbase_names, first, first_len);
            } else if (STREQUAL(key, key_len, "clear-never-use")
                && (first == NULL)) {
                csane_paths_free(&policy->never_names);
                valid = true;
            } else if (STREQUAL(key, key_len, "clear-cbase-only")
                && (first == NULL)) {
                csane_paths_free(&policy->cbase_names);
                valid = true;
            } else if (STREQUAL(key, key_len, "never-use-file")
                && first && (second == NULL)) {
                int32 path_len;
                char *path = csane_config_path(filename, filename_len,
                                               first, first_len, &path_len);
                valid = csane_load_names(&policy->never_names, path, path_len);
                free2(path, path_len + 1);
            } else if (STREQUAL(key, key_len, "cbase-only-file")
                && first && (second == NULL)) {
                int32 path_len;
                char *path = csane_config_path(filename, filename_len,
                                               first, first_len, &path_len);
                valid = csane_load_names(&policy->cbase_names, path, path_len);
                free2(path, path_len + 1);
            } else if (STREQUAL(key, key_len, "cbase-root")
                && first && (second == NULL)) {
                int32 path_len;
                char *path = csane_config_path(filename, filename_len,
                                               first, first_len, &path_len);
                valid = csane_policy_add_root(policy, path, path_len);
                free2(path, path_len + 1);
            }
            if (!valid) {
                error2("%.*s:%d: invalid csanecheck policy directive: %.*s\n",
                       filename_len, filename, lineno, key_len, key);
            }
            _i13_result = valid;
            goto _i13_done;
            _i13_done: ;
        } while (false);
        _i13_predicate = !_i13_result;
        if (_i13_predicate) {
            ok = false;
        }
        start = i + 1;
        lineno += 1;
    }
    free2(text, len + 1);
    return ok;
}

bool
csane_policy_filter(char *path, int32 path_len,
                    char *filter, int32 filter_len) {
                        bool _i14_result;
                        bool _i14_predicate;
    char *basename = path;
    char *filter_base = filter;
    int32 n;
    int32 m;

    if (filter == NULL || filter_len <= 0) {
        return true;
    }

    for (int32 i = 0; i < path_len; i += 1) {
        if (path[i] == '/') {
            basename = path + i + 1;
        }
    }
    for (int32 i = 0; i < filter_len; i += 1) {
        if (filter[i] == '/') {
            filter_base = filter + i + 1;
        }
    }
    n = path_len - (int32)(basename - path);
    m = filter_len - (int32)(filter_base - filter);
    if (STREQUAL(path, path_len, filter, filter_len)
        || STREQUAL(basename, n, filter_base, m)) {
        return true;
    }
    if (ENDS_WITH(basename, n, ".h") || ENDS_WITH(basename, n, ".H")
        || ENDS_WITH(basename, n, ".C")) {
        return true;
    }

    if (ENDS_WITH(basename, n, ".c")) {
        n -= 2;
    }
    if (ENDS_WITH(filter_base, m, ".c")) {
        m -= 2;
    }
    if (STREQUAL(basename, n, filter_base, m)) {
        return true;
    }

    do {
        int32 _i14_len = filter_len;

        if (filter == NULL) {
            _i14_result = false;
            goto _i14_done;
        }
        if (ENDS_WITH(filter, _i14_len, "ryu")) {
            _i14_result = _i14_len == 3 || filter[_i14_len - 4] == '/';
            goto _i14_done;
        }
        if (ENDS_WITH(filter, _i14_len, "ryu.c")) {
            _i14_result = _i14_len == 5 || filter[_i14_len - 6] == '/';
            goto _i14_done;
        }
        _i14_result = false;
        goto _i14_done;
        _i14_done: ;
    } while (false);
    _i14_predicate = _i14_result;
    if (_i14_predicate) {
        _i14_predicate = ENDS_WITH(basename,
                                   path_len - (int32)(basename - path), ".c");
    }
    if (_i14_predicate) {
        char *ryu = NULL;
        if (BEGINS_WITH(path, path_len, "ryu/")) {
            ryu = path + 4;
        } else {
            for (int32 i = 0; i + 5 <= path_len; i += 1) {
                if (path[i] == '/'
                    && BEGINS_WITH(path + i + 1, path_len - i - 1, "ryu/")) {
                    ryu = path + i + 5;
                    break;
                }
            }
        }
        if (ryu) {
            int32 ryu_len = path_len - (int32)(ryu - path);
            for (int32 i = 0; i < ryu_len; i += 1) {
                if (ryu[i] == '/') {
                    return false;
                }
            }
            return true;
        }
    }
    return false;
}

/* Resolve the containing directory, not the source file: file symlinks
 * retain their selected name (for example src/alias.c). Also normalize
 * project-relative paths supplied outside the project working directory.
 */

bool
csane_policy_selected(CsanePolicy *policy, char *path, int32 path_len,
                      char *filter, int32 filter_len) {
                          char *source;
    char resolved[PATH_MAX];
    int32 source_len;
    char *_i15_result;

    do {
        int32 *_i15_selected_len = &source_len;

        char directory[PATH_MAX];
        char *basename = path;
        int32 longest = -1;
        char *selected = path;
        int32 size;
        int32 dir_len;
        int32 base_len;
        int32 count = strflex16_list_len(&policy->project_roots.strings);
        int32 resolved_path_len;

        *_i15_selected_len = path_len;
        for (int32 j = 0; j < path_len; j += 1) {
            if (path[j] == '/') {
                basename = path + j + 1;
            }
        }
        for (int32 i = 0; i < count; i += 1) {
            char *root = policy->project_roots.strings.items[i]->data;
            int32 length = policy->project_roots.strings.items[i]->len;
            if (length > longest && csane_path_prefix(path, path_len,
                                                      root, length)
                && path[length] == '/') {
                selected = path + length + 1;
                *_i15_selected_len = path_len - length - 1;
                longest = length;
            }
        }
        if (longest >= 0) {
            _i15_result = selected;
            goto _i15_done;
        }
        size = (int32)(basename - path);
        if (size >= PATH_MAX) {
            _i15_result = path;
            goto _i15_done;
        }
        if (size == 0) {
            directory[0] = '.';
            directory[1] = '\0';
        } else if (size == 1) {
            directory[0] = '/';
            directory[1] = '\0';
        } else {
            memcpy64(directory, path, size - 1);
            directory[size - 1] = '\0';
        }
        if (realpath(directory, resolved) == NULL) {
            _i15_result = path;
            goto _i15_done;
        }
        dir_len = strnlen32(resolved, PATH_MAX);
        base_len = path_len - (int32)(basename - path);
        if (dir_len + base_len + 2 >= PATH_MAX) {
            _i15_result = path;
            goto _i15_done;
        }
        resolved[dir_len] = '/';
        memcpy64(resolved + dir_len + 1, basename, base_len);
        resolved_path_len = dir_len + base_len + 1;
        resolved[resolved_path_len] = '\0';
        for (int32 i = 0; i < count; i += 1) {
            char *root = policy->project_roots.strings.items[i]->data;
            int32 length = policy->project_roots.strings.items[i]->len;
            if (length > longest
                && csane_path_prefix(resolved, resolved_path_len, root, length)
                && resolved[length] == '/') {
                selected = resolved + length + 1;
                *_i15_selected_len = resolved_path_len - length - 1;
                longest = length;
            }
        }
        _i15_result = selected;
        goto _i15_done;
        _i15_done: ;
    } while (false);
    source = _i15_result;
    if (!csane_source_allowed(source, source_len)
        || csane_policy_match(&policy->excludes, source, source_len)) {
        return false;
    }
    return csane_policy_filter(source, source_len, filter, filter_len);
}

#endif /* CSANECHECK_CONFIG_C */
