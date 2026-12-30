// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSANECHECK_H)
#define CSANECHECK_H

#include "cbase.h"
#include "meta.h"
#include "csck_regions.h"
#include "csck_toplevel.h"
#include "csck_classify.h"
#include "csck_type_hints.h"
#if OS_UNIX
#include <regex.h>
#endif

typedef struct CsanePaths {
    StrFlex16List strings;
} CsanePaths;

typedef struct CsanePattern {
#if OS_UNIX
    regex_t compiled;
    regex_t function_compiled;
#endif
    char *rule_id;
    char *literal;
    int32 rule_id_len;
    int32 literal_len;
    bool literal_anchored;
    bool has_function;
    int32 columns;
} CsanePattern;

typedef struct CsanePatterns {
    CsanePattern *items;
} CsanePatterns;

/* Leading function parameters, with '|' marking where the first line break
 * must be when the parameters do not fit on a single line. */
typedef struct CsaneParamBreak {
    Tokenization pattern;
    String message;
} CsaneParamBreak;

/* Parameters matching the pattern, whose '?' matches one of the names, are
 * written two per line and apart from other groups. */
typedef struct CsaneParamPair {
    CsanePatterns names;
    Tokenization pattern;
} CsaneParamPair;

/* A token forbidden below some directories. The deepest listed directory
 * containing the source decides. All directories are resolved paths. */
typedef struct CsaneForbiddenWord {
    char *word;
    int32 word_len;
    CsanePaths forbidden;
    CsanePaths allowed;
    String message;
} CsaneForbiddenWord;

/* A line matching 'before' must be separated by an empty line from a next line
 * matching 'after'. Each side holds a single regex. */
typedef struct CsaneLineSeparation {
    CsanePatterns before;
    CsanePatterns after;
    String message;
} CsaneLineSeparation;

typedef struct CsanePolicy {
    CsanePaths function_annotations;
    CsanePaths never_names;
    CsanePaths cbase_names;
    CsanePaths cbase_roots;
    CsanePaths project_roots;
    CsanePaths configs;
    CsanePatterns excludes;
    CsanePatterns no_columns;
    CsanePatterns column_overrides;
    CsanePatterns rule_exemptions;
    CsanePatterns macro_exemptions;
    CsanePatterns typedef_exemptions;
    CsaneParamBreak *param_breaks;
    CsaneParamPair *param_pairs;
    CsanePatterns pair_ends;
    CsaneForbiddenWord *forbidden_words;
    CsaneLineSeparation *line_separations;
    CsanePatterns zero_equalities;
    int32 default_columns;
    bool skip_project_config;
} CsanePolicy;

typedef struct CsaneOptions {
    CsanePaths files;
    CsanePaths source_roots;
    CsanePaths skip_dirs;
    CsanePolicy policy;
    char *filter;
    int32 filter_len;
    int32 max_depth;
    bool report_parse;
    bool strict_parse;
    bool require_coverage;
    bool statistics;
    bool coverage;
    bool rule_coverage;
    bool color;
} CsaneOptions;

/* Counts describe local source structures, never translation-unit AST nodes. */
typedef struct CsaneCoverage {
    int32 declarations;
    int32 function_decls;
    int32 function_defs;
    int32 statements;
    int32 opaque_statements;
    int32 opaque_externals;
} CsaneCoverage;

/* Coverage targets are scoped to the construct a rule actually inspects.
 * A malformed construct is counted as unresolved only for affected rules.
 */
enum CsaneCoverageState {
    CSANE_COVERAGE_CHECKED = 1,
    CSANE_COVERAGE_EXCLUDED,
    CSANE_COVERAGE_UNRESOLVED,
};

typedef struct CsaneRuleCounts {
    int32 eligible;
    int32 checked;
    int32 excluded;
    int32 unresolved;
} CsaneRuleCounts;

enum CsaneTargetKind {
    CSANE_TARGET_LINES = 1,
    CSANE_TARGET_DIRECTIVES,
    CSANE_TARGET_SIZEOF,
    CSANE_TARGET_APIS,
    CSANE_TARGET_STYLE_CALLS,
    CSANE_TARGET_ASSIGNMENTS,
    CSANE_TARGET_DECLARATIONS,
    CSANE_TARGET_STATEMENTS,
    CSANE_TARGET_FUNCTIONS,
    CSANE_TARGET_CALLS,
    CSANE_TARGET_OPERATORS,
    CSANE_TARGET_DECL_ONE,
    CSANE_TARGET_STRUCT_MEMBERS,
    CSANE_TARGET_FUNC_HEADERS,
    CSANE_TARGET_STATIC_SINGLE_USE,
    CSANE_TARGET_CONTROL,
    CSANE_TARGET_STYLE_STATUS,
    CSANE_TARGET_CALL_WRAP,
    CSANE_TARGET_ASSIGN_WRAP,
    CSANE_TARGET_STRING_LITERALS,
};

enum CsanePass {
    CSANE_PASS_SOURCE = 0,
    CSANE_PASS_TOKEN,
};

typedef struct CsaneStats {
    int32 files;
    int64 tokens;
    int64 externals;
    int64 structural_issues;
    int64 preprocessor_issues;
    int64 violations;
    int64 declarations;
    int64 function_decls;
    int64 function_defs;
    int64 statements;
    int64 opaque_statements;
    int64 opaque_externals;
} CsaneStats;

/* Cache entries are private to one invocation's checker and policy state.
 * A failed cache operation simply falls back to normal analysis.
 */
#if OS_UNIX
enum CsaneCacheResult {
    CSANE_CACHE_HIT,
    CSANE_CACHE_ABSENT,
    CSANE_CACHE_IO,
    CSANE_CACHE_INVALID,
    CSANE_CACHE_FINGERPRINT,
    CSANE_CACHE_SOURCE,
    CSANE_CACHE_DEPENDENCY,
    CSANE_CACHE_RESULT_COUNT,
};

typedef struct CsaneCacheRecord {
    uint64 magic;
    uint64 fingerprint;
    uint64 source_size;
    uint64 source_mtime;
    uint64 source_ctime;
    uint64 source_device;
    uint64 source_inode;
    CsaneStats delta;
    int32 status;
    uint32 output_len;
    uint32 query_count; /* Foreign-reference queries follow the output. */
    uint32 query_bytes;
} CsaneCacheRecord;
#endif

/* Rules may depend on other files only through these questions. An unchanged
 * source with unchanged answers therefore has an unchanged result. */
typedef struct CsaneForeignQuery {
    char *name; /* Owned: outlives the source buffer. */
    int32 name_len;
    bool answer;
} CsaneForeignQuery;

/* A rule can examine any layer independently of successful AST parsing.
 * Every reference is borrowed and valid only during its source-file check.
 */
typedef struct CsaneFile {
    char *path;
    int32 path_len;
    Tokenization *tokens;
    CPreprocAnalysis *preprocessor;
    CsaneRegions *regions;
    CsaneTopLevels *toplevel;
    CsaneStatements *statements;
    int32 *layout_statement_idx; /* Candidate per token; -2 is overlap. */
    int32 *layout_top_idx; /* Candidate top-level header per token. */
    CsaneTypeHints *type_hints;
    int32 violations;
    int32 column_limit;
    bool in_cbase;
    bool is_ryu;
    bool preprocessor_ok;
    bool color;
    CsanePolicy *policy;
    struct CsaneIncludeGraph *include_graph;
    int32 include_node;
    CsaneForeignQuery **foreign_queries; /* Log of the queries made. */
} CsaneFile;

/* Physical source files are identified by device/inode when available.
 * The inclusion graph records possible preprocessing paths, not a selected
 * configuration. Conditional includes are never silently discarded. */
typedef struct CsaneIncludeEdge {
    int32 target; /* -1 if a quoted inclusion could not be resolved. */
    bool conditional;
    bool unresolved;
} CsaneIncludeEdge;

typedef struct CsaneIncludeName {
    int32 offset;
    int32 len;
} CsaneIncludeName;

typedef struct CsaneIncludeNode {
    char *path;
    char *source;
    int32 path_len;
    int32 source_len;
    uint64 device;
    uint64 inode;
    CsaneIncludeEdge *edges;
    CsaneIncludeName *names;
    int32 *units; /* Possible containing .c translation-unit roots. */
    Tokenization tokens;
    CPreprocAnalysis pp;
    bool has_tokens;
    bool has_pp;
    bool pp_ok;
#if OS_UNIX
    uint64 source_size;
    uint64 source_mtime;
    uint64 source_ctime;
    bool signature_valid;
    bool scan_cached;
    uint32 scan_name_count;
    uint32 scan_name_bytes;
    uint32 scan_name_offset;
    char *scan_name_blob;
#endif
    bool unresolved_source;
    bool unit_has_unresolved;
    bool identity_valid;
    bool scanned;
    bool uncertain; /* Missing files, macro includes, malformed directives. */
} CsaneIncludeNode;

typedef struct CsaneIncludePosting {
    int32 node;
    int32 next;
} CsaneIncludePosting;

typedef struct CsaneIncludeNameEntry {
    uint64 hash;
    char *text;
    int32 len;
    int32 head;
    int32 last_node;
} CsaneIncludeNameEntry;

typedef struct CsaneIncludeGraph {
    CsaneIncludeNode *nodes;
    CsaneIncludeNameEntry *name_table;
    int32 name_table_cap;
    int32 name_table_count;
    CsaneIncludePosting *postings;
    bool index_built;
    bool scan_cache_enabled;
    bool scan_load_failed;
    uint64 scan_exe_fingerprint;
    int32 scan_hits;
    int32 scan_misses;
    int32 scan_written;
    int32 scan_name_loads;
    int64 ref_queries;
    int64 ref_candidate_nodes;
    int64 ref_name_comparisons;
} CsaneIncludeGraph;

typedef struct CsaneIncludeReachability {
    bool reachable;
    bool unconditional;
    bool uncertain;
} CsaneIncludeReachability;

typedef struct CsaneRule {
    char *id;
    int32 id_len;
    void (*check)(CsaneFile *);
    enum CsanePass pass;
    enum CsaneTargetKind target;
    bool include_fixtures;
} CsaneRule;

bool csane_policy_init(CsanePolicy *);
void csane_policy_free(CsanePolicy *);
bool csane_policy_config(CsanePolicy *, char *, int32);
bool csane_policy_add_regex(CsanePatterns *, char *text, int32 text_len,
                            char *id, int32 id_len,
                            char *function, int32 function_len, int32 columns);
bool csane_policy_add_root(CsanePolicy *, char *, int32);
bool csane_policy_project(CsanePolicy *, char *, int32);
bool csane_policy_source(CsanePolicy *, char *, int32);
bool csane_policy_in_cbase(CsanePolicy *, char *, int32);
bool csane_policy_in_ryu(CsanePolicy *, char *, int32);
bool csane_policy_match(CsanePatterns *, char *, int32);
bool csane_policy_rule_allowed(CsanePolicy *, char *path, int32 path_len,
                               char *rule_id, int32 rule_id_len, Token *);
bool csane_policy_macro_allowed(CsanePolicy *, char *path, int32 path_len,
                                char *rule_id, int32 rule_len, Token *);
bool csane_policy_typedef_allowed(CsanePolicy *, char *path, int32 path_len,
                                  char *rule_id, int32 rule_id_len, Token *);
bool csane_policy_word_forbidden(CsaneForbiddenWord *, char *, int32);
int32 csane_policy_columns(CsanePolicy *, char *, int32);
bool csane_policy_filter(char *path, int32 path_len,
                         char *filter, int32 filter_len);
bool csane_policy_selected(CsanePolicy *, char *path, int32 path_len,
                           char *filter, int32 filter_len);
CsaneCoverage csane_coverage_collect(CsaneTopLevels *, CsaneStatements *);
void csane_coverage_report_structural(char *, int32, Tokenization *,
                                      CsaneTopLevels *, CsaneStatements *);
bool csane_declarations_variable_statement(CsaneFile *, CsaneStatement *);
void csane_declarations_check(CsaneFile *);
void csane_declarations_postponed_check(CsaneFile *);
void csane_member_order_check(CsaneFile *);
void csane_declarations_headers(CsaneFile *);
void csane_single_use_check(CsaneFile *);
void csane_calls_strlen_check(CsaneFile *);
void csane_static_null_check(CsaneFile *);
void csane_control_check(CsaneFile *);
void csane_control_final_do_check(CsaneFile *);
void csane_control_conditional_do_check(CsaneFile *);
void csane_pointer_check(CsaneFile *);
void csane_bounds_check(CsaneFile *);
void csane_bounds_clamp_check(CsaneFile *);
void csane_status_check(CsaneFile *);
void csane_status_scope_check(CsaneFile *);
void csane_expression_style_check(CsaneFile *);
void csane_member_depth_check(CsaneFile *);
void csane_matrix_idx_check(CsaneFile *);
void csane_matrix_accessor_int64_cast_check(CsaneFile *, CsaneTokenView *,
                                            int32 name, int32 open);
/* Shared, local operator classification for diagnostics and coverage.
 * DECLARATOR is shallow syntactic evidence only; unresolved syntax remains
 * distinct from recognized non-operator uses. */
enum CsaneLayoutOperator {
    CSANE_LAYOUT_SKIP = 0,
    CSANE_LAYOUT_DECLARATOR,
    CSANE_LAYOUT_MULTIPLY,
    CSANE_LAYOUT_BINARY,
    CSANE_LAYOUT_ASSIGN,
    CSANE_LAYOUT_UNRESOLVED,
};
enum CsaneApiUse {
    CSANE_API_NOT_CALL = 0,
    CSANE_API_DIRECT_CALL,
    CSANE_API_UNRESOLVED,
};
enum CsaneApiUse csane_api_classify(CsaneFile *, int32);
enum CsaneLayoutOperator csane_layout_classify(CsaneFile *, int32);
bool csane_layout_cast(CsaneFile *, CsaneTokenView *, int32);
void csane_layout_idx_init(CsaneFile *);
void csane_layout_idx_free(CsaneFile *);
void csane_layout_check(CsaneFile *);
bool csane_string_literal_token(Token *);
void csane_string_literals_check(CsaneFile *);
void csane_layout_assignment_check(CsaneFile *);
bool csane_calls_code(CsaneFile *, int32);
bool csane_calls_generated(char *, int32);
SourceLocation csane_calls_location(CsaneFile *, int32);
void csane_calls_token_check(CsaneFile *);
void csane_wrap_check(CsaneFile *);
void csane_wrap_call_check(CsaneFile *);
int32 csane_wrap_flat_length(char *, int32 start, int32 end, int32 max_width);
bool csane_wrap_safe(CsaneFile *, int32 first, int32 last, bool);
void csane_rules_prepare(CsaneFile *);
void csane_rules_run(CsaneFile *, enum CsanePass);
int32 csane_rules_incomplete(CsaneFile *, bool report, bool report_unresolved,
                             CsaneRuleCounts *);
CsaneRuleCounts csane_coverage_rule(CsaneFile *, enum CsaneTargetKind,
                                    char *, int32, bool);
bool csane_token_name_in(Token *, CsanePaths *);
void csane_print_location(char *, int32 path_len, int32 line, int32 column,
                          bool);
void csane_rule_issue(CsaneFile *, int32 offset, char *code, int32 code_len,
                      char *message);

bool csane_include_graph_build(CsaneIncludeGraph *, CsanePaths *);
void csane_include_graph_free(CsaneIncludeGraph *);
void csane_declared_names(Tokenization *, CPreprocAnalysis *,
                          CsaneIncludeName **);
int32 csane_include_graph_find(CsaneIncludeGraph *, char *);
CsaneIncludeReachability csane_include_graph_reach(CsaneIncludeGraph *,
                                                   int32 from, int32 to);
bool csane_include_graph_foreign_reference(CsaneIncludeGraph *, char *path,
                                           char *name, int32);
bool csane_file_foreign_ref(CsaneFile *, char *, int32);
void csane_foreign_queries_free(CsaneForeignQuery **);
bool csane_graph_foreign_ref(CsaneIncludeGraph *, int32 definition, char *,
                             int32 name_len);

bool csane_paths_add(CsanePaths *, char *, int32);
void csane_paths_sort_unique(CsanePaths *);
void csane_paths_free(CsanePaths *);
bool csane_source_allowed(char *, int32);
bool csane_discovery_defaults(CsanePaths *roots, CsanePaths *skip_dirs);
bool csane_collect_root(CsanePaths *paths, char *, int32 root_len,
                        int32 max_depth, CsanePaths *source_roots,
                        CsanePaths *skip_dirs);
bool csane_collect_explicit(CsanePaths *, char *, int32);
bool csane_collect_file_list(CsanePaths *, char *, int32);
#if OS_UNIX
uint64 csane_cache_hash(uint64, char *, int64);
uint64 csane_cache_fingerprint(int32, char **, CsanePolicy *);
bool csane_cache_signature(char *, CsaneCacheRecord *);
bool csane_cache_same_source(CsaneCacheRecord *left, CsaneCacheRecord *right);
enum CsaneCacheResult csane_cache_read(char *, CsaneCacheRecord *,
                                       CsaneIncludeGraph *, int32,
                                       CsaneStats *, int32 *);
bool csane_cache_write(char *, CsaneCacheRecord *, FILE *, CsaneForeignQuery *);
#endif
int32 csane_run(int32, char **);

#endif /* CSANECHECK_H */
