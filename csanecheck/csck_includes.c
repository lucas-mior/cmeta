// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSANECHECK_INCLUDES_C)
#define CSANECHECK_INCLUDES_C

#include "cbase.h"
#include "csck.h"
#if OS_UNIX
#include <unistd.h>

#define CSANE_SCAN_MAGIC UINT64_C(0x4353414e53434131)

typedef struct CsaneScanCacheHeader {
    uint64 magic;
    uint64 exe_fingerprint;
    uint64 source_size;
    uint64 source_mtime;
    uint64 source_ctime;
    uint32 include_count;
    uint32 include_bytes;
    uint32 name_count;
    uint32 name_bytes;
    uint8 base_uncertain;
    uint8 base_unresolved_source;
    uint8 pad[6];
} CsaneScanCacheHeader;

typedef struct CsaneScanReq {
    int32 offset;
    int32 len;
    uint8 flags;
} CsaneScanReq;

static void
csane_scan_cache_path(CsaneIncludeNode *node, char *out, int32 out_len) {
    uint64 hash = UINT64_C(14695981039346656037);

    hash = csane_cache_hash(hash, (char *)&node->device, SIZEOF(node->device));
    hash = csane_cache_hash(hash, (char *)&node->inode, SIZEOF(node->inode));
    fmt_snprintf(out, out_len, ".cache/csanecheck/%016llx.scan", hash);
    return;
}
#endif

/* The pathname remains usable for reading; device/inode tracks physical
 * identity even when different include spellings name the same file. */
int32
csane_include_graph_find(CsaneIncludeGraph *graph, char *path) {
    struct stat st;
    bool valid;

    if (graph == NULL || path == NULL) {
        return -1;
    }

    valid = stat(path, &st) == 0;
    for (int32 i = 0; i < ARRAY_LEN(graph->nodes); i += 1) {
        CsaneIncludeNode *node = &graph->nodes[i];

        if (valid && node->identity_valid
            && node->device == (uint64)st.st_dev
            && node->inode == (uint64)st.st_ino) {
            return i;
        }
        if (!valid && STREQUAL(node->path, node->path_len,
                               path, strlen32(path))) {
            return i;
        }
    }
    return -1;
}

static int32
csane_include_graph_add(CsaneIncludeGraph *graph, char *path) {
    struct stat st;
    CsaneIncludeNode node = {0};
    int32 index = csane_include_graph_find(graph, path);

    if (index >= 0) {
        return index;
    }

    node.path_len = strlen32(path);
    node.path = malloc2(node.path_len + 1);
    memcpy64(node.path, path, node.path_len + 1);
    if (stat(path, &st) == 0) {
        node.identity_valid = true;
        node.device = (uint64)st.st_dev;
        node.inode = (uint64)st.st_ino;
#if OS_UNIX
        if (S_ISREG(st.st_mode)) {
            node.signature_valid = true;
            node.source_size = (uint64)st.st_size;
            node.source_mtime = (uint64)st.st_mtim.tv_sec*UINT64_C(1000000000)
                                + (uint64)st.st_mtim.tv_nsec;
            node.source_ctime = (uint64)st.st_ctim.tv_sec*UINT64_C(1000000000)
                                + (uint64)st.st_ctim.tv_nsec;
        }
#endif
    } else {
        node.uncertain = true;
    }
    index = ARRAY_LEN(graph->nodes);
    ARRAY_PUSH(graph->nodes, node);
    return index;
}

static void
csane_include_resolve_quoted(CsaneIncludeGraph *graph, int32 index,
                             char *name, int32 name_len,
                             bool conditional, bool c_include) {
    CsaneIncludeEdge edge = {
        .target = -1,
        .conditional = conditional,
    };
    char *including = graph->nodes[index].path;
    int32 base_len = 0;
    char *path;
    struct stat st;

    if (name_len > 0 && name[0] != '/') {
        for (int32 j = 0; including[j] != '\0'; j += 1) {
            if (including[j] == '/') {
                base_len = j + 1;
            }
        }
    }
    path = malloc2((int64)base_len + name_len + 1);
    if (base_len > 0) {
        memcpy64(path, including, base_len);
    }
    memcpy64(path + base_len, name, name_len);
    path[base_len + name_len] = '\0';
    if (stat(path, &st) != 0) {
        graph->nodes[index].uncertain = true;
        if (c_include) {
            graph->nodes[index].unresolved_source = true;
            edge.unresolved = true;
            ARRAY_PUSH(graph->nodes[index].edges, edge);
        }
    } else {
        edge.target = csane_include_graph_add(graph, path);
        ARRAY_PUSH(graph->nodes[index].edges, edge);
    }
    free2(path, opt_strlen32(path) + 1);
    return;
}

/* References can also be physically written in an included header.
 * Retain original source text to compare names without hash collisions. */
static void
csane_include_names_collect(CsaneIncludeNode *node, Tokenization *tokens) {
    for (int32 i = 0; i < ARRAY_LEN(tokens->tokens); i += 1) {
        Token *token = &tokens->tokens[i];
        CsaneIncludeName reference;
        int32 previous;

        if (token->kind != TOKEN_IDENT) {
            continue;
        }
        previous = tokenization_previous_significant(tokens, i);
        if (previous >= 0
            && (TOKEN_IS(&tokens->tokens[previous], ".")
                || TOKEN_IS(&tokens->tokens[previous], "->")
                || TOKEN_IS(&tokens->tokens[previous], "struct")
                || TOKEN_IS(&tokens->tokens[previous], "union")
                || TOKEN_IS(&tokens->tokens[previous], "enum")
                || TOKEN_IS(&tokens->tokens[previous], "goto"))) {
            continue;
        }
        reference.offset = token->offset;
        reference.len = token->len;
        ARRAY_PUSH(node->names, reference);
    }
    return;
}

/* XEnum constants are the first arguments of the XX() entries. */
static void
csane_declared_xenum(Tokenization *tokens, TokenRange fields,
                     CsaneIncludeName **names) {
    for (int32 i = fields.first; i < fields.end; i += 1) {
        int32 open;
        int32 constant;
        CsaneIncludeName name;

        if (!TOKEN_IS(&tokens->tokens[i], "XX")) {
            continue;
        }
        open = tokenization_next_significant(tokens, i);
        if (open >= fields.end || !TOKEN_IS(&tokens->tokens[open], "(")) {
            continue;
        }
        constant = open + 1;
        if (constant >= fields.end
            || tokens->tokens[constant].kind != TOKEN_IDENT) {
            continue;
        }
        name.offset = tokens->tokens[open].offset;
        name.len = tokens->tokens[constant].len + 1;
        ARRAY_PUSH(*names, name);
    }
    return;
}

/* Whether the name is in the declarator (*name)(...). A call through a
 * function pointer looks the same, and the name is a pointer there too. */
static bool
csane_declares_function_pointer(Tokenization *tokens, int32 open, int32 name) {
    int32 count = ARRAY_LEN(tokens->tokens);
    int32 close = tokenization_next_significant(tokens, name);
    int32 params;

    if (!TOKEN_IS(&tokens->tokens[open], "(") || close >= count
        || !TOKEN_IS(&tokens->tokens[close], ")")) {
        return false;
    }

    params = tokenization_next_significant(tokens, close);
    return params < count && TOKEN_IS(&tokens->tokens[params], "(");
}

/* What a declaration says about a name, kept as the source text that starts
 * at the character before the name so that it never equals a plain name:
 *   "*name" pointer or (*name)() function pointer,
 *   " name" enum object (or function),
 *   "(NAME" constant of a non-bitflags XEnum, " NAME" numeric macro. */
void
csane_declared_names(Tokenization *tokens, CPreprocAnalysis *pp,
                     CsaneIncludeName **names) {
    CPreprocDefine fields = {0};
    bool has_fields = false;
    bool bitflags = true;

    for (int32 i = 0; i < ARRAY_LEN(tokens->tokens); i += 1) {
        Token *token = &tokens->tokens[i];
        int32 previous;
        int32 type;
        CsaneIncludeName name;

        if (token->kind != TOKEN_IDENT) {
            continue;
        }
        previous = tokenization_previous_significant(tokens, i);
        if (previous < 0) {
            continue;
        }
        type = tokenization_previous_significant(tokens, previous);
        if (TOKEN_IS(&tokens->tokens[previous], "*")) {
            while (type >= 0 && TOKEN_IS(&tokens->tokens[type], "*")) {
                type = tokenization_previous_significant(tokens, type);
            }
            if (type < 0
                || (!csane_type_name(&tokens->tokens[type])
                    && !csane_declares_function_pointer(tokens, type, i))) {
                continue;
            }
            name.offset = tokens->tokens[previous].offset;
        } else if (tokens->tokens[previous].kind == TOKEN_IDENT && type >= 0
                   && TOKEN_IS(&tokens->tokens[type], "enum")) {
            name.offset = token->offset - 1;
        } else {
            continue;
        }
        name.len = token->offset + token->len - name.offset;
        ARRAY_PUSH(*names, name);
    }

    for (int32 i = 0; i < ARRAY_LEN(pp->directives); i += 1) {
        CPreprocDirective *directive = &pp->directives[i];
        CPreprocDefine define;
        Token *name_token;
        int32 value;

        if (directive->kind == C_PREPROC_DIRECTIVE_INCLUDE) {
            value = tokenization_next_significant(tokens,
                                                  directive->keyword_token);
            if (value >= directive->tokens.end
                || !ENDS_WITH(tokens->tokens[value].text,
                              tokens->tokens[value].len, "xenums.c\"")) {
                continue;
            }
            if (has_fields && !bitflags) {
                csane_declared_xenum(tokens, fields.replacement, names);
            }
            has_fields = false;
            bitflags = true;
            continue;
        }
        if (directive->kind != C_PREPROC_DIRECTIVE_DEFINE
            || !c_preprocessor_define_info(tokens, directive, &define)
            || define.function_like) {
            continue;
        }

        name_token = &tokens->tokens[define.name_token];
        if (token_range_is_empty(tokens, define.replacement)) {
            continue;
        }
        value = token_range_first_significant(tokens, define.replacement);
        if (TOKEN_IS(name_token, "ENUM_BITFLAGS")) {
            bitflags = !TOKEN_IS(&tokens->tokens[value], "0");
        } else if (TOKEN_IS(name_token, "ENUM_FIELDS")) {
            has_fields = true;
            fields = define;
            /* The fields may be listed by another macro of this file. */
            for (int32 j = 0; j < i; j += 1) {
                CPreprocDefine list;

                if (c_preprocessor_define_info(tokens, &pp->directives[j],
                                               &list)
                    && token_is_ptr_len(&tokens->tokens[list.name_token],
                                        tokens->tokens[value].text,
                                        tokens->tokens[value].len)) {
                    fields = list;
                }
            }
        } else {
            CsaneIncludeName name = {
                .offset = name_token->offset - 1,
                .len = name_token->len + 1,
            };

            while (value < define.replacement.end
                   && (TOKEN_IS(&tokens->tokens[value], "(")
                       || TOKEN_IS(&tokens->tokens[value], "-"))) {
                value = tokenization_next_significant(tokens, value);
            }
            if (value < define.replacement.end
                && token_is_number(&tokens->tokens[value])) {
                ARRAY_PUSH(*names, name);
            }
        }
    }
    return;
}

#if OS_UNIX
static bool
csane_include_node_unchanged(CsaneIncludeNode *node) {
    struct stat st;

    return stat(node->path, &st) == 0 && S_ISREG(st.st_mode)
           && node->device == (uint64)st.st_dev
           && node->inode == (uint64)st.st_ino
           && node->source_size == (uint64)st.st_size
           && node->source_mtime
              == (uint64)st.st_mtim.tv_sec*UINT64_C(1000000000)
                 + (uint64)st.st_mtim.tv_nsec
           && node->source_ctime
              == (uint64)st.st_ctim.tv_sec*UINT64_C(1000000000)
                 + (uint64)st.st_ctim.tv_nsec;
}

/* Load and validate the whole name section before the index borrows from it. */
static bool
csane_scan_names_load(CsaneIncludeGraph *graph, CsaneIncludeNode *node) {
    char scan_path[128];
    FILE *file;
    CsaneScanCacheHeader hdr;
    uint32 pos = 0;
    bool ok;

    if (node->scan_name_bytes == 0) {
        return false;
    }

    csane_scan_cache_path(node, scan_path, SIZEOF(scan_path));
    file = fopen(scan_path, "rb");
    if (file == NULL) {
        return false;
    }

    ok = fread(&hdr, SIZEOF(hdr), 1, file) == 1
         && hdr.magic == CSANE_SCAN_MAGIC
         && hdr.exe_fingerprint == graph->scan_exe_fingerprint
         && hdr.source_size == node->source_size
         && hdr.source_mtime == node->source_mtime
         && hdr.source_ctime == node->source_ctime
         && hdr.name_count == node->scan_name_count
         && hdr.name_bytes == node->scan_name_bytes
         && fseek(file, (long)node->scan_name_offset, SEEK_SET) == 0;
    if (ok) {
        node->scan_name_blob = malloc2(node->scan_name_bytes);
        ok = fread(node->scan_name_blob, 1, node->scan_name_bytes, file)
             == node->scan_name_bytes
             && fgetc(file) == EOF;
    }
    fclose(file);
    for (uint32 i = 0; ok && i < node->scan_name_count; i += 1) {
        uint32 nlen;

        if (node->scan_name_bytes - pos < 4) {
            ok = false;
            break;
        }
        memcpy64(&nlen, node->scan_name_blob + pos, 4);
        pos += 4;
        if (nlen == 0 || nlen > node->scan_name_bytes - pos) {
            ok = false;
            break;
        }
        pos += nlen;
    }
    return ok && pos == node->scan_name_bytes;
}

/* A lost or damaged summary must not change findings: recover the names from
 * the source, provided it is still the file the graph was built from. */
static bool
csane_scan_names_recover(CsaneIncludeNode *node) {
    char *source = NULL;
    int32 length = read_entire_file(node->path, &source);
    Tokenization tokens;
    CPreprocAnalysis pp = {0};

    if (length < 0 || source == NULL) {
        return false;
    }
    if ((uint64)length != node->source_size
        || !csane_include_node_unchanged(node)) {
        free2(source, length + 1);
        return false;
    }

    tokens = tokenize(source, length);
    c_preprocessor_analysis_init(&pp, &tokens);
    csane_include_names_collect(node, &tokens);
    csane_declared_names(&tokens, &pp, &node->names);
    c_preprocessor_analysis_free(&pp);
    free_tokenization(&tokens);
    node->source = source;
    node->source_len = length;
    return true;
}
#endif

static void
csane_include_graph_scan(CsaneIncludeGraph *graph, int32 index) {
    char *source = NULL;
    int32 length;
    Tokenization tokens;
    CPreprocAnalysis pp = {0};
    bool valid;
#if OS_UNIX
    CsaneScanReq *reqs = NULL;
    uint32 req_bytes = 0;
    bool base_uncertain = false;
    bool base_unresolved = false;
#endif

    graph->nodes[index].scanned = true;
#if OS_UNIX
    if (graph->scan_cache_enabled && graph->nodes[index].identity_valid
        && graph->nodes[index].signature_valid) {
        char scan_path[128];
        FILE *file;

        csane_scan_cache_path(&graph->nodes[index], scan_path,
                              SIZEOF(scan_path));
        file = fopen(scan_path, "rb");
        if (file != NULL) {
            CsaneScanCacheHeader hdr = {0};
            bool ok = fread(&hdr, SIZEOF(hdr), 1, file) == 1
                      && hdr.magic == CSANE_SCAN_MAGIC
                      && hdr.exe_fingerprint == graph->scan_exe_fingerprint
                      && hdr.source_size == graph->nodes[index].source_size
                      && hdr.source_mtime == graph->nodes[index].source_mtime
                      && hdr.source_ctime == graph->nodes[index].source_ctime
                      && hdr.include_count <= 65536
                      && hdr.include_bytes <= 4*1024*1024
                      && hdr.name_count <= 1048576
                      && hdr.name_bytes <= 16*1024*1024;
            char *buf = NULL;

            if (ok && hdr.include_bytes > 0) {
                buf = malloc2(hdr.include_bytes);
                if (fread(buf, 1, hdr.include_bytes, file)
                    != hdr.include_bytes) {
                    ok = false;
                }
            }
            fclose(file);
            if (ok) {
                uint32 pos = 0;

                for (uint32 i = 0; i < hdr.include_count; i += 1) {
                    uint32 nlen;

                    if (pos + 5 > hdr.include_bytes) {
                        ok = false;
                        break;
                    }
                    memcpy64(&nlen, buf + pos + 1, 4);
                    if (nlen > hdr.include_bytes - (pos + 5)) {
                        ok = false;
                        break;
                    }
                    pos += 5 + nlen;
                }
                if (ok && pos == hdr.include_bytes) {
                    graph->nodes[index].uncertain = hdr.base_uncertain != 0;
                    graph->nodes[index].unresolved_source =
                        hdr.base_unresolved_source != 0;
                    graph->nodes[index].scan_cached = true;
                    graph->nodes[index].scan_name_count = hdr.name_count;
                    graph->nodes[index].scan_name_bytes = hdr.name_bytes;
                    graph->nodes[index].scan_name_offset =
                        (uint32)SIZEOF(hdr) + hdr.include_bytes;
                    pos = 0;
                    for (uint32 i = 0; i < hdr.include_count; i += 1) {
                        uint8 flags = (uint8)buf[pos];
                        uint32 nlen;

                        memcpy64(&nlen, buf + pos + 1, 4);
                        csane_include_resolve_quoted(graph, index,
                                                     buf + pos + 5,
                                                     (int32)nlen,
                                                     (flags & 1),
                                                     (flags & 2));
                        pos += 5 + nlen;
                    }
                    free2(buf, hdr.include_bytes);
                    graph->scan_hits += 1;
                    return;
                }
            }
            free2(buf, hdr.include_bytes);
        }
    }
    graph->scan_misses += 1;
#endif
    length = read_entire_file(graph->nodes[index].path, &source);
    if (length < 0 || source == NULL) {
#if OS_UNIX
        graph->nodes[index].signature_valid = false;
#endif
        graph->nodes[index].uncertain = true;
        graph->nodes[index].unresolved_source = true;
        return;
    }
#if OS_UNIX
    if (!graph->nodes[index].signature_valid
        || (uint64)length != graph->nodes[index].source_size) {
        graph->nodes[index].signature_valid = false;
    }
#endif

    tokens = tokenize(source, length);
    valid = c_preprocessor_analysis_init(&pp, &tokens);
    if (!valid) {
        graph->nodes[index].uncertain = true;
        graph->nodes[index].unresolved_source = true;
#if OS_UNIX
        base_uncertain = true;
        base_unresolved = true;
#endif
    }
    for (int32 i = 0; i < ARRAY_LEN(pp.directives); i += 1) {
        CPreprocDirective *directive = &pp.directives[i];
        Token *argument;
        int32 token_idx;
        bool conditional;
        bool quoted;
        bool c_include;
        int32 name_len;

        if (directive->kind != C_PREPROC_DIRECTIVE_INCLUDE) {
            continue;
        }
        token_idx = tokenization_next_significant(&tokens,
                                                  directive->keyword_token);
        if (token_idx < 0 || token_idx >= directive->tokens.end) {
            graph->nodes[index].uncertain = true;
#if OS_UNIX
            base_uncertain = true;
#endif
            continue;
        }
        argument = &tokens.tokens[token_idx];
        conditional = pp.token_branches[directive->hash_token] >= 0;
        quoted = argument->kind == TOKEN_LITERAL && argument->len >= 3
                 && argument->text[0] == '"'
                 && argument->text[argument->len - 1] == '"';
        /* Angle-bracket includes use compiler include paths that the
         * checker does not know; macros may expand to a .c source. */
        if (!quoted) {
            if (!TOKEN_IS(argument, "<")) {
                graph->nodes[index].uncertain = true;
                graph->nodes[index].unresolved_source = true;
#if OS_UNIX
                base_uncertain = true;
                base_unresolved = true;
#endif
            } else {
                bool closed = false;
                int32 start = argument->offset + 1;

                for (int32 j = token_idx + 1;
                     j < directive->tokens.end; j += 1) {
                    Token *part = &tokens.tokens[j];
                    int32 angle_len;

                    if (!TOKEN_IS(part, ">")) {
                        continue;
                    }
                    closed = true;
                    angle_len = part->offset - start;
                    if (angle_len >= 2
                        && tokens.text[start + angle_len - 2] == '.'
                        && tokens.text[start + angle_len - 1] == 'c') {
                        graph->nodes[index].uncertain = true;
                        graph->nodes[index].unresolved_source = true;
#if OS_UNIX
                        base_uncertain = true;
                        base_unresolved = true;
#endif
                    }
                    break;
                }
                if (!closed) {
                    graph->nodes[index].uncertain = true;
#if OS_UNIX
                    base_uncertain = true;
#endif
                }
            }
            continue;
        }
        name_len = argument->len - 2;
        c_include = name_len >= 2
                    && argument->text[argument->len - 3] == '.'
                    && argument->text[argument->len - 2] == 'c';
#if OS_UNIX
        if (graph->scan_cache_enabled) {
            CsaneScanReq req = {
                .offset = argument->offset + 1,
                .len = name_len,
                .flags = (uint8)((conditional ? 1 : 0) | (c_include ? 2 : 0)),
            };

            ARRAY_PUSH(reqs, req);
            req_bytes += 5 + (uint32)name_len;
        }
#endif
        /* Traverse headers too: a header may itself include a .c file. */
        csane_include_resolve_quoted(graph, index, argument->text + 1,
                                     name_len, conditional, c_include);
    }
    csane_include_names_collect(&graph->nodes[index], &tokens);
    csane_declared_names(&tokens, &pp, &graph->nodes[index].names);
    graph->nodes[index].source = source;
    graph->nodes[index].source_len = length;
#if OS_UNIX
    if (graph->scan_cache_enabled && graph->nodes[index].identity_valid
        && graph->nodes[index].signature_valid) {
        CsaneIncludeNode *node = &graph->nodes[index];
        bool stable = csane_include_node_unchanged(node);

        if (stable && req_bytes <= 4*1024*1024) {
            int32 cap = 256;
            int32 used = 0;
            CsaneIncludeName *dedup;
            uint64 *hashes;
            CsaneIncludeName *unique = NULL;
            uint32 name_bytes = 0;
            char scan_path[128];
            char tmp_path[160];
            FILE *file;

            dedup = malloc2(cap*SIZEOF(*dedup));
            hashes = malloc2(cap*SIZEOF(*hashes));
            memset64(dedup, 0, cap*SIZEOF(*dedup));
            for (int32 i = 0; i < ARRAY_LEN(node->names); i += 1) {
                CsaneIncludeName ref = node->names[i];
                uint64 h = rapidhash(source + ref.offset, ref.len);
                uint32 mask;
                uint32 slot;

                if (used*2 >= cap) {
                    int32 new_cap = cap*2;
                    CsaneIncludeName *nd = malloc2(new_cap*SIZEOF(*nd));
                    uint64 *nh = malloc2(new_cap*SIZEOF(*nh));
                    uint32 nmask = (uint32)(new_cap - 1);

                    memset64(nd, 0, new_cap*SIZEOF(*nd));
                    for (int32 k = 0; k < cap; k += 1) {
                        uint32 p;

                        if (dedup[k].len == 0) {
                            continue;
                        }
                        p = (uint32)hashes[k] & nmask;
                        while (nd[p].len != 0) {
                            p = (p + 1) & nmask;
                        }
                        nd[p] = dedup[k];
                        nh[p] = hashes[k];
                    }
                    free2(dedup, cap*SIZEOF(*dedup));
                    free2(hashes, cap*SIZEOF(*hashes));
                    dedup = nd;
                    hashes = nh;
                    cap = new_cap;
                }
                mask = (uint32)(cap - 1);
                slot = (uint32)h & mask;
                for (;;) {
                    if (dedup[slot].len == 0) {
                        dedup[slot] = ref;
                        hashes[slot] = h;
                        used += 1;
                        ARRAY_PUSH(unique, ref);
                        name_bytes += 4 + (uint32)ref.len;
                        break;
                    }
                    if (hashes[slot] == h && dedup[slot].len == ref.len
                        && !memcmp64(source + dedup[slot].offset,
                                     source + ref.offset, ref.len)) {
                        break;
                    }
                    slot = (slot + 1) & mask;
                }
            }
            free2(dedup, cap*SIZEOF(*dedup));
            free2(hashes, cap*SIZEOF(*hashes));
            csane_scan_cache_path(node, scan_path, SIZEOF(scan_path));
            SNPRINTF(tmp_path, "%s.%d.tmp", scan_path, getpid());
            file = name_bytes <= 16*1024*1024 ? fopen(tmp_path, "wb") : NULL;
            if (file != NULL) {
                CsaneScanCacheHeader hdr = {
                    .magic = CSANE_SCAN_MAGIC,
                    .exe_fingerprint = graph->scan_exe_fingerprint,
                    .source_size = node->source_size,
                    .source_mtime = node->source_mtime,
                    .source_ctime = node->source_ctime,
                    .include_count = (uint32)ARRAY_LEN(reqs),
                    .include_bytes = req_bytes,
                    .name_count = (uint32)ARRAY_LEN(unique),
                    .name_bytes = name_bytes,
                    .base_uncertain = (uint8)(base_uncertain ? 1 : 0),
                    .base_unresolved_source = (uint8)(base_unresolved ? 1 : 0),
                };
                bool good = fwrite(&hdr, SIZEOF(hdr), 1, file) == 1;

                for (int32 i = 0; good && i < ARRAY_LEN(reqs); i += 1) {
                    uint32 nlen = (uint32)reqs[i].len;

                    good = fwrite(&reqs[i].flags, 1, 1, file) == 1
                           && fwrite(&nlen, 4, 1, file) == 1
                           && fwrite(source + reqs[i].offset, 1, nlen, file)
                              == nlen;
                }
                for (int32 i = 0; good && i < ARRAY_LEN(unique); i += 1) {
                    uint32 nlen = (uint32)unique[i].len;

                    good = fwrite(&nlen, 4, 1, file) == 1
                           && fwrite(source + unique[i].offset, 1, nlen, file)
                              == nlen;
                }
                if (fclose(file) != 0) {
                    good = false;
                }
                if (good && rename(tmp_path, scan_path) == 0) {
                    graph->scan_written += 1;
                } else {
                    unlink(tmp_path);
                }
            }
            ARRAY_FREE(unique);
        }
    }
    ARRAY_FREE(reqs);
#endif
    graph->nodes[index].tokens = tokens;
    graph->nodes[index].pp = pp;
    graph->nodes[index].pp.tokenization = NULL;
    graph->nodes[index].has_tokens = true;
    graph->nodes[index].has_pp = true;
    graph->nodes[index].pp_ok = valid;
    return;
}

bool
csane_include_graph_build(CsaneIncludeGraph *graph, CsanePaths *roots) {
    bool scan_cache_enabled;

    if (graph == NULL || roots == NULL) {
        return false;
    }

    scan_cache_enabled = graph->scan_cache_enabled;
    *graph = (CsaneIncludeGraph){0};
    graph->scan_cache_enabled = scan_cache_enabled;
#if OS_UNIX
    if (graph->scan_cache_enabled) {
        struct stat st;

        if (stat("/proc/self/exe", &st) == 0) {
            uint64 hash = UINT64_C(14695981039346656037);

            hash = csane_cache_hash(hash, (char *)&st.st_dev,
                                    SIZEOF(st.st_dev));
            hash = csane_cache_hash(hash, (char *)&st.st_ino,
                                    SIZEOF(st.st_ino));
            hash = csane_cache_hash(hash, (char *)&st.st_size,
                                    SIZEOF(st.st_size));
            hash = csane_cache_hash(hash, (char *)&st.st_mtim,
                                    SIZEOF(st.st_mtim));
            hash = csane_cache_hash(hash, (char *)&st.st_ctim,
                                    SIZEOF(st.st_ctim));
            graph->scan_exe_fingerprint = hash;
        } else {
            graph->scan_cache_enabled = false;
        }
    }
#endif
    for (int32 i = 0; i < strflex16_list_len(&roots->strings); i += 1) {
        StrFlex16 *path = roots->strings.items[i];

        csane_include_graph_add(graph, path->data);
    }
    /* A growable queue of node indices is implicit in the array. Marking
     * each node scanned before discovering its edges terminates cycles. */
    for (int32 i = 0; i < ARRAY_LEN(graph->nodes); i += 1) {
        if (!graph->nodes[i].scanned) {
            csane_include_graph_scan(graph, i);
        }
    }
    /* Every .c file is a possible translation-unit entry point. Store
     * membership of its inclusion closure on every reached physical file.
     * Sharing a header alone does not imply sharing a translation unit. */
    for (int32 root = 0; root < ARRAY_LEN(graph->nodes); root += 1) {
        CsaneIncludeNode *origin = &graph->nodes[root];
        int32 *queue = NULL;
        uint8 *seen;
        int32 head = 0;
        int32 count = ARRAY_LEN(graph->nodes);
        bool has_unresolved = false;

        if (!ENDS_WITH(origin->path, origin->path_len, ".c")) {
            continue;
        }
        seen = malloc2(count*SIZEOF(*seen));
        memset64(seen, 0, count*SIZEOF(*seen));
        ARRAY_PUSH(queue, root);
        seen[root] = 1;
        while (head < ARRAY_LEN(queue)) {
            int32 current = queue[head];
            CsaneIncludeNode *node = &graph->nodes[current];

            head += 1;
            ARRAY_PUSH(node->units, root);
            if (node->unresolved_source) {
                has_unresolved = true;
            }
            for (int32 j = 0; j < ARRAY_LEN(node->edges); j += 1) {
                int32 next = node->edges[j].target;

                if (next >= 0 && !seen[next]) {
                    seen[next] = 1;
                    ARRAY_PUSH(queue, next);
                }
            }
        }
        if (has_unresolved) {
            for (int32 j = 0; j < ARRAY_LEN(queue); j += 1) {
                graph->nodes[queue[j]].unit_has_unresolved = true;
            }
        }
        free2(seen, count*SIZEOF(*seen));
        ARRAY_FREE(queue);
    }
    return true;
}

static void
csane_graph_index_insert(CsaneIncludeGraph *graph, int32 node_idx,
                         char *text, int32 len) {
    uint64 h = rapidhash(text, len);
    uint32 m;
    uint32 idx;

    if (graph->name_table_count*2 >= graph->name_table_cap) {
        int32 new_cap = graph->name_table_cap*2;
        int64 new_bytes = new_cap*SIZEOF(*graph->name_table);
        CsaneIncludeNameEntry *next = malloc2(new_bytes);
        uint32 new_mask = (uint32)(new_cap - 1);

        memset64(next, 0, new_bytes);
        for (int32 k = 0; k < graph->name_table_cap; k += 1) {
            CsaneIncludeNameEntry *old = &graph->name_table[k];
            uint32 pos;

            if (old->len == 0) {
                continue;
            }
            pos = (uint32)old->hash & new_mask;
            while (next[pos].len != 0) {
                pos = (pos + 1) & new_mask;
            }
            next[pos] = *old;
        }
        free2(graph->name_table,
              graph->name_table_cap*SIZEOF(*graph->name_table));
        graph->name_table = next;
        graph->name_table_cap = new_cap;
    }

    m = (uint32)(graph->name_table_cap - 1);
    idx = (uint32)h & m;
    for (;;) {
        CsaneIncludeNameEntry *entry = &graph->name_table[idx];

        if (entry->len == 0) {
            CsaneIncludePosting post = {
                .node = node_idx,
                .next = -1,
            };
            int32 post_idx = ARRAY_LEN(graph->postings);

            ARRAY_PUSH(graph->postings, post);
            *entry = (CsaneIncludeNameEntry){
                .hash = h,
                .text = text,
                .len = len,
                .head = post_idx,
                .last_node = node_idx,
            };
            graph->name_table_count += 1;
            return;
        }
        if (entry->hash == h && entry->len == len
            && !memcmp64(entry->text, text, len)) {
            if (entry->last_node != node_idx) {
                CsaneIncludePosting post = {
                    .node = node_idx,
                    .next = entry->head,
                };
                int32 post_idx = ARRAY_LEN(graph->postings);

                ARRAY_PUSH(graph->postings, post);
                entry->head = post_idx;
                entry->last_node = node_idx;
            }
            return;
        }
        idx = (idx + 1) & m;
    }
}

bool
csane_graph_foreign_ref(CsaneIncludeGraph *graph, int32 definition,
                        char *name, int32 name_len) {
    CsaneIncludeNode *owner;
    uint64 hash;
    uint32 mask;
    uint32 slot;
    CsaneIncludeNameEntry *found = NULL;
    bool unknown;

    if (graph == NULL) {
        return false;
    }

    /* Without the source, a plain name may be referenced, but nothing is
     * known about its declaration (see csane_declared_names). */
    unknown = name == NULL || name_len <= 0 || char_is_identifier_body(name[0]);
    graph->ref_queries += 1;
    if (definition < 0 || definition >= ARRAY_LEN(graph->nodes)) {
        return unknown; /* Do not assert locality for an unindexed file. */
    }

    owner = &graph->nodes[definition];
    /* An unknown .c inclusion in the owner's unit could contain a reference. */
    if ((owner->unit_has_unresolved && unknown) || graph->scan_load_failed) {
        return unknown;
    }
    if (ARRAY_LEN(owner->units) == 0 || name == NULL || name_len <= 0) {
        return false;
    }

    if (!graph->index_built) {
        int32 cap = 1024;
        int64 bytes;

        graph->index_built = true;
        bytes = cap*SIZEOF(*graph->name_table);
        graph->name_table = malloc2(bytes);
        memset64(graph->name_table, 0, bytes);
        graph->name_table_cap = cap;
        graph->name_table_count = 0;

        for (int32 i = 0; i < ARRAY_LEN(graph->nodes); i += 1) {
            CsaneIncludeNode *node = &graph->nodes[i];

#if OS_UNIX
            if (node->scan_cached && node->scan_name_count > 0) {
                if (csane_scan_names_load(graph, node)) {
                    uint32 pos = 0;

                    for (uint32 j = 0; j < node->scan_name_count; j += 1) {
                        uint32 nlen;

                        memcpy64(&nlen, node->scan_name_blob + pos, 4);
                        csane_graph_index_insert(graph, i,
                                                 node->scan_name_blob + pos + 4,
                                                 (int32)nlen);
                        pos += 4 + nlen;
                    }
                    graph->scan_name_loads += 1;
                    continue;
                }
                if (!csane_scan_names_recover(node)) {
                    graph->scan_load_failed = true;
                    return unknown;
                }
            }
#endif
            if (node->source != NULL) {
                for (int32 j = 0; j < ARRAY_LEN(node->names); j += 1) {
                    CsaneIncludeName *ref = &node->names[j];

                    csane_graph_index_insert(graph, i,
                                             node->source + ref->offset,
                                             ref->len);
                }
            }
        }
    }

    if (graph->name_table_cap == 0) {
        return false;
    }

    hash = rapidhash(name, name_len);
    mask = (uint32)(graph->name_table_cap - 1);
    slot = (uint32)hash & mask;
    for (;;) {
        CsaneIncludeNameEntry *entry = &graph->name_table[slot];

        if (entry->len == 0) {
            break;
        }
        graph->ref_name_comparisons += 1;
        if (entry->hash == hash && entry->len == name_len
            && !memcmp64(entry->text, name, name_len)) {
            found = entry;
            break;
        }
        slot = (slot + 1) & mask;
    }
    if (found == NULL) {
        return false;
    }

    for (int32 p = found->head; p >= 0; p = graph->postings[p].next) {
        int32 node_i = graph->postings[p].node;
        CsaneIncludeNode *node;
        int32 owner_unit = 0;
        int32 node_unit = 0;

        if (node_i == definition) {
            continue;
        }
        graph->ref_candidate_nodes += 1;
        node = &graph->nodes[node_i];
        while (owner_unit < ARRAY_LEN(owner->units)
               && node_unit < ARRAY_LEN(node->units)) {
            if (owner->units[owner_unit] == node->units[node_unit]) {
                return true;
            }
            if (owner->units[owner_unit] < node->units[node_unit]) {
                owner_unit += 1;
            } else {
                node_unit += 1;
            }
        }
    }
    return false;
}

/* Rules must query through here so that cached results know what they
 * assumed about the other files. */
bool
csane_file_foreign_ref(CsaneFile *file, char *name, int32 name_len) {
    bool answer = csane_graph_foreign_ref(file->include_graph,
                                          file->include_node, name, name_len);

    if (file->foreign_queries) {
        CsaneForeignQuery query = {
            .name = xstrndup(name, name_len),
            .name_len = name_len,
            .answer = answer,
        };

        ARRAY_PUSH(*file->foreign_queries, query);
    }
    return answer;
}

void
csane_foreign_queries_free(CsaneForeignQuery **queries) {
    for (int32 i = 0; i < ARRAY_LEN(*queries); i += 1) {
        free2((*queries)[i].name, (*queries)[i].name_len + 1);
    }
    ARRAY_FREE(*queries);
    return;
}

bool
csane_include_graph_foreign_reference(CsaneIncludeGraph *graph, char *path,
                                      char *name, int32 name_len) {
    int32 node;

    if (graph == NULL) {
        return false;
    }

    node = csane_include_graph_find(graph, path);
    return csane_graph_foreign_ref(graph, node, name, name_len);
}

void
csane_include_graph_free(CsaneIncludeGraph *graph) {
    if (graph == NULL) {
        return;
    }

    for (int32 i = 0; i < ARRAY_LEN(graph->nodes); i += 1) {
        CsaneIncludeNode *node = &graph->nodes[i];

        if (node->has_pp) {
            node->pp.tokenization = &node->tokens;
            c_preprocessor_analysis_free(&node->pp);
            node->has_pp = false;
        }
        if (node->has_tokens) {
            free_tokenization(&node->tokens);
            node->has_tokens = false;
        }
        ARRAY_FREE(node->edges);
        ARRAY_FREE(node->names);
        ARRAY_FREE(node->units);
#if OS_UNIX
        free2(node->scan_name_blob, node->scan_name_bytes);
#endif
        free2(node->source, node->source_len + 1);
        free2(node->path, node->path_len + 1);
    }
    free2(graph->name_table, graph->name_table_cap*SIZEOF(*graph->name_table));
    ARRAY_FREE(graph->postings);
    ARRAY_FREE(graph->nodes);
    return;
}

/* Reachability has separate states for unconditional and potentially
 * conditional paths. Unresolved dependencies are retained as uncertainty. */
CsaneIncludeReachability
csane_include_graph_reach(CsaneIncludeGraph *graph, int32 from, int32 to) {
    CsaneIncludeReachability result = {0};
    int32 *queue = NULL;
    uint8 *seen;
    int32 head = 0;
    int32 count;

    if (graph == NULL || from < 0 || to < 0
        || from >= ARRAY_LEN(graph->nodes)
        || to >= ARRAY_LEN(graph->nodes)) {
        return result;
    }

    count = ARRAY_LEN(graph->nodes);
    seen = malloc2(2*count*SIZEOF(*seen));
    memset64(seen, 0, 2*count*SIZEOF(*seen));
    ARRAY_PUSH(queue, from*2);
    seen[from*2] = 1;
    while (head < ARRAY_LEN(queue)) {
        int32 state = queue[head];
        int32 node_id = state / 2;
        bool conditional = (state % 2) != 0;
        CsaneIncludeNode *node = &graph->nodes[node_id];

        head += 1;
        if (node->uncertain) {
            result.uncertain = true;
        }
        for (int32 i = 0; i < ARRAY_LEN(node->edges); i += 1) {
            CsaneIncludeEdge *edge = &node->edges[i];
            int32 next;
            bool edge_conditional = conditional || edge->conditional;

            if (edge->unresolved || edge->target < 0) {
                result.uncertain = true;
                continue;
            }
            if (edge->target == to) {
                result.reachable = true;
                if (!edge_conditional) {
                    result.unconditional = true;
                }
            }
            next = edge->target*2 + edge_conditional;
            if (!seen[next]) {
                seen[next] = 1;
                ARRAY_PUSH(queue, next);
            }
        }
    }
    free2(seen, 2*count*SIZEOF(*seen));
    ARRAY_FREE(queue);
    return result;
}

#endif /* CSANECHECK_INCLUDES_C */
