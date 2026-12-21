// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#define CBASE_IMPLEMENT
#define CMETA_IMPLEMENT
#include "cbase.h"
#include "meta.h"

enum {
    CDEPENDS_SNAPSHOT_VERSION = 2,
    CDEPENDS_FLAG_INCOMPLETE = 1,
    CDEPENDS_MAX_INCLUDE_DEPTH = 64,
    CDEPENDS_MAX_INCLUDE_VISITS = 4096,
};

/* Versioned, host-local records. All fields have the same representation. */
typedef struct Snapshot {
    uint64 version;
    uint64 destination;
    uint64 inputs;
    uint64 flags;
    uint64 checksum;
} Snapshot;

typedef struct FileStamp {
    uint64 size;
    uint64 seconds;
    uint64 nanoseconds;
    uint64 content;
} FileStamp;

typedef struct MacroOp {
    char *name;
    char *value;
    int32 name_len;
    int32 value_len;
    bool define;
} MacroOp;

typedef struct ParsedFile {
    char *path;
    char *canonical;
    FileStamp stamp;
    char *text;
    int32 text_len;
    Tokenization tokens;
    CPreprocessorAnalysis analysis;
    bool analysis_ok;
} ParsedFile;

typedef struct IncludeFrame {
    char *path;
    int32 line;
} IncludeFrame;

typedef struct DiscoveredEdge {
    char *includer;
    char *operand;
} DiscoveredEdge;

typedef struct ScanConfig {
    char **include_dirs;
    char **quote_dirs;
    char **system_dirs;
    char **forced_includes;
    char **sources;
    char **deps;
    MacroOp *macros;
    char *compiler;
    char *os;
    char *discover_glob;
    char *exclude_define;
    int32 discover_glob_len;
    int32 exclude_define_len;
    bool has_include_level;
    bool has_include_builtin;
    bool incomplete;
    String incomplete_reason;
} ScanConfig;

typedef struct Scanner {
    ScanConfig *config;
    ParsedFile **cache;
    int32 *cache_slots;
    int32 cache_cap;
    ParsedFile **recorded;
    int32 *recorded_slots;
    int32 recorded_cap;
    IncludeFrame *stack;
    DiscoveredEdge *discovered;
    String lookup_trace;
    Tokenization *macro_tokens;
    int32 visit_count;
    bool error_occurred;
    bool incomplete;
} Scanner;

enum LookupResult {
    LOOKUP_MISSING,
    LOOKUP_FOUND_PROJECT,
    LOOKUP_FOUND_SYSTEM,
};

static char *level_strings[CDEPENDS_MAX_INCLUDE_DEPTH + 1] = {
    "0",  "1",  "2",  "3",  "4",  "5",  "6",  "7",  "8",  "9",
    "10", "11", "12", "13", "14", "15", "16", "17", "18", "19",
    "20", "21", "22", "23", "24", "25", "26", "27", "28", "29",
    "30", "31", "32", "33", "34", "35", "36", "37", "38", "39",
    "40", "41", "42", "43", "44", "45", "46", "47", "48", "49",
    "50", "51", "52", "53", "54", "55", "56", "57", "58", "59",
    "60", "61", "62", "63", "64",
};

static void
append_argument(String *bytes, char *argument) {
    int32 len = strlen32(argument);
    str_append(bytes, (char *)&len, SIZEOF(len));
    str_append(bytes, argument, len);
}

static uint64
stamp_hash_bytes(char *data, int64 size) {
    uint64 hash = 0;
    int64 offset = 0;

    while (offset < size) {
        int64 chunk = size - offset;
        if (chunk > 65536) {
            chunk = 65536;
        }
        hash = rapidhash_withSeed(data + offset, chunk, hash);
        offset += chunk;
    }
    return hash;
}

static void
stamp_from_stat(struct stat *info, FileStamp *stamp) {
    stamp->size = (uint64)info->st_size;
    stamp->seconds = (uint64)info->st_mtime;
#if OS_MAC
    stamp->nanoseconds = (uint64)info->st_mtimespec.tv_nsec;
#elif OS_UNIX
    stamp->nanoseconds = (uint64)info->st_mtim.tv_nsec;
#else
    stamp->nanoseconds = 0;
#endif
}

static int
file_stamp(char *path, FileStamp *stamp) {
    struct stat info;
    char buffer[65536];
    FILE *file;
    bool failed;

    if (stat(path, &info) < 0) {
        return -errno;
    }
    if (!S_ISREG(info.st_mode)) {
        return -EINVAL;
    }
    if ((file = fopen(path, "rb")) == NULL) {
        return -errno;
    }
    stamp_from_stat(&info, stamp);
    stamp->content = 0;
    for (;;) {
        int64 count = fread64(buffer, 1, SIZEOF(buffer), file);
        if (count > 0) {
            stamp->content = rapidhash_withSeed(buffer, count, stamp->content);
        }
        if (count < SIZEOF(buffer)) {
            break;
        }
    }
    failed = ferror(file) != 0;
    if ((fclose(file) != 0) || failed) {
        return -EIO;
    }
    return 0;
}

/* Resolve the parent even when a target or state file does not exist yet. */
static bool
resolve_destination(char *path, char *resolved) {
#if OS_WINDOWS
    return _fullpath(resolved, path, PATH_MAX) != NULL;
#else
    char *slash = memrchr64(path, '/', strlen32(path));
    char *name = slash ? slash + 1 : path;
    char parent[PATH_MAX];
    int64 len = slash ? slash - path : 0;

    if (len >= SIZEOF(parent)) {
        return false;
    }
    memcpy64(parent, path, len);
    parent[len] = '\0';
    if (realpath(len ? parent : (slash ? "/" : "."), resolved) == NULL) {
        return false;
    }
    len = strlen32(resolved);
    if (len + strlen32(name) + 2 > PATH_MAX) {
        return false;
    }
    if (resolved[len - 1] != '/') {
        resolved[len++] = '/';
    }
    memcpy64(resolved + len, name, strlen32(name) + 1);
    return true;
#endif
}

static bool
same_path(char *left, char *right) {
    struct stat a;
    struct stat b;
    char first[PATH_MAX];
    char second[PATH_MAX];

    if (strequal(left, right)
        || ((stat(left, &a) == 0) && (stat(right, &b) == 0) && (a.st_ino != 0)
            && (a.st_dev == b.st_dev) && (a.st_ino == b.st_ino))) {
        return true;
    }
    if (!resolve_destination(left, first)
        || !resolve_destination(right, second)) {
        return false;
    }
#if OS_WINDOWS
    return _stricmp(first, second) == 0;
#else
    return strequal(first, second);
#endif
}

static int
publish(char *path, void *bytes, int32 size) {
    String temp = {0};
    int fd;
    int status = 0;

    str_printf(&temp, "%s.XXXXXX", path);
    fd = cbase_mkstemps(temp.data, 0);
    if (fd < 0) {
        str_free(&temp);
        return -errno;
    }
    if (write64(fd, bytes, size) != size) {
        status = -EIO;
    }
    if (XCLOSE(&fd, temp.data) < 0) {
        status = -EIO;
    }
#if OS_WINDOWS
    if ((status == 0)
        && !MoveFileExA(temp.data, path, MOVEFILE_REPLACE_EXISTING)) {
        windows_set_errno(GetLastError());
        status = -errno;
    }
#else
    if ((status == 0) && (rename(temp.data, path) != 0)) {
        status = -errno;
    }
#endif
    if (status < 0) {
        cbase_unlink(temp.data);
    }
    str_free(&temp);
    return status;
}

static char *
dup_cstr(char *text, int32 len) {
    char *copy = xmalloc(len + 1, false);
    memcpy64(copy, text, len);
    copy[len] = '\0';
    return copy;
}

static bool
path_is_absolute(char *path, int32 len) {
    if (len <= 0) {
        return false;
    }
    if (path[0] == '/') {
        return true;
    }
#if OS_WINDOWS
    if ((path[0] == '\\') || ((len >= 2) && (path[1] == ':'))) {
        return true;
    }
#endif
    return false;
}

static bool
is_regular_file(char *path) {
    struct stat info;
    return (stat(path, &info) == 0) && S_ISREG(info.st_mode);
}

static void
join_path(char *dir, int32 dir_len, char *name, int32 name_len, String *out) {
    str_clear(out);
    if ((dir_len == 0) || ((dir_len == 1) && (dir[0] == '.'))) {
        str_append(out, name, name_len);
        return;
    }
    str_append(out, dir, dir_len);
    if ((dir[dir_len - 1] != '/') && (dir[dir_len - 1] != '\\')) {
        str_append_byte(out, '/');
    }
    str_append(out, name, name_len);
}

static void
path_dirname(char *path, int32 *out_len) {
    int32 len = strlen32(path);
    int32 i = len;

    while (i > 0) {
        i -= 1;
        if ((path[i] == '/') || (path[i] == '\\')) {
            *out_len = i == 0 ? 1 : i;
            return;
        }
    }
    *out_len = 0;
}

static char *
canonicalize_existing_path(char *path) {
    char resolved[PATH_MAX];

#if OS_WINDOWS
    if (_fullpath(resolved, path, PATH_MAX) != NULL) {
        return dup_cstr(resolved, strlen32(resolved));
    }
#else
    if (realpath(path, resolved) != NULL) {
        return dup_cstr(resolved, strlen32(resolved));
    }
#endif
    return dup_cstr(path, strlen32(path));
}

static void
file_table_rehash(ParsedFile **items, int32 **slots_ptr, int32 *cap_ptr) {
    int32 new_cap = *cap_ptr < 32 ? 64 : (*cap_ptr*2);
    int32 *new_slots = xmalloc(new_cap*SIZEOF(*new_slots), false);
    int32 count = ARRAY_LEN(items);

    for (int32 i = 0; i < new_cap; i += 1) {
        new_slots[i] = -1;
    }
    for (int32 i = 0; i < count; i += 1) {
        uint64 h = rapidhash(items[i]->canonical,
                             strlen32(items[i]->canonical));
        int32 slot = (int32)(h & (uint64)(new_cap - 1));
        while (new_slots[slot] >= 0) {
            slot = (slot + 1) & (new_cap - 1);
        }
        new_slots[slot] = i;
    }
    free(*slots_ptr);
    *slots_ptr = new_slots;
    *cap_ptr = new_cap;
}

static ParsedFile *
file_table_find(ParsedFile **items, int32 *slots, int32 cap, char *canonical) {
    uint64 h;
    int32 slot;

    if ((cap == 0) || (slots == NULL)) {
        return NULL;
    }
    h = rapidhash(canonical, strlen32(canonical));
    slot = (int32)(h & (uint64)(cap - 1));
    while (slots[slot] >= 0) {
        ParsedFile *entry = items[slots[slot]];
        if (strequal(entry->canonical, canonical)) {
            return entry;
        }
        slot = (slot + 1) & (cap - 1);
    }
    return NULL;
}

static void
file_table_insert(ParsedFile ***items_ptr, int32 **slots_ptr, int32 *cap_ptr,
                  ParsedFile *entry) {
    int32 index = ARRAY_LEN(*items_ptr);
    uint64 h;
    int32 slot;

    ARRAY_PUSH(*items_ptr, entry);
    if ((index + 1)*2 >= *cap_ptr) {
        file_table_rehash(*items_ptr, slots_ptr, cap_ptr);
        return;
    }
    h = rapidhash(entry->canonical, strlen32(entry->canonical));
    slot = (int32)(h & (uint64)(*cap_ptr - 1));
    while ((*slots_ptr)[slot] >= 0) {
        slot = (slot + 1) & (*cap_ptr - 1);
    }
    (*slots_ptr)[slot] = index;
}

static ParsedFile *
scanner_load_file(Scanner *s, char *path) {
    char *canonical = canonicalize_existing_path(path);
    ParsedFile *existing = file_table_find(s->cache, s->cache_slots,
                                           s->cache_cap, canonical);
    struct stat info;
    FILE *file;
    char *text;
    int64 read_count;
    bool failed;
    ParsedFile *entry;

    if (existing) {
        free(canonical);
        return existing;
    }
    if (stat(path, &info) < 0) {
        error("%s: %s\n", path, strerror(errno));
        free(canonical);
        return NULL;
    }
    if (!S_ISREG(info.st_mode)) {
        error("%s: %s\n", path, strerror(EINVAL));
        free(canonical);
        return NULL;
    }
    if (info.st_size >= INT32_MAX) {
        error("%s: file too large\n", path);
        free(canonical);
        return NULL;
    }
    if ((file = fopen(path, "rb")) == NULL) {
        error("%s: %s\n", path, strerror(errno));
        free(canonical);
        return NULL;
    }
    text = xmalloc((int32)info.st_size + 1, false);
    read_count = info.st_size > 0
                 ? fread64(text, 1, (int64)info.st_size, file) : 0;
    failed = (ferror(file) != 0) || (read_count != (int64)info.st_size);
    if ((fclose(file) != 0) || failed) {
        error("%s: %s\n", path, strerror(EIO));
        free(text);
        free(canonical);
        return NULL;
    }
    text[info.st_size] = '\0';

    entry = xmalloc(SIZEOF(*entry), true);
    entry->path = dup_cstr(path, strlen32(path));
    entry->canonical = canonical;
    stamp_from_stat(&info, &entry->stamp);
    entry->stamp.content = stamp_hash_bytes(text, (int64)info.st_size);
    entry->text = text;
    entry->text_len = (int32)info.st_size;
    entry->tokens = tokenize(entry->text, entry->text_len);
    entry->analysis_ok = c_preprocessor_analysis_init(&entry->analysis,
                                                      &entry->tokens);
    file_table_insert(&s->cache, &s->cache_slots, &s->cache_cap, entry);
    return entry;
}

static void
scanner_record_file(Scanner *s, ParsedFile *entry) {
    ParsedFile *found = file_table_find(s->recorded, s->recorded_slots,
                                        s->recorded_cap, entry->canonical);
    if (found) {
        return;
    }
    file_table_insert(&s->recorded, &s->recorded_slots, &s->recorded_cap,
                      entry);
}

static void
scanner_print_chain(Scanner *s) {
    for (int32 i = ARRAY_LEN(s->stack) - 1; i >= 0; i -= 1) {
        IncludeFrame frame = s->stack[i];
        if (frame.line > 0) {
            error2("  from %s:%d\n", frame.path, frame.line);
        } else {
            error2("  from %s\n", frame.path);
        }
    }
}

static int32
line_number_at(char *text, int32 offset) {
    int32 line = 1;
    for (int32 i = 0; i < offset; i += 1) {
        if (text[i] == '\n') {
            line += 1;
        }
    }
    return line;
}

static enum LookupResult
resolve_include_path(ScanConfig *config, char *includer_path, Token name,
                     enum CPreprocessorIncludeKind kind, bool forced,
                     String *out_path) {
    str_clear(out_path);
    if (path_is_absolute(name.text, name.len)) {
        str_append(out_path, name.text, name.len);
        if (is_regular_file(out_path->data)) {
            return LOOKUP_FOUND_PROJECT;
        }
        return kind == C_PREPROCESSOR_INCLUDE_ANGLED
               ? LOOKUP_FOUND_SYSTEM : LOOKUP_MISSING;
    }
    if (forced) {
        str_append(out_path, name.text, name.len);
        if (is_regular_file(out_path->data)) {
            return LOOKUP_FOUND_PROJECT;
        }
    }
    if ((kind == C_PREPROCESSOR_INCLUDE_QUOTED) && includer_path) {
        int32 dir_len = 0;
        path_dirname(includer_path, &dir_len);
        join_path(includer_path, dir_len, name.text, name.len, out_path);
        if (is_regular_file(out_path->data)) {
            return LOOKUP_FOUND_PROJECT;
        }
    }
    if ((kind == C_PREPROCESSOR_INCLUDE_QUOTED) || forced) {
        for (int32 i = 0; i < ARRAY_LEN(config->quote_dirs); i += 1) {
            char *dir = config->quote_dirs[i];
            join_path(dir, strlen32(dir), name.text, name.len, out_path);
            if (is_regular_file(out_path->data)) {
                return LOOKUP_FOUND_PROJECT;
            }
        }
    }
    for (int32 i = 0; i < ARRAY_LEN(config->include_dirs); i += 1) {
        char *dir = config->include_dirs[i];
        join_path(dir, strlen32(dir), name.text, name.len, out_path);
        if (is_regular_file(out_path->data)) {
            return LOOKUP_FOUND_PROJECT;
        }
    }
    for (int32 i = 0; i < ARRAY_LEN(config->system_dirs); i += 1) {
        char *dir = config->system_dirs[i];
        join_path(dir, strlen32(dir), name.text, name.len, out_path);
        if (is_regular_file(out_path->data)) {
            return LOOKUP_FOUND_SYSTEM;
        }
    }
    return kind == C_PREPROCESSOR_INCLUDE_ANGLED
           ? LOOKUP_FOUND_SYSTEM : LOOKUP_MISSING;
}

static int32
scanner_has_include(void *context, Token path,
                    enum CPreprocessorIncludeKind kind) {
    Scanner *s = context;
    char *includer = ARRAY_LEN(s->stack) > 0
                     ? s->stack[ARRAY_LEN(s->stack) - 1].path : NULL;
    String resolved = {0};
    enum LookupResult result;

    if (!s->config->has_include_builtin) {
        return -1;
    }
    result = resolve_include_path(s->config, includer, path, kind, false,
                                  &resolved);
    str_free(&resolved);
    if (result == LOOKUP_FOUND_PROJECT) {
        return 1;
    }
    if (result == LOOKUP_MISSING) {
        return 0;
    }
    return -1;
}

static void
set_include_level(Scanner *s, CMacroEnvironment *env, int32 level) {
    if (!s->config->has_include_level) {
        return;
    }
    if ((level < 0) || (level > CDEPENDS_MAX_INCLUDE_DEPTH)) {
        return;
    }
    c_macro_set(env, (CMacroBinding){
        .name = (Token){
            .kind = TOKEN_IDENT,
            .text = "__INCLUDE_LEVEL__",
            .len = 17,
        },
        .value = (Token){
            .kind = TOKEN_LITERAL,
            .text = level_strings[level],
            .len = strlen32(level_strings[level]),
        },
        .state = C_MACRO_DEFINED,
    });
}

static void
scanner_record_discovered(Scanner *s, char *includer_path, Token operand) {
    char *inc = includer_path ? includer_path : "";

    for (int32 i = 0; i < ARRAY_LEN(s->discovered); i += 1) {
        DiscoveredEdge edge = s->discovered[i];
        if (strequal(edge.includer, inc)
            && (strlen32(edge.operand) == operand.len)
            && (memcmp64(edge.operand, operand.text, operand.len) == 0)) {
            return;
        }
    }
    ARRAY_PUSH(s->discovered, ((DiscoveredEdge){
        .includer = dup_cstr(inc, strlen32(inc)),
        .operand = dup_cstr(operand.text, operand.len),
    }));
}

static bool
scanner_visit_include(void *context, CMacroEnvironment *env,
                      CPreprocessorDirective *directive, Token path,
                      enum CPreprocessorIncludeKind kind, bool possible) {
    Scanner *s = context;
    int32 stack_len = ARRAY_LEN(s->stack);
    char *includer_path = stack_len > 0 ? s->stack[stack_len - 1].path : NULL;
    ParsedFile *includer = NULL;
    int32 line = 0;
    String resolved = {0};
    enum LookupResult lookup;
    ParsedFile *child;
    bool matched_discover = false;
    bool ok;

    if (includer_path) {
        char *canon = canonicalize_existing_path(includer_path);
        includer = file_table_find(s->cache, s->cache_slots, s->cache_cap,
                                   canon);
        free(canon);
        if (includer && directive) {
            line = line_number_at(includer->text, directive->source.start);
            s->stack[stack_len - 1].line = line;
        }
    }
    if ((s->config->discover_glob != NULL)
        && util_glob_match(path.text, path.len,
                           s->config->discover_glob,
                           s->config->discover_glob_len)) {
        matched_discover = true;
        scanner_record_discovered(s, includer_path, path);
    }
    lookup = resolve_include_path(s->config, includer_path, path, kind, false,
                                  &resolved);
    if (lookup == LOOKUP_FOUND_SYSTEM) {
        append_argument(&s->lookup_trace, "<sys>");
        str_append(&s->lookup_trace, path.text, path.len);
        str_free(&resolved);
        return true;
    }
    if (lookup == LOOKUP_MISSING) {
        if (matched_discover) {
            str_free(&resolved);
            return true;
        }
        if (possible) {
            error2("cdepends: unresolved possible include \"%.*s\" at %s:%d\n",
                   path.len, path.text,
                   includer_path != NULL ? includer_path : "<input>", line);
            scanner_print_chain(s);
            s->incomplete = true;
        } else {
            error2("cdepends: missing include \"%.*s\" at %s:%d\n",
                   path.len, path.text,
                   includer_path != NULL ? includer_path : "<input>", line);
            scanner_print_chain(s);
            s->error_occurred = true;
        }
        str_free(&resolved);
        return false;
    }
    append_argument(&s->lookup_trace, resolved.data);
    child = scanner_load_file(s, resolved.data);
    str_free(&resolved);
    if (child == NULL) {
        s->error_occurred = true;
        return false;
    }
    scanner_record_file(s, child);
    if (ARRAY_LEN(s->stack) >= CDEPENDS_MAX_INCLUDE_DEPTH) {
        error2("cdepends: include recursion limit reached at %s\n",
               child->path);
        scanner_print_chain(s);
        s->incomplete = true;
        return false;
    }
    s->visit_count += 1;
    if (s->visit_count > CDEPENDS_MAX_INCLUDE_VISITS) {
        error2("cdepends: exploration budget exhausted at %s\n", child->path);
        scanner_print_chain(s);
        s->incomplete = true;
        return false;
    }
    ARRAY_PUSH(s->stack, ((IncludeFrame){
        .path = child->path,
        .line = 0,
    }));
    set_include_level(s, env, ARRAY_LEN(s->stack) - 1);
    ok = c_preprocessor_evaluate(&child->analysis, env, child->canonical,
                                 possible, scanner_visit_include, s);
    set_include_level(s, env, stack_len - 1);
    ARRAY_SET_COUNT(s->stack, ARRAY_LEN(s->stack) - 1);
    if (!ok && !s->error_occurred && !s->incomplete) {
        error2("cdepends: incomplete directive evaluation in %s\n",
               child->path);
        scanner_print_chain(s);
        s->incomplete = true;
    }
    return ok;
}

static void
seed_macro_ident(CMacroEnvironment *env, char *name, char *value,
                 enum CMacroState state) {
    CMacroBinding binding = {
        .name = (Token){
            .kind = TOKEN_IDENT,
            .text = name,
            .len = strlen32(name),
        },
        .state = state,
    };

    if ((state == C_MACRO_DEFINED) && value && (*value != '\0')) {
        binding.value = (Token){
            .kind = TOKEN_LITERAL,
            .text = value,
            .len = strlen32(value),
        };
    }
    c_macro_set(env, binding);
}

static void
seed_target_profile(ScanConfig *config, CMacroEnvironment *env) {
    if (config->compiler) {
        seed_macro_ident(env, "__clang__", NULL, C_MACRO_UNDEFINED);
        seed_macro_ident(env, "__GNUC__", NULL, C_MACRO_UNDEFINED);
        seed_macro_ident(env, "__TINYC__", NULL, C_MACRO_UNDEFINED);
        seed_macro_ident(env, "_MSC_VER", NULL, C_MACRO_UNDEFINED);
        if (strequal(config->compiler, "gcc")) {
            seed_macro_ident(env, "__GNUC__", "1", C_MACRO_DEFINED);
        } else if (strequal(config->compiler, "clang")) {
            seed_macro_ident(env, "__clang__", "1", C_MACRO_DEFINED);
            seed_macro_ident(env, "__GNUC__", "1", C_MACRO_DEFINED);
        } else if (strequal(config->compiler, "tcc")) {
            seed_macro_ident(env, "__TINYC__", "1", C_MACRO_DEFINED);
            seed_macro_ident(env, "__INCLUDE_LEVEL__", NULL, C_MACRO_UNDEFINED);
        } else if (strequal(config->compiler, "msvc")) {
            seed_macro_ident(env, "_MSC_VER", "1900", C_MACRO_DEFINED);
            seed_macro_ident(env, "__INCLUDE_LEVEL__", NULL, C_MACRO_UNDEFINED);
        }
    }
    if (config->os) {
        seed_macro_ident(env, "__linux__", NULL, C_MACRO_UNDEFINED);
        seed_macro_ident(env, "__APPLE__", NULL, C_MACRO_UNDEFINED);
        seed_macro_ident(env, "__MACH__", NULL, C_MACRO_UNDEFINED);
        seed_macro_ident(env, "__FreeBSD__", NULL, C_MACRO_UNDEFINED);
        seed_macro_ident(env, "__NetBSD__", NULL, C_MACRO_UNDEFINED);
        seed_macro_ident(env, "__OpenBSD__", NULL, C_MACRO_UNDEFINED);
        seed_macro_ident(env, "__CYGWIN__", NULL, C_MACRO_UNDEFINED);
        seed_macro_ident(env, "__MSYS__", NULL, C_MACRO_UNDEFINED);
        seed_macro_ident(env, "_WIN32", NULL, C_MACRO_UNDEFINED);
        seed_macro_ident(env, "_WIN64", NULL, C_MACRO_UNDEFINED);
        seed_macro_ident(env, "__wasm__", NULL, C_MACRO_UNDEFINED);
        if (strequal(config->os, "linux")) {
            seed_macro_ident(env, "__linux__", "1", C_MACRO_DEFINED);
        } else if (strequal(config->os, "macos")) {
            seed_macro_ident(env, "__APPLE__", "1", C_MACRO_DEFINED);
            seed_macro_ident(env, "__MACH__", "1", C_MACRO_DEFINED);
        } else if (strequal(config->os, "windows")) {
            seed_macro_ident(env, "_WIN32", "1", C_MACRO_DEFINED);
            seed_macro_ident(env, "_WIN64", "1", C_MACRO_DEFINED);
        } else if (strequal(config->os, "freebsd")) {
            seed_macro_ident(env, "__FreeBSD__", "1", C_MACRO_DEFINED);
        } else if (strequal(config->os, "netbsd")) {
            seed_macro_ident(env, "__NetBSD__", "1", C_MACRO_DEFINED);
        } else if (strequal(config->os, "openbsd")) {
            seed_macro_ident(env, "__OpenBSD__", "1", C_MACRO_DEFINED);
        } else if (strequal(config->os, "cygwin")) {
            seed_macro_ident(env, "__CYGWIN__", "1", C_MACRO_DEFINED);
        } else if (strequal(config->os, "wasm")) {
            seed_macro_ident(env, "__wasm__", "1", C_MACRO_DEFINED);
        }
    }
}

static void
seed_cli_macros(Scanner *s, CMacroEnvironment *env) {
    for (int32 i = 0; i < ARRAY_LEN(s->config->macros); i += 1) {
        MacroOp op = s->config->macros[i];
        CMacroBinding binding = {
            .name = (Token){
                .kind = TOKEN_IDENT,
                .text = op.name,
                .len = op.name_len,
            },
            .state = op.define ? C_MACRO_DEFINED : C_MACRO_UNDEFINED,
        };

        if (op.define && (op.value != NULL) && (op.value_len > 0)) {
            Tokenization tok = tokenize(op.value, op.value_len);
            int32 first = -1;
            int32 count = 0;

            for (int32 j = 0; j < ARRAY_LEN(tok.tokens); j += 1) {
                if (!token_is_trivia(&tok.tokens[j])) {
                    if (first < 0) {
                        first = j;
                    }
                    count += 1;
                }
            }
            if ((count == 1) && (first >= 0)) {
                binding.value = tok.tokens[first];
                ARRAY_PUSH(s->macro_tokens, tok);
            } else if ((op.value_len >= 3) && (op.value[0] == '<')
                       && (op.value[op.value_len - 1] == '>')) {
                binding.value = (Token){
                    .kind = TOKEN_LITERAL,
                    .text = op.value,
                    .len = op.value_len,
                };
                free_tokenization(&tok);
            } else {
                free_tokenization(&tok);
            }
        }
        c_macro_set(env, binding);
    }
}

static bool
scanner_scan_source(Scanner *s, char *source_path) {
    CMacroEnvironment env = {0};
    ParsedFile *root = scanner_load_file(s, source_path);
    bool ok = true;

    s->visit_count = 0;
    if (root == NULL) {
        s->error_occurred = true;
        return false;
    }

    scanner_record_file(s, root);
    append_argument(&s->lookup_trace, root->path);
    env.has_include = scanner_has_include;
    env.has_include_context = s;
    seed_target_profile(s->config, &env);
    seed_cli_macros(s, &env);

    for (int32 i = 0; i < ARRAY_LEN(s->config->forced_includes); i += 1) {
        char *inc = s->config->forced_includes[i];
        Token name = {
            .text = inc,
            .len = strlen32(inc),
        };
        String resolved = {0};
        enum LookupResult lookup =
            resolve_include_path(s->config, NULL, name,
                                 C_PREPROCESSOR_INCLUDE_QUOTED, true,
                                 &resolved);
        ParsedFile *forced_file;

        if (lookup != LOOKUP_FOUND_PROJECT) {
            error("Cannot find forced include: %s\n", inc);
            str_free(&resolved);
            s->error_occurred = true;
            c_macro_environment_free(&env);
            return false;
        }

        append_argument(&s->lookup_trace, resolved.data);
        forced_file = scanner_load_file(s, resolved.data);
        str_free(&resolved);
        if (forced_file == NULL) {
            s->error_occurred = true;
            c_macro_environment_free(&env);
            return false;
        }

        scanner_record_file(s, forced_file);
        ARRAY_PUSH(s->stack, ((IncludeFrame){
            .path = forced_file->path,
            .line = 0,
        }));
        set_include_level(s, &env, 1);
        ok = c_preprocessor_evaluate(&forced_file->analysis, &env,
                                     forced_file->canonical, false,
                                     scanner_visit_include, s);
        ARRAY_SET_COUNT(s->stack, ARRAY_LEN(s->stack) - 1);
        if (!ok) {
            if (!s->error_occurred && !s->incomplete) {
                error2("cdepends: incomplete directive evaluation in %s\n",
                       forced_file->path);
                s->incomplete = true;
            }
            c_macro_environment_free(&env);
            return false;
        }
    }

    ARRAY_PUSH(s->stack, ((IncludeFrame){
        .path = root->path,
        .line = 0,
    }));
    set_include_level(s, &env, 0);
    ok = c_preprocessor_evaluate(&root->analysis, &env, root->canonical, false,
                                 scanner_visit_include, s);
    ARRAY_SET_COUNT(s->stack, ARRAY_LEN(s->stack) - 1);
    if (!ok && !s->error_occurred && !s->incomplete) {
        error2("cdepends: incomplete directive evaluation in %s\n", root->path);
        s->incomplete = true;
    }
    c_macro_environment_free(&env);
    return ok;
}

static void
scanner_free(Scanner *s) {
    for (int32 i = 0; i < ARRAY_LEN(s->cache); i += 1) {
        ParsedFile *entry = s->cache[i];
        c_preprocessor_analysis_free(&entry->analysis);
        free_tokenization(&entry->tokens);
        free(entry->text);
        free(entry->path);
        free(entry->canonical);
        free(entry);
    }

    ARRAY_FREE(s->cache);
    free(s->cache_slots);
    ARRAY_FREE(s->recorded);
    free(s->recorded_slots);
    ARRAY_FREE(s->stack);

    for (int32 i = 0; i < ARRAY_LEN(s->discovered); i += 1) {
        free(s->discovered[i].includer);
        free(s->discovered[i].operand);
    }

    ARRAY_FREE(s->discovered);
    str_free(&s->lookup_trace);
    for (int32 i = 0; i < ARRAY_LEN(s->macro_tokens); i += 1) {
        free_tokenization(&s->macro_tokens[i]);
    }
    ARRAY_FREE(s->macro_tokens);

    return;
}

static void
scan_config_free(ScanConfig *config) {
    ARRAY_FREE(config->include_dirs);
    ARRAY_FREE(config->quote_dirs);
    ARRAY_FREE(config->system_dirs);
    ARRAY_FREE(config->forced_includes);
    ARRAY_FREE(config->sources);
    ARRAY_FREE(config->deps);
    ARRAY_FREE(config->macros);
    str_free(&config->incomplete_reason);
    return;
}

static bool
parse_define_arg(char *arg, ScanConfig *config) {
    int32 arg_len = strlen32(arg);
    char *eq = memchr64(arg, '=', arg_len);
    MacroOp op = {.define = true};

    if (arg_len == 0) {
        return false;
    }
    if (eq) {
        op.name = arg;
        op.name_len = (int32)(eq - arg);
        op.value = eq + 1;
        op.value_len = arg_len - op.name_len - 1;
    } else {
        op.name = arg;
        op.name_len = arg_len;
        op.value = "1";
        op.value_len = 1;
    }
    if (op.name_len <= 0) {
        return false;
    }
    ARRAY_PUSH(config->macros, op);

    return true;
}

static bool
parse_undef_arg(char *arg, ScanConfig *config) {
    int32 len = strlen32(arg);
    if (len <= 0) {
        return false;
    }
    ARRAY_PUSH(config->macros, ((MacroOp){
        .name = arg,
        .name_len = len,
        .define = false,
    }));
    return true;
}

static bool
parse_compiler_profile(char *value, ScanConfig *config) {
    if (strequal(value, "gcc") || strequal(value, "clang")) {
        config->compiler = value;
        config->has_include_level = true;
        config->has_include_builtin = true;
        return true;
    }
    if (strequal(value, "tcc")) {
        config->compiler = value;
        config->has_include_level = false;
        config->has_include_builtin = false;
        return true;
    }
    if (strequal(value, "msvc")) {
        config->compiler = value;
        config->has_include_level = false;
        config->has_include_builtin = true;
        return true;
    }
    return false;
}

static bool
parse_os_profile(char *value, ScanConfig *config) {
    if (strequal(value, "linux") || strequal(value, "macos")
        || strequal(value, "windows") || strequal(value, "freebsd")
        || strequal(value, "netbsd") || strequal(value, "openbsd")
        || strequal(value, "cygwin") || strequal(value, "wasm")) {
        config->os = value;
        return true;
    }
    return false;
}

static bool
option_match_value(int argc, char **argv, int *index, char *prefix,
                   char **out_value) {
    char *arg = argv[*index];
    int32 plen = strlen32(prefix);

    if (strequal(arg, prefix)) {
        if (*index + 1 >= argc) {
            return false;
        }
        *index += 1;
        *out_value = argv[*index];
        return true;
    }
    if ((strlen32(arg) > plen) && (memcmp64(arg, prefix, plen) == 0)) {
        *out_value = arg + plen;
        return true;
    }

    return false;
}

static bool
is_unrepresentable_option(char *arg, bool *takes_value) {
    *takes_value = false;

    if (strequal(arg, "-imacros") || strequal(arg, "-idirafter")
        || strequal(arg, "-iprefix") || strequal(arg, "-iwithprefix")
        || strequal(arg, "-iwithprefixbefore") || strequal(arg, "-isysroot")) {
        *takes_value = true;
        return true;
    }
    if (strequal(arg, "-nostdinc") || strequal(arg, "-nostdinc++")) {
        return true;
    }
    if ((strlen32(arg) > 10) && (memcmp64(arg, "--sysroot=", 10) == 0)) {
        return true;
    }

    return false;
}

static bool
file_has_define_marker(char *path, char *macro_name, int32 macro_len,
                       bool *out_has_marker) {
    struct stat info;
    FILE *file;
    char *text;
    int64 read_count;
    bool failed;
    Tokenization tokens;
    CPreprocessorAnalysis analysis;
    bool found = false;

    if (stat(path, &info) < 0) {
        error("%s: %s\n", path, strerror(errno));
        return false;
    }
    if (!S_ISREG(info.st_mode)) {
        error("%s: %s\n", path, strerror(EINVAL));
        return false;
    }
    if (info.st_size >= INT32_MAX) {
        error("%s: file too large\n", path);
        return false;
    }
    if ((file = fopen(path, "rb")) == NULL) {
        error("%s: %s\n", path, strerror(errno));
        return false;
    }

    text = xmalloc((int32)info.st_size + 1, false);
    read_count = info.st_size > 0
                 ? fread64(text, 1, (int64)info.st_size, file) : 0;
    failed = (ferror(file) != 0) || (read_count != (int64)info.st_size);
    if ((fclose(file) != 0) || failed) {
        error("%s: %s\n", path, strerror(EIO));
        free(text);
        return false;
    }
    text[info.st_size] = '\0';

    tokens = tokenize(text, (int32)info.st_size);
    (void)c_preprocessor_analysis_init(&analysis, &tokens);
    for (int32 i = 0; i < ARRAY_LEN(analysis.directives); i += 1) {
        CPreprocessorDirective *d = &analysis.directives[i];
        CPreprocessorDefine def;
        Token name;
        Token val;

        if (d->kind != C_PREPROCESSOR_DIRECTIVE_DEFINE) {
            continue;
        }
        if (!c_preprocessor_define_info(&tokens, d, &def)
            || def.function_like) {
            continue;
        }
        name = tokens.tokens[def.name_token];
        if ((name.len != macro_len)
            || (memcmp64(name.text, macro_name, macro_len) != 0)) {
            continue;
        }
        if (def.replacement.end == def.replacement.first + 1) {
            val = tokens.tokens[def.replacement.first];
            if (TOKEN_IS(val, "1")) {
                found = true;
                break;
            }
        }
    }
    c_preprocessor_analysis_free(&analysis);
    free_tokenization(&tokens);
    free(text);
    *out_has_marker = found;
    return true;
}

static int
run_select_sources_command(ScanConfig *config) {
    for (int32 i = 0; i < ARRAY_LEN(config->sources); i += 1) {
        char *path = config->sources[i];
        bool has_marker = false;

        if (!file_has_define_marker(path,
                                    config->exclude_define,
                                    config->exclude_define_len,
                                    &has_marker)) {
            return 2;
        }
        if (!has_marker) {
            puts(path);
        }
    }
    return 0;
}

static int
run_discover_command(ScanConfig *config) {
    Scanner scanner = {.config = config};

    if (config->incomplete) {
        error2("cdepends: incomplete scan: %s\n",
               config->incomplete_reason.data);
        return 2;
    }
    for (int32 i = 0; i < ARRAY_LEN(config->sources); i += 1) {
        if (!scanner_scan_source(&scanner, config->sources[i])) {
            scanner_free(&scanner);
            return 2;
        }
    }
    for (int32 i = 0; i < ARRAY_LEN(scanner.discovered); i += 1) {
        fputs(scanner.discovered[i].includer, stdout);
        fputc('\t', stdout);
        fputs(scanner.discovered[i].operand, stdout);
        fputc('\n', stdout);
    }
    scanner_free(&scanner);
    return 0;
}

static int
run_list_command(ScanConfig *config, bool nul_delim) {
    Scanner scanner = {.config = config};
    char **extra_deps = NULL;

    if (config->incomplete) {
        error2("cdepends: incomplete scan: %s\n",
               config->incomplete_reason.data);
        return 2;
    }
    for (int32 i = 0; i < ARRAY_LEN(config->sources); i += 1) {
        if (!scanner_scan_source(&scanner, config->sources[i])) {
            scanner_free(&scanner);
            return 2;
        }
    }
    for (int32 i = 0; i < ARRAY_LEN(config->deps); i += 1) {
        char *dep = config->deps[i];
        char *canonical;
        struct stat info;

        if ((stat(dep, &info) < 0) || !S_ISREG(info.st_mode)) {
            error("%s: %s\n", dep, strerror(errno ? errno : EINVAL));
            scanner_free(&scanner);
            ARRAY_FREE(extra_deps);
            return 2;
        }
        canonical = canonicalize_existing_path(dep);
        ParsedFile *seen = file_table_find(scanner.recorded,
                                           scanner.recorded_slots,
                                           scanner.recorded_cap, canonical);
        if (seen == NULL) {
            bool dup = false;
            for (int32 j = 0; j < ARRAY_LEN(extra_deps); j += 1) {
                char *other = canonicalize_existing_path(extra_deps[j]);
                if (strequal(other, canonical)) {
                    dup = true;
                }
                free(other);
                if (dup) {
                    break;
                }
            }
            if (!dup) {
                ARRAY_PUSH(extra_deps, dep);
            }
        }
        free(canonical);
    }
    for (int32 i = 0; i < ARRAY_LEN(scanner.recorded); i += 1) {
        fputs(scanner.recorded[i]->path, stdout);
        fputc(nul_delim ? '\0' : '\n', stdout);
    }
    for (int32 i = 0; i < ARRAY_LEN(extra_deps); i += 1) {
        fputs(extra_deps[i], stdout);
        fputc(nul_delim ? '\0' : '\n', stdout);
    }
    ARRAY_FREE(extra_deps);
    scanner_free(&scanner);
    return 0;
}

int
main(int argc, char **argv) {
    char *target = NULL;
    char *pending = NULL;
    char *state = NULL;
    String state_name = {0};
    String args = {0};
    ScanConfig config = {0};
    Snapshot snapshot = {.version = CDEPENDS_SNAPSHOT_VERSION};
    struct {
        Snapshot snapshot;
        FileStamp output;
    } complete = {0};
    bool mode_record = (argc >= 2) && strequal(argv[1], "record");
    bool mode_list = (argc >= 2) && strequal(argv[1], "list");
    bool mode_discover = (argc >= 2) && strequal(argv[1], "discover");
    bool mode_select = (argc >= 2) && strequal(argv[1], "select-sources");
    bool mode_check = (argc >= 2) && strequal(argv[1], "check");
    bool nul_delim = false;
    char **keys = NULL;

    if ((argc == 2)
        && (strequal(argv[1], "version") || strequal(argv[1], "--version"))) {
        puts("cdepends 1");
        return 0;
    }
    if (!mode_record && !mode_list && !mode_discover && !mode_select
        && !mode_check) {
        goto usage;
    }
    for (int i = 2; i < argc; i += 1) {
        char *option = argv[i];
        char *value = NULL;
        bool takes_value = false;

        if (mode_select) {
            if (strequal(option, "--exclude-define")
                && (config.exclude_define == NULL)) {
                if (i + 1 >= argc) {
                    goto usage;
                }
                config.exclude_define = argv[++i];
                config.exclude_define_len = strlen32(config.exclude_define);
                if (config.exclude_define_len <= 0) {
                    goto usage;
                }
                continue;
            }
            if (strequal(option, "--source")) {
                if (i + 1 >= argc) {
                    goto usage;
                }
                ARRAY_PUSH(config.sources, argv[++i]);
                continue;
            }
            if ((option[0] == '-') && (option[1] != '\0')) {
                goto usage;
            }
            ARRAY_PUSH(config.sources, option);
            continue;
        }
        if (mode_list && strequal(option, "--null")) {
            nul_delim = true;
            continue;
        }
        if (mode_discover && strequal(option, "--match")
            && (config.discover_glob == NULL)) {
            if (i + 1 >= argc) {
                goto usage;
            }
            config.discover_glob = argv[++i];
            config.discover_glob_len = strlen32(config.discover_glob);
            if (config.discover_glob_len <= 0) {
                goto usage;
            }
            continue;
        }
        if (!mode_list && !mode_discover && strequal(option, "--target")
            && (target == NULL)) {
            if (i + 1 >= argc) {
                goto usage;
            }
            target = argv[++i];
            continue;
        }
        if (!mode_list && !mode_discover && strequal(option, "--pending")
            && (pending == NULL)) {
            if (i + 1 >= argc) {
                goto usage;
            }
            pending = argv[++i];
            continue;
        }
        if (!mode_list && !mode_discover && strequal(option, "--state")
            && (state == NULL)) {
            if (i + 1 >= argc) {
                goto usage;
            }
            state = argv[++i];
            continue;
        }
        if (mode_record) {
            goto usage;
        }
        if (mode_check && strequal(option, "--key")) {
            if (i + 1 >= argc) {
                goto usage;
            }
            ARRAY_PUSH(keys, argv[++i]);
            continue;
        }
        if (strequal(option, "--source")) {
            if (i + 1 >= argc) {
                goto usage;
            }
            ARRAY_PUSH(config.sources, argv[++i]);
            continue;
        }
        if (strequal(option, "--dep")) {
            if (i + 1 >= argc) {
                goto usage;
            }
            ARRAY_PUSH(config.deps, argv[++i]);
            continue;
        }
        if (strequal(option, "--compiler")) {
            if ((i + 1 >= argc)
                || !parse_compiler_profile(argv[++i], &config)) {
                goto usage;
            }
            continue;
        }
        if (strequal(option, "--os")) {
            if ((i + 1 >= argc) || !parse_os_profile(argv[++i], &config)) {
                goto usage;
            }
            continue;
        }
        if (option_match_value(argc, argv, &i, "-I", &value)
            || option_match_value(argc, argv, &i, "/I", &value)) {
            ARRAY_PUSH(config.include_dirs, value);
            continue;
        }
        if (option_match_value(argc, argv, &i, "-iquote", &value)) {
            ARRAY_PUSH(config.quote_dirs, value);
            continue;
        }
        if (option_match_value(argc, argv, &i, "-isystem", &value)) {
            ARRAY_PUSH(config.system_dirs, value);
            continue;
        }
        if (option_match_value(argc, argv, &i, "-D", &value)
            || option_match_value(argc, argv, &i, "/D", &value)) {
            if (!parse_define_arg(value, &config)) {
                goto usage;
            }
            continue;
        }
        if (option_match_value(argc, argv, &i, "-U", &value)
            || option_match_value(argc, argv, &i, "/U", &value)) {
            if (!parse_undef_arg(value, &config)) {
                goto usage;
            }
            continue;
        }
        if (option_match_value(argc, argv, &i, "-include", &value)
            || option_match_value(argc, argv, &i, "/FI", &value)) {
            ARRAY_PUSH(config.forced_includes, value);
            continue;
        }
        if (is_unrepresentable_option(option, &takes_value)) {
            if (takes_value && (i + 1 >= argc)) {
                goto usage;
            }
            config.incomplete = true;
            if (config.incomplete_reason.len == 0) {
                str_printf(&config.incomplete_reason,
                           "unsupported frontend option %s", option);
            }
            if (takes_value) {
                i += 1;
            }
            continue;
        }
        goto usage;
    }

    if (mode_select) {
        int rc;
        if (config.exclude_define == NULL) {
            goto usage;
        }
        rc = run_select_sources_command(&config);
        scan_config_free(&config);
        ARRAY_FREE(keys);
        return rc;
    }
    if (mode_list) {
        int rc = run_list_command(&config, nul_delim);
        scan_config_free(&config);
        ARRAY_FREE(keys);
        return rc;
    }
    if (mode_discover) {
        int rc;
        if (config.discover_glob == NULL) {
            goto usage;
        }
        rc = run_discover_command(&config);
        scan_config_free(&config);
        ARRAY_FREE(keys);
        return rc;
    }

    if ((target == NULL) || (*target == '\0') || (pending == NULL)
        || (*pending == '\0') || (state && (*state == '\0'))) {
        goto usage;
    }
    if (state == NULL) {
        str_printf(&state_name, "%s.cdepends", target);
        state = state_name.data;
    }
    if (same_path(target, pending) || same_path(target, state)
        || same_path(pending, state)) {
        goto usage;
    }
    char cwd[PATH_MAX];
    if (!cbase_getcwd(cwd, SIZEOF(cwd))) {
        error("Cannot resolve working directory: %s\n", strerror(errno));
        scan_config_free(&config);
        ARRAY_FREE(keys);
        str_free(&state_name);
        return 2;
    }
    append_argument(&args, cwd);
    append_argument(&args, target);
    append_argument(&args, state);
    snapshot.destination = rapidhash(args.data, args.len);

    if (mode_check) {
        Scanner scanner = {.config = &config};
        bool scan_incomplete = config.incomplete;

        if (config.compiler != NULL) {
            append_argument(&args, "--compiler");
            append_argument(&args, config.compiler);
        }
        if (config.os != NULL) {
            append_argument(&args, "--os");
            append_argument(&args, config.os);
        }
        for (int32 i = 0; i < ARRAY_LEN(config.include_dirs); i += 1) {
            append_argument(&args, "-I");
            append_argument(&args, config.include_dirs[i]);
        }
        for (int32 i = 0; i < ARRAY_LEN(config.quote_dirs); i += 1) {
            append_argument(&args, "-iquote");
            append_argument(&args, config.quote_dirs[i]);
        }
        for (int32 i = 0; i < ARRAY_LEN(config.system_dirs); i += 1) {
            append_argument(&args, "-isystem");
            append_argument(&args, config.system_dirs[i]);
        }
        for (int32 i = 0; i < ARRAY_LEN(config.macros); i += 1) {
            MacroOp op = config.macros[i];
            append_argument(&args, op.define ? "-D" : "-U");
            str_append(&args, (char *)&op.name_len, SIZEOF(op.name_len));
            str_append(&args, op.name, op.name_len);
            if (op.define) {
                str_append(&args, (char *)&op.value_len, SIZEOF(op.value_len));
                if (op.value_len > 0) {
                    str_append(&args, op.value, op.value_len);
                }
            }
        }
        for (int32 i = 0; i < ARRAY_LEN(config.forced_includes); i += 1) {
            append_argument(&args, "-include");
            append_argument(&args, config.forced_includes[i]);
        }
        for (int32 i = 0; i < ARRAY_LEN(keys); i += 1) {
            append_argument(&args, "--key");
            append_argument(&args, keys[i]);
        }
        if (scan_incomplete) {
            error2("cdepends: incomplete scan: %s\n",
                   config.incomplete_reason.data);
        } else {
            for (int32 i = 0; i < ARRAY_LEN(config.sources); i += 1) {
                char *src = config.sources[i];
                if (same_path(src, state) || same_path(src, pending)
                    || same_path(src, target)) {
                    scanner_free(&scanner);
                    goto usage;
                }
                append_argument(&args, "--source");
                append_argument(&args, src);
                if (!scanner_scan_source(&scanner, src)) {
                    if (scanner.error_occurred) {
                        scanner_free(&scanner);
                        scan_config_free(&config);
                        ARRAY_FREE(keys);
                        str_free(&state_name);
                        str_free(&args);
                        return 2;
                    }
                    scan_incomplete = true;
                    break;
                }
            }
        }
        if (!scan_incomplete) {
            append_argument(&args, "--trace");
            str_append(&args, (char *)&scanner.lookup_trace.len,
                       SIZEOF(scanner.lookup_trace.len));
            str_append(&args, scanner.lookup_trace.data,
                       scanner.lookup_trace.len);
            for (int32 i = 0; i < ARRAY_LEN(scanner.recorded); i += 1) {
                ParsedFile *entry = scanner.recorded[i];
                if (same_path(entry->path, state)
                    || same_path(entry->path, pending)
                    || same_path(entry->path, target)) {
                    scanner_free(&scanner);
                    goto usage;
                }
                append_argument(&args, entry->canonical);
                str_append(&args, (char *)&entry->stamp, SIZEOF(entry->stamp));
            }
        }
        scanner_free(&scanner);

        for (int32 i = 0; i < ARRAY_LEN(config.deps); i += 1) {
            char *dep = config.deps[i];
            FileStamp stamp = {0};
            int status;

            append_argument(&args, "--dep");
            append_argument(&args, dep);
            if (same_path(dep, state) || same_path(dep, pending)
                || same_path(dep, target)) {
                goto usage;
            }
            if ((status = file_stamp(dep, &stamp)) < 0) {
                error("%s: %s\n", dep, strerror(-status));
                scan_config_free(&config);
                ARRAY_FREE(keys);
                str_free(&state_name);
                str_free(&args);
                return 2;
            }
            str_append(&args, (char *)&stamp, SIZEOF(stamp));
        }
        if (scan_incomplete) {
            snapshot.flags |= CDEPENDS_FLAG_INCOMPLETE;
        }
    }

    snapshot.inputs = rapidhash(args.data, args.len);
    snapshot.checksum = rapidhash(&snapshot, offsetof(Snapshot, checksum));
    complete.snapshot = snapshot;

    int status = file_stamp(target, &complete.output);
    bool missing = status == -ENOENT;
    if ((status < 0) && (mode_record || !missing)) {
        error("%s: %s\n", target, strerror(-status));
        scan_config_free(&config);
        ARRAY_FREE(keys);
        str_free(&state_name);
        str_free(&args);
        return 2;
    }

    char *path = mode_record ? pending : state;
    FILE *file = fopen(path, "rb");
    bool matches = false;
    if (file) {
        char bytes[SIZEOF(complete) + 1];
        int64 size = fread64(bytes, 1, SIZEOF(bytes), file);
        bool failed = ferror(file) != 0;
        if ((fclose(file) != 0) || failed) {
            error("Cannot read %s\n", path);
            scan_config_free(&config);
            ARRAY_FREE(keys);
            str_free(&state_name);
            str_free(&args);
            return 2;
        }
        if (mode_record && (size == SIZEOF(snapshot))) {
            memcpy64(&snapshot, bytes, SIZEOF(snapshot));
            matches = (snapshot.version == complete.snapshot.version)
                      && (snapshot.destination == complete.snapshot.destination)
                      && (snapshot.checksum
                          == rapidhash(&snapshot,
                                       offsetof(Snapshot, checksum)));
            complete.snapshot = snapshot;
        } else if (!mode_record && !missing && (size == SIZEOF(complete))
                   && ((snapshot.flags & CDEPENDS_FLAG_INCOMPLETE) == 0)) {
            matches = memcmp64(bytes, &complete, SIZEOF(complete)) == 0;
        }
    } else if ((errno != ENOENT) || mode_record) {
        error("%s: %s\n", path, strerror(errno));
        scan_config_free(&config);
        ARRAY_FREE(keys);
        str_free(&state_name);
        str_free(&args);
        return 2;
    }

    if (mode_record) {
        if (!matches) {
            error("Invalid pending snapshot: %s\n", pending);
            scan_config_free(&config);
            ARRAY_FREE(keys);
            str_free(&state_name);
            str_free(&args);
            return 2;
        }
        if (complete.snapshot.flags & CDEPENDS_FLAG_INCOMPLETE) {
            status = 0;
            if ((cbase_unlink(state) != 0) && (errno != ENOENT)) {
                status = -errno;
            }
            if ((status == 0) && (cbase_unlink(pending) != 0)) {
                status = -errno;
            }
        } else {
            status = publish(state, &complete, SIZEOF(complete));
            if ((status == 0) && (cbase_unlink(pending) != 0)) {
                status = -errno;
            }
        }
    } else if (!matches) {
        status = publish(pending, &snapshot, SIZEOF(snapshot));
        if ((status == 0) && (cbase_unlink(state) != 0) && (errno != ENOENT)) {
            status = -errno;
        }
    }
    if (status < 0) {
        error("Cannot update cdepends snapshot: %s\n", strerror(-status));
        scan_config_free(&config);
        ARRAY_FREE(keys);
        str_free(&state_name);
        str_free(&args);
        return 2;
    }
    if (!mode_record) {
        puts(matches ? "current" : "stale");
    }
    scan_config_free(&config);
    ARRAY_FREE(keys);
    str_free(&state_name);
    str_free(&args);
    return 0;

usage:
    scan_config_free(&config);
    ARRAY_FREE(keys);
    str_free(&state_name);
    str_free(&args);
    error("usage:\n"
          "  cdepends list [scan options] [--null] [--source FILE]... "
          "[--dep FILE]...\n"
          "  cdepends check --target OUT --pending FILE [--state FILE] "
          "[scan options]\n"
          "                 [--source FILE]... [--dep FILE]... "
          "[--key VALUE]...\n"
          "  cdepends record --target OUT --pending FILE [--state FILE]\n");
    return 2;
}
