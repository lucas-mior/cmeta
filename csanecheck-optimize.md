# Optimizing csanecheck on the cystemas tree

An unchanged warm run still spends 71% of its sampled user cycles running rules. The first priority is to measure which files miss the cache and make unchanged C results safe to replay. For cold runs and edited files, start with two repeated searches visible in the profiles: the backward brace search in expression style and the identifier search across included files. Each can be removed without changing what the checker accepts.

## Baseline

The evidence is the cystemas `perf-csanecheck-runs/{cold,warm}.{flat,inclusive,callgraph}.txt` reports and their per-symbol annotations. The source inspected was cmeta revision `e305ed2`. Both recordings used `cycles:u`, report roughly 1K samples and report zero lost samples.

| Measurement | Cold | Warm |
|---|---:|---:|
| Estimated user cycles | 3,692,561,311 | 3,690,743,197 |
| Rule execution, inclusive | 71.42% | 71.17% |
| Layout, inclusive / self | 13.72% / 4.86% | 13.78% / 5.30% |
| Expression style, inclusive / self | 12.98% / 6.61% | 12.38% / 6.97% |
| Tokenization, inclusive | 13.17% | 12.22% |
| Include graph construction, inclusive | 8.55% | 8.59% |
| Foreign-reference lookup, inclusive / self | 4.27% / 2.75% | 4.64% / 3.40% |
| Token-view next, self | 3.67% | 4.26% |
| libc memcmp, self | 4.92% | 5.81% |

The warm estimate is 0.049% lower. One pair establishes a similar CPU profile, but cannot establish a timing improvement or a hit rate. The directory contains text reports, without wall times, cache counters or raw recordings. Inclusive rows overlap: graph construction calls the tokenizer, and rule execution includes layout, expression style and foreign-reference queries. Annotation percentages are local to one symbol.

## 1. Establish a reproducible baseline and count the work

In [csck.c](csanecheck/csck.c), discovery and include-graph construction precede file selection and result-cache lookup. The Unix cache explicitly excludes `.c` because a different source can change a static-function finding. A header cache hit can skip its rule passes while its graph scan has already been paid for. This ordering explains how the two profiles can look alike. The recordings alone cannot distinguish successful header hits from a fingerprint mismatch.

- Add opt-in counters for discovered graph nodes, selected files and bytes by extension, cache eligibility, hits, misses by reason, and records successfully written. Count bytes tokenized separately in graph scanning and rule analysis. Existing `--stats` includes replayed deltas, so its token total is not a measure of work performed this run. Keep profiling counters separate from cached diagnostics and stats.
- Benchmark the same executable, working directory, argv, policy, file set and color mode. In cystemas, record separate `PERF_OUT` prefixes with `PERF_CLEAR_CACHE=1` then `0`, and use `PERF_STAT=0` for these recordings. For repeat timings, bracket the checker invocation itself. The build wrapper sources a preflight and its optional repeated stat command runs after recording. Reset only the checker cache for each cold measurement and prime once for unchanged warm measurements. Keep the OS page-cache conditions comparable.
- Collect at least five paired observations per change: median and range of elapsed time and user cycles, plus peak RSS and cache size. Include one ordinary C edit and one included-file edit. Keep the executable identity stable within each pair because it participates in the cache key. Record the revision, build flags, checker arguments and corpus with the results.

On Unix, set `CSANECHECK_PROFILE=1` to print the work counters to stderr.
Each extension row partitions selected files into bypasses and eligible reads.
Eligible reads are partitioned into hits and the five miss reasons. Selected
bytes include replayed source sizes and bytes successfully read for analysis.
The graph byte count includes followed includes regardless of selection. A
warm hit contributes zero analysis-tokenized bytes. Capture counters from
the profiled checker separately from the build wrapper's preflight. Use
ordinary uninstrumented runs for timing comparisons.

For example, from the cystemas root, use fresh output prefixes for each revision and repetition. Set `CSANECHECK` to the candidate binary for both members of a pair.

```sh
PERF_STAT=0 PERF_CLEAR_CACHE=1 PERF_OUT=perf-csanecheck-runs/trial-01/cold ./build.sh perf-csanecheck
PERF_STAT=0 PERF_CLEAR_CACHE=0 PERF_OUT=perf-csanecheck-runs/trial-01/warm ./build.sh perf-csanecheck
```

**Decision.** If eligible headers miss, fix the demonstrated miss reason first. If they hit and C files account for most analyzed bytes, proceed to step 2. Keep cold-rule improvements independently measurable.

## 2. Make unchanged C results replayable

A per-source timestamp is insufficient. Both [csck_single_use.c](csanecheck/csck_single_use.c) and [csck_static_null.c](csanecheck/csck_static_null.c) consult foreign references. A consumer can start using a function without changing its definition. Two sources can also become members of the same translation unit when a third file starts including both.

Start with a conservative graph-wide dependency fingerprint. After building the graph, derive it in stable order from the discovered roots, node identities and source signatures, resolved targets, and conditional and unresolved edges. Retain the existing argv, executable, policy, color mode and per-file checks. Revalidate the inputs used to build the fingerprint before publishing reusable results, or decline to cache an unstable snapshot. Fail closed on missing identity or incomplete signature information. Bump the record format when its validity contract changes. This first version can invalidate all graph-dependent results on one edit and still eliminate most rule work on a fully unchanged tree. Narrow invalidation only if the edited-file benchmark warrants it.

Reuse the existing replay and atomic publication in [csck_cache.c](csanecheck/csck_cache.c). Preserve the path spelling in diagnostics, status, summary counts, coverage output, output-length checks, and the exclusions for analysis failures. Compare cold and warm output byte for byte. Extend the existing cache tests to cover an unchanged C hit, adding/removing a foreign use, a changed include through a header, a new root, a previously missing include appearing, and policy changes. Update the test that currently expects C files to produce zero records when the new dependency key is in place. [Cache replay tests](csanecheck/tests/test_findings_summary.py) and [cross-file regressions](csanecheck/tests/test_static_single_use.py).

**Acceptance.** Unchanged, eligible C files skip rule execution. After each edit, warm findings, ordering, status and statistics match a fresh analysis. Measure the residual warm graph cost before introducing another cache.

## 3. Reduce include-graph scans and foreign-reference queries

[csck_includes.c](csanecheck/csck_includes.c) reads each discovered physical file, tokenizes it, runs preprocessor analysis, retains its source and eligible identifier offsets, and frees its tokens. The later rule pass reads and tokenizes selected misses again. The graph also computes translation-unit memberships by walking from each C root. Preserve these memberships: sharing a header alone does not imply that two definitions can see each other.

1. **Index references in memory first.** Both annotations for `csane_include_graph_foreign_reference` put the largest samples in the per-node name loop and length check. Build a spelling-to-distinct-node index from the identifiers already accepted by `csane_include_graph_scan`. Resolve the owner node once per analyzed file. Query the posting list, exclude the definition itself, and intersect existing sorted unit memberships. Handle unresolved sources sharing an owner's unit independently of name matches. Preserve the conservative result for an unknown owner, device/inode alias handling, token exclusions for members and tags, and exact byte comparison on a hash match. Count candidate nodes and identifier comparisons per query. [Graph tests](csanecheck/tests/test_static_include_graph.py).
2. **Then consider persistent scan summaries.** If the graph dominates the new warm profile, cache each unchanged file's lexical include requests, conditional flags, uncertainty and eligible identifier spellings. Resolve requests against the current filesystem and rebuild memberships from today's roots. Include missing-to-present transitions and path aliases in validation. Reuse the scan summaries for the graph fingerprint. Storing spellings requires owned bytes or validated source offsets. Measure added disk I/O and peak RSS against the tokenize/preprocess calls removed.
3. On cold runs, measure whether reusing the graph's source buffer for analysis pays off before retaining whole token streams. Rule processing folds stringify invocations after its source pass, whereas graph scanning uses the original tokens. Keep those views and their lifetimes distinct. Cap retained intermediate data if peak RSS rises appreciably.

## 4. Remove repeated expression and policy searches

In [csck_expression_style.c](csanecheck/csck_expression_style.c), selected calls outside conditional branches scan backward for an earlier unmatched opening brace. With many assertions in a long file this repeatedly visits the same prefix. The warm annotation places 9.47% of this symbol's sampled period on the decrement and 9.05% on a loop branch; the cold annotation points to the same loop. This is a small, independently shippable cold-path change.

- Compute the earliest unmatched opening brace in the full token view once, using the same delimiter predicate. Replace the backward search with a range/position check only where the original full-view guard applies. Preserve macro-replacement ranges, branch-local delimiter matching, and the existing whitelist of calls. Compare diagnostics on malformed braces, stringify macros and conditional alternatives. Track backward tokens visited on a large assertion-heavy source.
- The matrix-accessor cast check accounts for 3.14% cold and 2.69% warm inclusive. Its policy lookup alone accounts for 2.60% and 1.99% on that stack. [csck_matrix_index.c](csanecheck/csck_matrix_index.c) splits invocation arguments and [csck_config.c](csanecheck/csck_config.c) evaluates rule ID, path regex and macro-name regex repeatedly. Filter exemptions by rule and path once per physical file, then reuse the result for repeated callee spellings. Preserve arbitrary configured macro names, regex semantics and the preprocessor-defined accessor path. Delay splitting arguments until a candidate needs them where equivalent. Verify the configured-accessor cases in [test_accessor_int64_cast.py](csanecheck/tests/test_accessor_int64_cast.py).

## 5. Reuse layout classifications and token-view indexes

Start with `csane_layout_function_header_close` in [csck_layout.c](csanecheck/csck_layout.c). It scans the top-level item list to answer whether a closing token lies inside a function header. The relevant item-kind check appears in both layout annotations. The file already builds `layout_top_idx`. Check its handling of overlapping items and header boundaries, then replace the scan with indexed membership. If a single indexed item cannot represent the old “any matching header” predicate, populate a dedicated membership bit during the existing index construction. Next measure repeated `csane_layout_classify` calls through `csane_layout_prefix_unary`; reuse classifications only for identical contexts. Preserve diagnostic emission order. [Layout regressions](csanecheck/tests/test_layout.py).

For token traversal, distinguish full, contiguous clipped, and disjoint branch views. [csck_tokens.c](csanecheck/csck_tokens.c) already uses significant-token indexes for contiguous ranges, special-cases two-part paths, and binary-searches larger paths. Count each path shape and repeated neighbor lookups at the hot callers. Try carrying the next index in a sequential loop before adding another per-token array. Test clipped boundaries, disjoint alternatives, unbalanced delimiters and exclusion of tokens outside the view. [Token-view tests](csanecheck/tests/token_utils_test.c).

## 6. Reprofile shared cmeta work before changing its representation

[tokenize_with_flags](meta_tokenize.c) emits tokens and builds significant-neighbor and delimiter indexes. [Preprocessor analysis](meta_preproc_analysis.c) then consumes the tokenization. The significant-index builder alone costs 2.89% cold and 2.70% warm **self**; delimiter construction costs 1.77% and 2.39%. First count builds remaining after steps 2–3. Check the number rebuilt by `csane_tokens_fold_stringify`, which correctly rebuilds both indexes only when folding changes the stream.

If these passes still matter, prototype filling the previous-significant index during an existing forward traversal, retaining the backward fill for next-significant. Compare allocations, bytes touched and cycles per input token against the current simple sequential loops. Preserve end sentinels, trivia, byte offsets, preprocessor boundaries and malformed-delimiter recovery across cmeta consumers. A graph-only tokenization mode is worth considering only after identifying exactly which indexes its preprocessor calls require. The libc `memcmp` samples span multiple callers; measure them again after removing redundant searches before changing a shared primitive.

## Release checks and stopping point

Run the cmeta tokenizer and preprocessor tests for shared changes and the [csanecheck regression suite](csanecheck/tests/README.md) for each checker change. Compare baseline and candidate on the captured cystemas workload, including a corpus with findings, strict parse failures, rule coverage, and both plain and colored output. Compare stdout, stderr and exit status under equivalent invocations. Report unchanged-warm, edited-warm and cold measurements separately. Land each optimization independently when the end-to-end improvement exceeds the observed run-to-run spread and the memory cost is acceptable. Reorder the remaining work from the new profiles.
