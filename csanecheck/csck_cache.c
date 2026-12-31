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
    for (int32 i = 0; i < strflex16_list_len(&policy->configs.strings);
         i += 1) {
        hash = csane_cache_stat(hash, policy->configs.strings.items[i]->data);
    }
    for (int32 i = 0; i < strflex16_list_len(&policy->cbase_roots.strings);
         i += 1) {
        StrFlex16 *root = policy->cbase_roots.strings.items[i];

        hash = csane_cache_hash(hash, root->data, root->len + 1);
    }
    /* Imported policy lists also affect results. */
    for (int32 i = 0; i < strflex16_list_len(&policy->project_roots.strings);
         i += 1) {
        char buffer[4096];
        StrFlex16 *root = policy->project_roots.strings.items[i];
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
csane_cache_same_source(CsaneCacheRecord *left, CsaneCacheRecord *right) {
    return left->source_size == right->source_size
           && left->source_mtime == right->source_mtime
           && left->source_ctime == right->source_ctime
           && left->source_device == right->source_device
           && left->source_inode == right->source_inode;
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
    record->source_device = (uint64)st.st_dev;
    record->source_inode = (uint64)st.st_ino;
    return true;
}

enum CsaneCacheResult
csane_cache_read(char *name, CsaneCacheRecord *expected,
                 CsaneIncludeGraph *graph, int32 node,
                 CsaneStats *stats, int32 *status) {
    CsaneCacheRecord saved;
    enum CsaneCacheResult result;
    char *output = NULL;
    FILE *file = fopen(name, "rb");

    if (file == NULL) {
        return errno == ENOENT ? CSANE_CACHE_ABSENT : CSANE_CACHE_IO;
    }

    if (fread(&saved, SIZEOF(saved), 1, file) != 1
        || saved.magic != expected->magic || saved.output_len > 16*1024*1024
        || saved.query_bytes > 16*1024*1024) {
        result = CSANE_CACHE_INVALID;
    } else if (saved.fingerprint != expected->fingerprint) {
        result = CSANE_CACHE_FINGERPRINT;
    } else if (!csane_cache_same_source(&saved, expected)) {
        result = CSANE_CACHE_SOURCE;
    } else {
        uint32 payload = saved.output_len + saved.query_bytes;

        output = malloc(payload + 1);
        if (output == NULL) {
            result = CSANE_CACHE_IO;
        } else if (fread(output, 1, payload, file) != payload
                   || fgetc(file) != EOF) {
            result = CSANE_CACHE_INVALID;
        } else {
            char *data = output + saved.output_len;
            uint32 pos = 0;
            bool same = true;

            /* Repeat the result's questions against the current graph. */
            for (uint32 i = 0; same && i < saved.query_count; i += 1) {
                int32 name_len;
                bool answer;

                if (saved.query_bytes - pos < 5) {
                    same = false;
                    break;
                }
                memcpy64(&name_len, data + pos, 4);
                answer = data[pos + 4] != 0;
                pos += 5;
                if (name_len <= 0
                    || (uint32)name_len > saved.query_bytes - pos) {
                    same = false;
                    break;
                }
                same = csane_graph_foreign_ref(graph, node, data + pos,
                                               name_len) == answer;
                pos += (uint32)name_len;
            }
            same = same && pos == saved.query_bytes;
            result = same ? CSANE_CACHE_HIT : CSANE_CACHE_DEPENDENCY;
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
csane_cache_write(char *name, CsaneCacheRecord *record, FILE *output,
                  CsaneForeignQuery *queries) {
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

    record->query_count = (uint32)ARRAY_LEN(queries);
    record->query_bytes = 0;
    for (int32 i = 0; i < ARRAY_LEN(queries); i += 1) {
        record->query_bytes += 5 + (uint32)queries[i].name_len;
    }
    good = fwrite(record, SIZEOF(*record), 1, file) == 1;
    remaining = record->output_len;
    while (good && remaining > 0) {
        uint32 count = remaining < SIZEOF(buffer) ? remaining : SIZEOF(buffer);
        good = fread(buffer, 1, count, output) == count
               && fwrite(buffer, 1, count, file) == count;
        remaining -= count;
    }
    for (int32 i = 0; good && i < ARRAY_LEN(queries); i += 1) {
        CsaneForeignQuery *query = &queries[i];
        char answer = query->answer ? 1 : 0;

        good = fwrite(&query->name_len, 4, 1, file) == 1
               && fwrite(&answer, 1, 1, file) == 1
               && fwrite(query->name, (size_t)query->name_len, 1, file) == 1;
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
