// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSANECHECK_INCLUDES_C)
#define CSANECHECK_INCLUDES_C

#include "cbase.h"
#include "csck.h"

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
    node.path = malloc2((int64)node.path_len + 1);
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
csane_include_graph_scan(CsaneIncludeGraph *graph, int32 index) {
    char *source = NULL;
    int32 length;
    Tokenization tokens;
    CPreprocessorAnalysis pp = {0};
    bool valid;

    graph->nodes[index].scanned = true;
    graph->nodes[index].unresolved_first =
        strflex_list_len(&graph->unresolved_paths.strings);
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
    }
    for (int32 i = 0; i < ARRAY_LEN(pp.directives); i += 1) {
        CPreprocessorDirective *directive = &pp.directives[i];
        CsaneIncludeEdge edge = {.target = -1};
        Token *argument;
        int32 token_idx;
        bool quoted;
        bool c_include;
        char *path;
        int32 name_len;
        struct stat st;

        if (directive->kind != C_PREPROCESSOR_DIRECTIVE_INCLUDE) {
            continue;
        }
        token_idx = tokenization_next_significant(&tokens,
                                                  directive->keyword_token);
        if (token_idx < 0 || token_idx >= directive->tokens.end) {
            graph->nodes[index].uncertain = true;
            continue;
        }
        argument = &tokens.tokens[token_idx];
        edge.conditional = pp.token_branches[directive->hash_token] >= 0;
        quoted = argument->kind == TOKEN_LITERAL && argument->len >= 3
                 && argument->text[0] == '"'
                 && argument->text[argument->len - 1] == '"';
        /* Angle-bracket includes use compiler include paths that the
         * checker does not know; macros may expand to a .c source. */
        if (!quoted) {
            if (!TOKEN_IS(argument, "<")) {
                graph->nodes[index].uncertain = true;
                graph->nodes[index].unresolved_source = true;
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
                    }
                    break;
                }
                if (!closed) {
                    graph->nodes[index].uncertain = true;
                }
            }
            continue;
        }
        name_len = argument->len - 2;
        c_include = name_len >= 2
                    && argument->text[argument->len - 3] == '.'
                    && argument->text[argument->len - 2] == 'c';
        /* Traverse headers too: a header may itself include a .c file. */
        {
            char *including = graph->nodes[index].path;
            int32 base_len = 0;

            if (argument->text[1] != '/') {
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
            memcpy64(path + base_len, argument->text + 1, name_len);
            path[base_len + name_len] = '\0';
        }
        if (stat(path, &st) != 0) {
            graph->nodes[index].uncertain = true;
            if (csane_paths_add(&graph->unresolved_paths,
                                path, strlen32(path))) {
                graph->nodes[index].unresolved_count += 1;
            } else {
#if OS_UNIX
                graph->nodes[index].signature_valid = false;
#endif
            }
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
    }
    /* References can also be physically written in a included header.
     * Retain original source text to compare names without hash collisions. */
    for (int32 i = 0; i < ARRAY_LEN(tokens.tokens); i += 1) {
        Token *token = &tokens.tokens[i];
        CsaneIncludeName reference;
        int32 previous;

        if (token->kind != TOKEN_IDENT) {
            continue;
        }
        previous = tokenization_previous_significant(&tokens, i);
        if (previous >= 0
            && (TOKEN_IS(&tokens.tokens[previous], ".")
                || TOKEN_IS(&tokens.tokens[previous], "->")
                || TOKEN_IS(&tokens.tokens[previous], "struct")
                || TOKEN_IS(&tokens.tokens[previous], "union")
                || TOKEN_IS(&tokens.tokens[previous], "enum")
                || TOKEN_IS(&tokens.tokens[previous], "goto"))) {
            continue;
        }
        reference.offset = token->offset;
        reference.len = token->len;
        ARRAY_PUSH(graph->nodes[index].names, reference);
    }
    graph->nodes[index].source = source;
    graph->nodes[index].source_len = length;
    c_preprocessor_analysis_free(&pp);
    free_tokenization(&tokens);
    return;
}

bool
csane_include_graph_build(CsaneIncludeGraph *graph, CsanePaths *roots) {
    if (graph == NULL || roots == NULL) {
        return false;
    }

    *graph = (CsaneIncludeGraph){0};
    for (int32 i = 0; i < strflex_list_len(&roots->strings); i += 1) {
        StrFlex *path = roots->strings.items[i];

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

bool
csane_include_graph_foreign_reference_node(CsaneIncludeGraph *graph,
                                           int32 definition,
                                           char *name, int32 name_len) {
    CsaneIncludeNode *owner;
    uint64 hash;
    uint32 mask;
    uint32 slot;
    CsaneIncludeNameEntry *found = NULL;

    if (graph == NULL) {
        return false;
    }

    graph->ref_queries += 1;
    if (definition < 0 || definition >= ARRAY_LEN(graph->nodes)) {
        return true; /* Do not assert locality for an unindexed file. */
    }

    owner = &graph->nodes[definition];
    /* An unknown .c inclusion in the owner's unit could contain a reference. */
    if (owner->unit_has_unresolved) {
        return true;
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

            if (node->source == NULL) {
                continue;
            }
            for (int32 j = 0; j < ARRAY_LEN(node->names); j += 1) {
                CsaneIncludeName *ref = &node->names[j];
                char *text = node->source + ref->offset;
                uint64 h = rapidhash(text, ref->len);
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
                          (int64)graph->name_table_cap
                          *SIZEOF(*graph->name_table));
                    graph->name_table = next;
                    graph->name_table_cap = new_cap;
                }

                m = (uint32)(graph->name_table_cap - 1);
                idx = (uint32)h & m;
                for (;;) {
                    CsaneIncludeNameEntry *entry = &graph->name_table[idx];

                    if (entry->len == 0) {
                        CsaneIncludePosting post = {
                            .node = i,
                            .next = -1,
                        };
                        int32 post_idx = ARRAY_LEN(graph->postings);

                        ARRAY_PUSH(graph->postings, post);
                        *entry = (CsaneIncludeNameEntry){
                            .hash = h,
                            .node = i,
                            .offset = ref->offset,
                            .len = ref->len,
                            .head = post_idx,
                            .last_node = i,
                        };
                        graph->name_table_count += 1;
                        break;
                    }
                    if (entry->hash == h && entry->len == ref->len
                        && !memcmp64(graph->nodes[entry->node].source
                                     + entry->offset, text, ref->len)) {
                        if (entry->last_node != i) {
                            CsaneIncludePosting post = {
                                .node = i,
                                .next = entry->head,
                            };
                            int32 post_idx = ARRAY_LEN(graph->postings);

                            ARRAY_PUSH(graph->postings, post);
                            entry->head = post_idx;
                            entry->last_node = i;
                        }
                        break;
                    }
                    idx = (idx + 1) & m;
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
            && !memcmp64(graph->nodes[entry->node].source + entry->offset,
                         name, name_len)) {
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

bool
csane_include_graph_foreign_reference(CsaneIncludeGraph *graph, char *path,
                                      char *name, int32 name_len) {
    int32 node;

    if (graph == NULL) {
        return false;
    }

    node = csane_include_graph_find(graph, path);
    return csane_include_graph_foreign_reference_node(graph, node,
                                                      name, name_len);
}

void
csane_include_graph_free(CsaneIncludeGraph *graph) {
    if (graph == NULL) {
        return;
    }

    for (int32 i = 0; i < ARRAY_LEN(graph->nodes); i += 1) {
        CsaneIncludeNode *node = &graph->nodes[i];

        ARRAY_FREE(node->edges);
        ARRAY_FREE(node->names);
        ARRAY_FREE(node->units);
        free2(node->source, (int64)node->source_len + 1);
        free2(node->path, (int64)node->path_len + 1);
    }
    csane_paths_free(&graph->unresolved_paths);
    free2(graph->name_table,
          graph->name_table_cap*SIZEOF(*graph->name_table));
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
