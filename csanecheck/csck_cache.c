// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSCK_CACHE_C)
#define CSCK_CACHE_C

#include "cbase.h"
#include "csck.h"

#if OS_UNIX
#include <fcntl.h>
#include <unistd.h>

uint64
csane_cache_hash(uint64 hash, char *data, int64 len) {
    for (int64 i = 0; i < len; i += 1) {
        hash ^= (uint8)data[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static uint64
csane_cache_stat(uint64 hash, char *path) {
    struct stat st;
    if (stat(path, &st) != 0) {
        return csane_cache_hash(hash, path, strlen32(path));
    }

    hash = csane_cache_hash(hash, (char *)&st.st_dev, SIZEOF(st.st_dev));
    hash = csane_cache_hash(hash, (char *)&st.st_ino, SIZEOF(st.st_ino));
    hash = csane_cache_hash(hash, (char *)&st.st_size, SIZEOF(st.st_size));
    hash = csane_cache_hash(hash, (char *)&st.st_mtim, SIZEOF(st.st_mtim));
    return csane_cache_hash(hash, (char *)&st.st_ctim, SIZEOF(st.st_ctim));
}

uint64
csane_cache_fingerprint(int32 argc, char **argv, CsanePolicy *policy) {
    uint64 hash = UINT64_C(14695981039346656037);
    for (int32 i = 0; i < argc; i += 1) {
        hash = csane_cache_hash(hash, argv[i], strlen32(argv[i]) + 1);
    }
    hash = csane_cache_stat(hash, "/proc/self/exe");
    for (int32 i = 0; i < strflex_list_len(&policy->configs.strings); i += 1) {
        hash = csane_cache_stat(hash, policy->configs.strings.items[i]->data);
    }
    /* Imported policy lists also affect results. */
    for (int32 i = 0; i < strflex_list_len(&policy->project_roots.strings);
         i += 1) {
        char buffer[4096];
        StrFlex *root = policy->project_roots.strings.items[i];
        char *names[] = {"cbase/csanecheck.conf", "csanecheck.conf",
                         "src/cy_public.h",};
        for (int32 j = 0; j < LENGTH(names); j += 1) {
            int32 n = SNPRINTF(buffer, "%.*s/%s",
                                       root->len, root->data, names[j]);
            if (n > 0 && n < SIZEOF(buffer)) {
                hash = csane_cache_stat(hash, buffer);
            }
        }
    }
    return hash;
}

bool
csane_cache_graph_fingerprint(uint64 base, CsanePaths *roots,
                              CsaneIncludeGraph *graph, uint64 *fingerprint) {
    uint64 hash = csane_cache_hash(base, SL("graph-v1"));
    int32 root_count;
    int32 node_count;

    if (roots == NULL || graph == NULL || fingerprint == NULL) {
        return false;
    }

    root_count = strflex_list_len(&roots->strings);
    hash = csane_cache_hash(hash, (char *)&root_count, SIZEOF(root_count));
    for (int32 i = 0; i < root_count; i += 1) {
        StrFlex *root = roots->strings.items[i];

        hash = csane_cache_hash(hash, (char *)&root->len, SIZEOF(root->len));
        hash = csane_cache_hash(hash, root->data, root->len);
    }

    node_count = ARRAY_LEN(graph->nodes);
    hash = csane_cache_hash(hash, (char *)&node_count, SIZEOF(node_count));
    for (int32 i = 0; i < node_count; i += 1) {
        CsaneIncludeNode *node = &graph->nodes[i];
        struct stat st;
        uint64 mtime;
        uint64 ctime;
        uint8 flags;
        int32 edge_count;
        int32 unresolved_count;

        if (!node->identity_valid || !node->signature_valid || !node->scanned
            || (node->source == NULL && !node->scan_cached)
            || stat(node->path, &st) != 0 || !S_ISREG(st.st_mode)) {
            return false;
        }

        mtime = (uint64)st.st_mtim.tv_sec*UINT64_C(1000000000)
                + (uint64)st.st_mtim.tv_nsec;
        ctime = (uint64)st.st_ctim.tv_sec*UINT64_C(1000000000)
                + (uint64)st.st_ctim.tv_nsec;
        if (node->device != (uint64)st.st_dev
            || node->inode != (uint64)st.st_ino
            || node->source_size != (uint64)st.st_size
            || node->source_mtime != mtime
            || node->source_ctime != ctime) {
            return false;
        }

        hash = csane_cache_hash(hash, (char *)&node->path_len,
                                SIZEOF(node->path_len));
        hash = csane_cache_hash(hash, node->path, node->path_len);
        hash = csane_cache_hash(hash, (char *)&node->device,
                                SIZEOF(node->device));
        hash = csane_cache_hash(hash, (char *)&node->inode,
                                SIZEOF(node->inode));
        hash = csane_cache_hash(hash, (char *)&node->source_size,
                                SIZEOF(node->source_size));
        hash = csane_cache_hash(hash, (char *)&node->source_mtime,
                                SIZEOF(node->source_mtime));
        hash = csane_cache_hash(hash, (char *)&node->source_ctime,
                                SIZEOF(node->source_ctime));
        flags = (uint8)((node->uncertain ? 1 : 0)
                        | (node->unresolved_source ? 2 : 0));
        hash = csane_cache_hash(hash, (char *)&flags, SIZEOF(flags));

        edge_count = ARRAY_LEN(node->edges);
        hash = csane_cache_hash(hash, (char *)&edge_count, SIZEOF(edge_count));
        for (int32 j = 0; j < edge_count; j += 1) {
            CsaneIncludeEdge *edge = &node->edges[j];
            uint8 edge_flags = (uint8)((edge->conditional ? 1 : 0)
                                       | (edge->unresolved ? 2 : 0));

            hash = csane_cache_hash(hash, (char *)&edge->target,
                                    SIZEOF(edge->target));
            hash = csane_cache_hash(hash, (char *)&edge_flags,
                                    SIZEOF(edge_flags));
        }

        unresolved_count = node->unresolved_count;
        hash = csane_cache_hash(hash, (char *)&unresolved_count,
                                SIZEOF(unresolved_count));
        for (int32 j = 0; j < unresolved_count; j += 1) {
            int32 idx = node->unresolved_first + j;
            StrFlex *missing = graph->unresolved_paths.strings.items[idx];

            if (stat(missing->data, &st) == 0) {
                return false;
            }

            hash = csane_cache_hash(hash, (char *)&missing->len,
                                    SIZEOF(missing->len));
            hash = csane_cache_hash(hash, missing->data, missing->len);
        }
    }

    *fingerprint = hash;
    return true;
}

bool
csane_cache_signature(char *path, CsaneCacheRecord *record) {
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return false;
    }

    record->source_size = (uint64)st.st_size;
    record->source_mtime = (uint64)st.st_mtim.tv_sec*UINT64_C(1000000000)
                           + (uint64)st.st_mtim.tv_nsec;
    record->source_ctime = (uint64)st.st_ctim.tv_sec*UINT64_C(1000000000)
                           + (uint64)st.st_ctim.tv_nsec;
    return true;
}

enum CsaneCacheResult
csane_cache_read(char *name, CsaneCacheRecord *expected,
                 CsaneStats *stats, int32 *status) {
    CsaneCacheRecord saved;
    enum CsaneCacheResult result;
    char *output = NULL;
    FILE *file = fopen(name, "rb");

    if (file == NULL) {
        return errno == ENOENT ? CSANE_CACHE_ABSENT : CSANE_CACHE_IO;
    }

    if (fread(&saved, SIZEOF(saved), 1, file) != 1
        || saved.magic != expected->magic || saved.output_len > 16*1024*1024) {
        result = CSANE_CACHE_INVALID;
    } else if (saved.fingerprint != expected->fingerprint) {
        result = CSANE_CACHE_FINGERPRINT;
    } else if (saved.source_size != expected->source_size
               || saved.source_mtime != expected->source_mtime
               || saved.source_ctime != expected->source_ctime) {
        result = CSANE_CACHE_SOURCE;
    } else {
        output = malloc(saved.output_len + 1);
        if (output == NULL) {
            result = CSANE_CACHE_IO;
        } else if (fread(output, 1, saved.output_len, file) != saved.output_len
                   || fgetc(file) != EOF) {
            result = CSANE_CACHE_INVALID;
        } else {
            result = CSANE_CACHE_HIT;
        }
    }
    if (ferror(file)) {
        result = CSANE_CACHE_IO;
    }
    fclose(file);
    if (result == CSANE_CACHE_HIT) {
        fwrite(output, 1, saved.output_len, stdout);
        *status = saved.status;
        stats->files += saved.delta.files;
        stats->tokens += saved.delta.tokens;
        stats->externals += saved.delta.externals;
        stats->structural_issues += saved.delta.structural_issues;
        stats->preprocessor_issues += saved.delta.preprocessor_issues;
        stats->violations += saved.delta.violations;
        stats->declarations += saved.delta.declarations;
        stats->function_decls += saved.delta.function_decls;
        stats->function_defs += saved.delta.function_defs;
        stats->statements += saved.delta.statements;
        stats->opaque_statements += saved.delta.opaque_statements;
        stats->opaque_externals += saved.delta.opaque_externals;
    }
    free(output);
    return result;
}

bool
csane_cache_write(char *name, CsaneCacheRecord *record, FILE *output) {
    char temporary[256];
    bool good;
    char buffer[4096];
    uint32 remaining;
    FILE *file = NULL;
    int32 n = SNPRINTF(temporary, "%s.%d.tmp", name, getpid());

    if (n <= 0 || n >= SIZEOF(temporary)) {
        return false;
    }
    if (fseek(output, 0, SEEK_SET) != 0) {
        return false;
    }

    file = fopen(temporary, "wb");
    if (file == NULL) {
        return false;
    }

    good = fwrite(record, SIZEOF(*record), 1, file) == 1;
    remaining = record->output_len;
    while (good && remaining > 0) {
        uint32 count = remaining < SIZEOF(buffer) ? remaining : SIZEOF(buffer);
        good = fread(buffer, 1, count, output) == count
               && fwrite(buffer, 1, count, file) == count;
        remaining -= count;
    }
    if (fclose(file) != 0) {
        good = false;
    }
    if (!good || rename(temporary, name) != 0) {
        unlink(temporary);
        return false;
    }
    return true;
}
#endif
#endif
