// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSANECHECK_C)
#define CSANECHECK_C

#include "cbase.h"
#include "csck.h"
#if OS_UNIX
#include <unistd.h>
#endif

static bool
csane_depth(char *text, int32 text_len, int32 *value) {
    char *end;
    long result;

    if ((text == NULL) || (text_len <= 0)) {
        return false;
    }

    errno = 0;
    result = strtol(text, &end, 10);
    if ((errno != 0) || (end != text + text_len) || (result < 0)
        || (result >= INT32_MAX)) {
        return false;
    }

    *value = (int32)result;
    return true;
}

static void
csane_issue(char *path, int32 path_len, Tokenization *tokens, int32 index,
            char *code, char *message, bool color) {
    SourceLocation loc = tokenization_token_location(tokens, index);
    if (index < 0 || index >= ARRAY_LEN(tokens->tokens)) {
        loc = tokenization_source_location(tokens, tokens->text_len);
    }
    csane_print_location(path, path_len, loc.line, loc.column + 1, color);
    fmt_printf(" note[%s]: %s\n", code, message);
    return;
}

/* Policy discovery only needs the filename eligibility check. A parent
 * directory named stc outside the project must not hide its policy lists.
 */
static bool
csane_policy_candidate(char *path, int32 path_len) {
    char *name = path;
    for (int32 i = 0; i < path_len; i += 1) {
        if (path[i] == '/') {
            name = path + i + 1;
        }
    }
    return csane_source_allowed(name, path_len - (int32)(name - path));
}

static bool
csane_value_option(char *arg, int32 arg_len) {
    return STREQUAL(arg, arg_len, "--root")
           || STREQUAL(arg, arg_len, "--file")
           || STREQUAL(arg, arg_len, "--file-list")
           || STREQUAL(arg, arg_len, "--max-depth")
           || STREQUAL(arg, arg_len, "--config")
           || STREQUAL(arg, arg_len, "--exclude")
           || STREQUAL(arg, arg_len, "--source-root")
           || STREQUAL(arg, arg_len, "--skip-dir")
           || STREQUAL(arg, arg_len, "--filter")
           || STREQUAL(arg, arg_len, "--cbase-root")
           || STREQUAL(arg, arg_len, "--no-column-limit");
}

int32
csane_run(int32 argc, char **argv) {
    CsaneOptions options = {.max_depth = -1};
    CsaneStats stats = {0};
    CsaneIncludeGraph graph = {0};
    bool had_inputs = false;
    bool good = true;
    int32 exit_status = 0;
    int32 status;
    char *value;
    int32 value_len = 0;
    int32 *arg_lens = NULL;
#if OS_UNIX
    uint64 cache_fingerprint;
    char *profile_option = getenv("CSANECHECK_PROFILE");
    bool profile = profile_option && strequal(profile_option, "1");
    struct {
        int32 selected;
        int32 written;
        int32 reads[CSANE_CACHE_RESULT_COUNT];
        int64 replayed_bytes;
        int64 analyzed_bytes;
    } work[3] = {0};
#endif

#if OS_UNIX
    options.color = isatty(STDOUT_FILENO) != 0;
#endif
    if (!csane_policy_init(&options.policy)
        || !csane_discovery_defaults(&options.source_roots,
                                     &options.skip_dirs)) {
        csane_paths_free(&options.source_roots);
        csane_paths_free(&options.skip_dirs);
        csane_policy_free(&options.policy);
        return 2;
    }

    arg_lens = malloc2(argc*SIZEOF(*arg_lens));
    if (arg_lens == NULL) {
        exit_status = 2;
        goto cleanup;
    }
    for (int32 i = 0; i < argc; i += 1) {
        arg_lens[i] = strlen32(argv[i]);
    }
    options.filter = getenv("TEST_FILTER");
    if (options.filter != NULL) {
        options.filter_len = strlen32(options.filter);
    }
    value = getenv("TEST_MAXDEPTH");
    if (value) {
        value_len = strlen32(value);
    }
    if (value && value_len > 0
        && !csane_depth(value, value_len, &options.max_depth)) {
        error2("invalid TEST_MAXDEPTH: %.*s\n", value_len, value);
        exit_status = 2;
        goto cleanup;
    }
    value = getenv("TEST_EXCLUDE_PATTERN");
    if (value) {
        value_len = strlen32(value);
    }
    if (value && value[0] != '\0'
        && !csane_policy_add_regex(&options.policy.excludes, value, value_len,
                                   NULL, 0, NULL, 0, 0)) {
        exit_status = 2;
        goto cleanup;
    }

    /* Project policy discovery runs before regular argument parsing. */
    for (int32 i = 1; i < argc; i += 1) {
        if (STREQUAL(argv[i], arg_lens[i], "--no-project-config")) {
            options.policy.skip_project_config = true;
        } else if (csane_value_option(argv[i], arg_lens[i])) {
            i += 1;
        }
    }

    /* Discover repository policy roots first. Explicit configuration can
     * then extend or override the imported project's default name lists.
     */
    if (!csane_policy_project(&options.policy, SL("."))) {
        exit_status = 2;
        goto cleanup;
    }
    for (int32 i = 1; i < argc; i += 1) {
        char *arg = argv[i];
        int32 arg_len = arg_lens[i];
        if (csane_value_option(arg, arg_len)) {
            if (i + 1 < argc) {
                if (STREQUAL(arg, arg_len, "--root")) {
                    good = csane_policy_project(&options.policy, argv[i + 1],
                                                arg_lens[i + 1]);
                } else if (STREQUAL(arg, arg_len, "--file")) {
                    if (csane_policy_candidate(argv[i + 1], arg_lens[i + 1])) {
                        good = csane_policy_source(&options.policy, argv[i + 1],
                                                   arg_lens[i + 1]);
                    }
                } else if (STREQUAL(arg, arg_len, "--file-list")) {
                    CsanePaths sources = {0};
                    good = csane_collect_file_list(&sources, argv[i + 1],
                                                   arg_lens[i + 1]);
                    for (int32 j = 0; good && j <
                         strflex16_list_len(&sources.strings); j += 1) {
                        StrFlex16 *source = sources.strings.items[j];
                        if (csane_policy_candidate(source->data, source->len)) {
                            good = csane_policy_source(&options.policy,
                                                       source->data,
                                                       source->len);
                        }
                    }
                    csane_paths_free(&sources);
                }
                if (!good) {
                    exit_status = 2;
                    goto cleanup;
                }
                i += 1;
            }
            continue;
        }
        if (arg[0] != '-') {
            struct stat st;
            if (stat(arg, &st) == 0 && S_ISDIR(st.st_mode)) {
                if (!csane_policy_project(&options.policy, arg, arg_lens[i])) {
                    exit_status = 2;
                    goto cleanup;
                }
            }
        }
    }

    /* All options are resolved before walking roots, independent of order. */
    for (int32 i = 1; i < argc; i += 1) {
        char *arg = argv[i];
        int32 arg_len = arg_lens[i];

        if (STREQUAL(arg, arg_len, "--help") || STREQUAL(arg, arg_len, "-h")) {
            fmt_printf("usage: csanecheck [--root DIR] [--file PATH] "
                       "[--file-list PATH]\n"
                       "[--max-depth N]\n"
                       "[--report-parse-issues]\n"
                       "[--strict-parse] [--require-coverage]\n"
                       "[--stats] [--coverage]\n"
                       "[--rule-coverage]\n"
                       "[--config FILE] [--no-project-config]\n"
                       "[--source-root DIR] [--skip-dir NAME]\n"
                       "[--clear-source-roots]\n"
                       "[--exclude REGEX] [--filter MODULE]\n"
                       "[--cbase-root DIR] [--no-column-limit REGEX]\n"
                       "[--help]\n"
                       "csanecheck PATH [PATH ...]\n"
                       "\n"
                       "Without paths, search the current project directory.\n"
                       "Exit: 0 clean, 1 violations/required-coverage fail,\n"
                       "      2 usage/I/O error.\n");
            goto cleanup;
        }

        if (STREQUAL(arg, arg_len, "--version")) {
            fmt_printf("csanecheck token-local\n");
            goto cleanup;
        }
        if (STREQUAL(arg, arg_len, "--no-project-config")) {
            continue;
        }
        if (STREQUAL(arg, arg_len, "--stats")) {
            options.statistics = true;
            continue;
        }
        if (STREQUAL(arg, arg_len, "--coverage")) {
            options.coverage = true;
            continue;
        }
        if (STREQUAL(arg, arg_len, "--rule-coverage")) {
            options.rule_coverage = true;
            continue;
        }
        if (STREQUAL(arg, arg_len, "--report-parse-issues")) {
            options.report_parse = true;
            continue;
        }
        if (STREQUAL(arg, arg_len, "--require-coverage")) {
            options.require_coverage = true;
            continue;
        }
        if (STREQUAL(arg, arg_len, "--strict-parse")) {
            options.strict_parse = true;
            continue;
        }
        if (STREQUAL(arg, arg_len, "--clear-source-roots")) {
            csane_paths_free(&options.source_roots);
            continue;
        }

        if (csane_value_option(arg, arg_len)) {
            if (i + 1 >= argc) {
                error2("%.*s requires a value\n", arg_len, arg);
                exit_status = 2;
                goto cleanup;
            }
            value = argv[i + 1];
            value_len = arg_lens[i + 1];
            if (STREQUAL(arg, arg_len, "--max-depth")) {
                good = csane_depth(value, value_len, &options.max_depth);
            } else if (STREQUAL(arg, arg_len, "--config")) {
                good = csane_paths_add(&options.policy.configs,
                                       value, value_len)
                       && csane_policy_config(&options.policy,
                                              value, value_len);
            } else if (STREQUAL(arg, arg_len, "--exclude")) {
                good = csane_policy_add_regex(&options.policy.excludes,
                                              value, value_len, NULL, 0,
                                              NULL, 0, 0);
            } else if (STREQUAL(arg, arg_len, "--source-root")) {
                good = csane_paths_add(&options.source_roots, value, value_len);
            } else if (STREQUAL(arg, arg_len, "--skip-dir")) {
                good = csane_paths_add(&options.skip_dirs, value, value_len);
            } else if (STREQUAL(arg, arg_len, "--filter")) {
                options.filter = value;
                options.filter_len = value_len;
            } else if (STREQUAL(arg, arg_len, "--cbase-root")) {
                good = csane_policy_add_root(&options.policy, value, value_len);
            } else if (STREQUAL(arg, arg_len, "--no-column-limit")) {
                good = (value_len <= 0)
                       || csane_policy_add_regex(&options.policy.no_columns,
                                                 value, value_len, NULL, 0,
                                                 NULL, 0, 0);
            } else if (STREQUAL(arg, arg_len, "--root")
                       || STREQUAL(arg, arg_len, "--file")
                       || STREQUAL(arg, arg_len, "--file-list")) {
                had_inputs = true;
            }
            if (!good) {
                error2("invalid value for %.*s: %.*s\n",
                       arg_len, arg, value_len, value);
                exit_status = 2;
                goto cleanup;
            }
            i += 1;
            continue;
        }
        if (arg[0] == '-') {
            error2("unknown option: %.*s\n", arg_len, arg);
            exit_status = 2;
            goto cleanup;
        }
        had_inputs = true;
    }
    for (int32 i = 1; i < argc; i += 1) {
        char *arg = argv[i];
        int32 arg_len = arg_lens[i];
        if (csane_value_option(arg, arg_len)) {
            char *path = argv[i + 1];
            if (STREQUAL(arg, arg_len, "--root")) {
                good = csane_collect_root(&options.files, path, arg_lens[i + 1],
                                          options.max_depth,
                                          &options.source_roots,
                                          &options.skip_dirs);
            } else if (STREQUAL(arg, arg_len, "--file")) {
                good = csane_collect_explicit(&options.files, path,
                                              arg_lens[i + 1]);
            } else if (STREQUAL(arg, arg_len, "--file-list")) {
                good = csane_collect_file_list(&options.files, path,
                                               arg_lens[i + 1]);
            }
            i += 1;
        } else if (arg[0] != '-') {
            struct stat st;
            if ((stat(arg, &st) == 0) && S_ISDIR(st.st_mode)) {
                good = csane_collect_root(&options.files, arg, arg_lens[i],
                                          options.max_depth,
                                          &options.source_roots,
                                          &options.skip_dirs);
            } else {
                good = csane_collect_explicit(&options.files, arg, arg_lens[i]);
            }
        }
        if (!good) {
            exit_status = 2;
            goto cleanup;
        }
    }
    if (!had_inputs
        && !csane_collect_root(&options.files, SL("."), options.max_depth,
                               &options.source_roots,
                               &options.skip_dirs)) {
        exit_status = 2;
        goto cleanup;
    }
    csane_paths_sort_unique(&options.files);
    csane_paths_sort_unique(&options.policy.cbase_roots);
    csane_paths_sort_unique(&options.policy.project_roots);
    csane_paths_sort_unique(&options.policy.function_annotations);
    csane_paths_sort_unique(&options.policy.never_names);
    csane_paths_sort_unique(&options.policy.cbase_names);
#if OS_UNIX
    (void)mkdir(".cache", 0700);
    (void)mkdir(".cache/csanecheck", 0700);
    graph.scan_cache_enabled = true;
#endif
    if (!csane_include_graph_build(&graph, &options.files)) {
        exit_status = 2;
        goto cleanup;
    }
#if OS_UNIX
    cache_fingerprint = csane_cache_fingerprint(argc, argv, &options.policy);
#endif
    for (int32 file_i =
        0; file_i < strflex16_list_len(&options.files.strings); file_i += 1) {
        int32 in_result_analyze;
        StrFlex16 *entry = options.files.strings.items[file_i];
        char *path = entry->data;
        int32 include_node;
        CsaneForeignQuery *foreign_queries = NULL;
#if OS_UNIX
        CsaneCacheRecord record = {
            .magic = UINT64_C(0x4353414e45434134),
            .fingerprint = cache_fingerprint,
        };
        uint64 path_hash;
        char cache_name[128];
        bool cacheable;
        int32 ext = 0;
        FILE *capture = NULL;
        int saved_stdout = -1;
        CsaneStats before;
#endif

        if (!csane_policy_selected(&options.policy, path, entry->len,
                                   options.filter, options.filter_len)) {
            continue;
        }
        include_node = csane_include_graph_find(&graph, path);
#if OS_UNIX
        path_hash = csane_cache_hash(UINT64_C(14695981039346656037),
                                     path, entry->len);
        if (options.color) {
            path_hash = csane_cache_hash(path_hash, SL("ansi"));
        }
        SNPRINTF(cache_name, ".cache/csanecheck/%016llx.bin", path_hash);
        cacheable = csane_cache_signature(path, &record);
        if (profile) {
            if (ENDS_WITH(path, entry->len, ".h")) {
                ext = 1;
            } else if (!ENDS_WITH(path, entry->len, ".c")) {
                ext = 2;
            }
            work[ext].selected += 1;
        }
        if (cacheable) {
            enum CsaneCacheResult read_result =
                csane_cache_read(cache_name, &record, &graph, include_node,
                                 &stats, &status);

            if (profile) {
                work[ext].reads[read_result] += 1;
            }
            if (read_result == CSANE_CACHE_HIT) {
                if (profile) {
                    work[ext].replayed_bytes += (int64)record.source_size;
                }
                if (status > exit_status) {
                    exit_status = status;
                }
                continue;
            }
        }
        capture = cacheable ? tmpfile() : NULL;
        before = stats;
        if (capture != NULL) {
            fflush(stdout);
            saved_stdout = dup(STDOUT_FILENO);
            if (saved_stdout < 0
                || dup2(fileno(capture), STDOUT_FILENO) < 0) {
                if (saved_stdout >= 0) {
                    close(saved_stdout);
                }
                fclose(capture);
                capture = NULL;
            }
        }
#endif
        do {
            char *in_path = path;
            int32 in_path_len = entry->len;
            CsaneOptions *in_options = &options;
            CsaneStats *in_stats = &stats;

            char *source = NULL;
            int32 len = -1;
            bool borrowed_source = false;
            bool borrowed_tokens = false;
            bool borrowed_pp = false;
            Tokenization tokens = {0};
            CPreprocAnalysis pp = {0};
            CsaneRegions regions = {0};
            CsaneTopLevels toplevel = {0};
            CsaneStatements statements = {0};
            CsaneTypeHints type_hints = {0};
            CsaneFile file;
            bool pp_ok = false;
            CsaneCoverage coverage;
            int32 violations;
            int32 structural_issues;
            int32 issues;
            CsaneRuleCounts totals = {0};
            int32 incomplete = 0;

            if (include_node >= 0 && graph.nodes[include_node].source) {
                CsaneIncludeNode *gnode = &graph.nodes[include_node];
#if OS_UNIX
                if (cacheable && gnode->signature_valid
                    && gnode->source_size == record.source_size
                    && gnode->source_mtime == record.source_mtime
                    && gnode->source_ctime == record.source_ctime) {
                    source = gnode->source;
                    len = gnode->source_len;
                    borrowed_source = true;
                    if (gnode->has_tokens) {
                        tokens = gnode->tokens;
                        gnode->tokens = (Tokenization){0};
                        gnode->has_tokens = false;
                        borrowed_tokens = true;
                        if (gnode->has_pp) {
                            pp = gnode->pp;
                            pp.tokenization = &tokens;
                            pp_ok = gnode->pp_ok;
                            gnode->pp = (CPreprocAnalysis){0};
                            gnode->has_pp = false;
                            borrowed_pp = true;
                        }
                    }
                }
#else
                source = gnode->source;
                len = gnode->source_len;
                borrowed_source = true;
                if (gnode->has_tokens) {
                    tokens = gnode->tokens;
                    gnode->tokens = (Tokenization){0};
                    gnode->has_tokens = false;
                    borrowed_tokens = true;
                    if (gnode->has_pp) {
                        pp = gnode->pp;
                        pp.tokenization = &tokens;
                        pp_ok = gnode->pp_ok;
                        gnode->pp = (CPreprocAnalysis){0};
                        gnode->has_pp = false;
                        borrowed_pp = true;
                    }
                }
#endif
            }
            if (!borrowed_source) {
                len = read_entire_file(in_path, &source);
            }
            if (len < 0) {
                in_result_analyze = 2;
                break;
            }
#if OS_UNIX
            if (profile) {
                work[ext].analyzed_bytes += len;
            }
#endif
            if (!borrowed_tokens) {
                tokens = tokenize(source, len);
            }
            file = (CsaneFile){
                .path = in_path,
                .path_len = in_path_len,
                .tokens = &tokens,
                .preprocessor = &pp,
                .policy = &in_options->policy,
                .include_graph = &graph,
                .include_node = include_node,
                .foreign_queries = &foreign_queries,
                .color = in_options->color,
            };
            csane_rules_prepare(&file);
            /* Source checks are independent of preprocessing and syntax
             * parsing. */
            csane_rules_run(&file, CSANE_PASS_SOURCE);
            if (csane_tokens_fold_stringify(&tokens,
                                            borrowed_pp ? &pp : NULL)) {
                borrowed_pp = false;
            }
            if (!borrowed_pp) {
                pp_ok = c_preprocessor_analysis_init(&pp, &tokens);
            }
            if (!csane_regions_init(&regions, &tokens, &pp)) {
                error2("%.*s: unable to initialize source regions\n",
                       in_path_len, in_path);
                c_preprocessor_analysis_free(&pp);
                free_tokenization(&tokens);
                if (!borrowed_source) {
                    free2(source, len + 1);
                }
                in_result_analyze = 2;
                break;
            }
            if (!csane_toplevel_init(&toplevel, &regions)) {
                error2("%.*s: unable to initialize top-level regions\n",
                       in_path_len, in_path);
                csane_regions_free(&regions);
                c_preprocessor_analysis_free(&pp);
                free_tokenization(&tokens);
                if (!borrowed_source) {
                    free2(source, len + 1);
                }
                in_result_analyze = 2;
                break;
            }
            if (!csane_statements_init(&statements, &toplevel)) {
                error2("%.*s: unable to initialize function statements\n",
                       in_path_len, in_path);
                csane_toplevel_free(&toplevel);
                csane_regions_free(&regions);
                c_preprocessor_analysis_free(&pp);
                free_tokenization(&tokens);
                if (!borrowed_source) {
                    free2(source, len + 1);
                }
                in_result_analyze = 2;
                break;
            }
            csane_type_hints_init(&type_hints, &regions);
            file.statements = &statements;
            file.type_hints = &type_hints;
            file.preprocessor_ok = pp_ok;
            file.regions = &regions;
            file.toplevel = &toplevel;
            csane_layout_idx_init(&file);
            csane_rules_run(&file, CSANE_PASS_TOKEN);
            coverage = csane_coverage_collect(&toplevel, &statements);
            violations = file.violations;
            structural_issues =
                coverage.opaque_externals + coverage.opaque_statements;
            issues = structural_issues + ARRAY_LEN(pp.issues);
            if (!pp_ok && ARRAY_LEN(pp.issues) == 0) {
                issues += 1;
            }
            in_stats->violations += violations;
            in_stats->declarations += coverage.declarations;
            in_stats->function_decls += coverage.function_decls;
            in_stats->function_defs += coverage.function_defs;
            in_stats->statements += coverage.statements;
            in_stats->opaque_statements += coverage.opaque_statements;
            in_stats->opaque_externals += coverage.opaque_externals;

            if (in_options->coverage) {
                fmt_printf("coverage file=%.*s declarations=%d ",
                           in_path_len, in_path, coverage.declarations);
                fmt_printf("function_decls=%d ", coverage.function_decls);
                fmt_printf("function_defs=%d statements=%d ",
                           coverage.function_defs, coverage.statements);
                fmt_printf("opaque_statements=%d opaque_externals=%d ",
                           coverage.opaque_statements,
                           coverage.opaque_externals);
                fmt_printf("structural_issues=%d preprocessor_issues=%d\n",
                           structural_issues, ARRAY_LEN(pp.issues));
            }
            if ((in_options->coverage || in_options->require_coverage)
                && structural_issues > 0) {
                csane_coverage_report_structural(in_path, in_path_len, &tokens,
                                                 &toplevel, &statements);
            }
            if (in_options->coverage || in_options->rule_coverage
                || in_options->require_coverage) {
                incomplete =
                    csane_rules_incomplete(&file, in_options->rule_coverage,
                                           in_options->rule_coverage
                                           || in_options->require_coverage,
                                           &totals);
            }
            if (in_options->coverage) {
                fmt_printf("coverage_layers file=%.*s eligible=%d checked=%d "
                           "excluded=%d unresolved=%d\n",
                           in_path_len, in_path, totals.eligible,
                           totals.checked,
                           totals.excluded,
                           totals.unresolved);
            }
            if (in_options->require_coverage && incomplete > 0) {
                csane_print_location(in_path, in_path_len, 1, 1,
                                     in_options->color);
                fmt_printf(" error[COVERAGE-INCOMPLETE]: "
                           "%d required rule groups have unresolved targets\n",
                           incomplete);
            }

            in_stats->files += 1;
            in_stats->tokens += ARRAY_LEN(tokens.tokens);
            in_stats->externals += ARRAY_LEN(toplevel.items);
            in_stats->structural_issues += structural_issues;
            in_stats->preprocessor_issues += ARRAY_LEN(pp.issues);

            if (!pp_ok && ARRAY_LEN(pp.issues) == 0) {
                in_stats->preprocessor_issues += 1;
            }
            if (in_options->report_parse || in_options->strict_parse) {
                for (int32 i = 0; i < ARRAY_LEN(pp.issues); i += 1) {
                    int32 directive = pp.issues[i].directive_idx;
                    int32 token = -1;
                    if ((directive >= 0)
                        && (directive < ARRAY_LEN(pp.directives))) {
                        token = pp.directives[directive].hash_token;
                    }
                    csane_issue(in_path, in_path_len, &tokens, token,
                                "PP-STRUCTURE",
                                "invalid preprocessor structure",
                                in_options->color);
                }
                if (!pp_ok && ARRAY_LEN(pp.issues) == 0) {
                    csane_issue(in_path, in_path_len, &tokens, -1,
                                "PP-STRUCTURE", "preprocessor analysis failed",
                                in_options->color);
                }
                for (int32 i = 0; i < ARRAY_LEN(toplevel.items); i += 1) {
                    CsaneTopItem *item = &toplevel.items[i];
                    if (item->kind == CSANE_TOP_OPAQUE) {
                        csane_issue(in_path, in_path_len, &tokens,
                                    item->tokens.first,
                                    "STRUCTURE-OPAQUE",
                                    "unrecognized top-level construct",
                                    in_options->color);
                    }
                }
                for (int32 i = 0; i < ARRAY_LEN(statements.items); i += 1) {
                    CsaneStatement *stmt = &statements.items[i];
                    if (stmt->kind == CSANE_STMT_OPAQUE) {
                        csane_issue(in_path, in_path_len, &tokens,
                                    stmt->tokens.first,
                                    "STRUCTURE-OPAQUE",
                                    "unrecognized statement",
                                    in_options->color);
                    }
                }
            }

            csane_layout_idx_free(&file);
            csane_type_hints_free(&type_hints);
            csane_statements_free(&statements);
            csane_toplevel_free(&toplevel);
            csane_regions_free(&regions);
            c_preprocessor_analysis_free(&pp);
            free_tokenization(&tokens);
            if (!borrowed_source) {
                free2(source, len + 1);
            }

            if (violations > 0 || (in_options->strict_parse && issues > 0)
                || (in_options->require_coverage && incomplete > 0)) {
                in_result_analyze = 1;
                break;
            }
            in_result_analyze = 0;
        } while (false);
        status = in_result_analyze;
#if OS_UNIX
        if (capture != NULL) {
            long output_len;
            char buffer[4096];
            size_t count;
            CsaneCacheRecord after = {0};

            fflush(stdout);
            dup2(saved_stdout, STDOUT_FILENO);
            close(saved_stdout);
            output_len = ftell(capture);
            rewind(capture);
            while ((count = fread(buffer, 1, SIZEOF(buffer), capture)) > 0) {
                fwrite(buffer, 1, count, stdout);
            }
            if (status != 2 && BETWEEN(output_len, 0, 16*1024*1024)
                && csane_cache_signature(path, &after)
                && csane_cache_same_source(&after, &record)) {
                record.status = status;
                record.output_len = (uint32)output_len;
                record.delta = (CsaneStats){
                    .files = stats.files - before.files,
                    .tokens = stats.tokens - before.tokens,
                    .externals = stats.externals - before.externals,
                    .structural_issues = stats.structural_issues
                                         - before.structural_issues,
                    .preprocessor_issues = stats.preprocessor_issues
                                           - before.preprocessor_issues,
                    .violations = stats.violations - before.violations,
                    .declarations = stats.declarations - before.declarations,
                    .function_decls = stats.function_decls
                                             - before.function_decls,
                    .function_defs = stats.function_defs
                                            - before.function_defs,
                    .statements = stats.statements - before.statements,
                    .opaque_statements = stats.opaque_statements
                                         - before.opaque_statements,
                    .opaque_externals = stats.opaque_externals
                                        - before.opaque_externals,
                };
                if (csane_cache_write(cache_name, &record, capture,
                                      foreign_queries)
                    && profile) {
                    work[ext].written += 1;
                }
            }
            fclose(capture);
        }
#endif
        csane_foreign_queries_free(&foreign_queries);
        if (status > exit_status) {
            exit_status = status;
        }
    }
#if OS_UNIX
    if (profile) {
        char *extensions[] = {".c", ".h", "other"};
        int64 graph_bytes = 0;

        /* Each successfully read node is tokenized once before selection. */
        for (int32 i = 0; i < ARRAY_LEN(graph.nodes); i += 1) {
            graph_bytes += graph.nodes[i].source_len;
        }
        error2("profile graph_nodes=%d graph_tokenized_bytes=%lld "
               "scan_hits=%d scan_misses=%d scan_written=%d "
               "scan_name_loads=%d\n",
               ARRAY_LEN(graph.nodes), graph_bytes, graph.scan_hits,
               graph.scan_misses, graph.scan_written, graph.scan_name_loads);
        error2("profile foreign_ref_queries=%lld candidate_nodes=%lld "
               "name_comparisons=%lld\n",
               graph.ref_queries, graph.ref_candidate_nodes,
               graph.ref_name_comparisons);
        for (int32 i = 0; i < LENGTH(work); i += 1) {
            int32 *reads = work[i].reads;
            int32 eligible = 0;

            for (int32 j = 0; j < CSANE_CACHE_RESULT_COUNT; j += 1) {
                eligible += reads[j];
            }
            error2("profile ext=%s selected=%d selected_bytes=%lld "
                   "analysis_tokenized_bytes=%lld eligible=%d bypassed=%d "
                   "hits=%d absent=%d io=%d invalid=%d fingerprint=%d "
                   "source_changed=%d dependency=%d written=%d\n",
                   extensions[i], work[i].selected,
                   work[i].replayed_bytes + work[i].analyzed_bytes,
                   work[i].analyzed_bytes,
                   eligible, work[i].selected - eligible,
                   reads[CSANE_CACHE_HIT], reads[CSANE_CACHE_ABSENT],
                   reads[CSANE_CACHE_IO], reads[CSANE_CACHE_INVALID],
                   reads[CSANE_CACHE_FINGERPRINT], reads[CSANE_CACHE_SOURCE],
                   reads[CSANE_CACHE_DEPENDENCY],
                   work[i].written);
        }
    }
#endif
    if (options.statistics) {
        fmt_printf("statistics={\n");
        fmt_printf("    files=%d\n", stats.files);
        fmt_printf("    tokens=%lld\n", stats.tokens);
        fmt_printf("    externals=%lld\n", stats.externals);
        fmt_printf("    structural_issues=%lld\n", stats.structural_issues);
        fmt_printf("    preprocessor_issues=%lld\n", stats.preprocessor_issues);
        fmt_printf("    violations=%lld\n", stats.violations);
        fmt_printf("    declarations=%lld\n", stats.declarations);
        fmt_printf("    function_decls=%lld\n", stats.function_decls);
        fmt_printf("    function_defs=%lld\n", stats.function_defs);
        fmt_printf("    statements=%lld\n", stats.statements);
        fmt_printf("    opaque_statements=%lld\n", stats.opaque_statements);
        fmt_printf("    opaque_externals=%lld\n", stats.opaque_externals);
        fmt_printf("}\n");
    }
cleanup:
    csane_include_graph_free(&graph);
    free2(arg_lens, argc*SIZEOF(*arg_lens));

    if (stats.violations > 0) {
        fmt_printf("In order to understand and learn how to fix the problems "
                   "above, read cbase/c-guidelines.md and cbase/c-format.md\n");
        fmt_printf("There may be false positives."
                   " Start by fixing the true positives.\n");
        fmt_printf("If you think any of the findings are a false positive"
                   ", put them in a file called false-positives.txt"
                   ", and add an exception for it in cbase/csanecheck.conf.\n");
        fmt_printf("Findings: %lld\n", stats.violations);
    }

    csane_paths_free(&options.files);
    csane_paths_free(&options.source_roots);
    csane_paths_free(&options.skip_dirs);
    csane_policy_free(&options.policy);

    return exit_status;
}

#endif /* CSANECHECK_C */
