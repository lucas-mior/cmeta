# `cdepends` Workflow Optimization Plan

## Root-Cause Diagnosis

Analysis of `cystemas/build.sh`, `cbase/common.sh`, `cmeta/cdepends/main.c`, and the `cmeta` preprocessor modules (`meta_preproc_eval.c`, `meta_preproc_analysis.c`, `meta_tokenize.c`) reveals two compounding classes of bottlenecks: shell-side bugs causing massive redundant work, and algorithmic/architectural costs inside `cdepends` and `cmeta`.

### Observed Baseline (`CC=tcc ./build.sh test`)

- `cdepends --version`: invoked **23 times** (~2–5 ms each).
- `cy-meta-cbase/tcc/*.o`: 22 objects, ~13–26 ms each.
- `cy-meta-cbase/cc/*.o`: 22 objects, **240–1,300 ms each** (`fs.o` ~730 ms, `memory.o` ~1,260 ms, `ryu.o` ~1,300 ms).
- `bin/cy_meta_main`: ~195–202 ms per check, **checked and rebuilt twice** on every `build.sh test` invocation.
- `cy-meta-cbase/tcc` + `cy-meta-cbase/cc` + `cy_meta_main`: entire sequence ran **2–3 times** per `build.sh test`.
- `cdepends discover` on `./tests/*.c ./src/*.c` (79 roots): **3.92 s per pass**, running **2 passes** (~7.8 s) even on warm no-op builds.

### Specific Root Causes

1. **`cc` has no compiler profile match (15×–80× slowdown on `cc/*.o`)**
   - `build.sh` calls `prepare_cy_meta_cbase_archive cc`, passing literal `cc`.
   - `common_cdepends_compiler_profile` in `cbase/common.sh` only matches `*tcc*`, `cl`/`*clang-cl*`, `*clang*`/`*"zig cc"*`, and `*gcc*`/`*g++*`. Literal `cc` returns empty, so `--compiler` is omitted.
   - Without `--compiler`, `__GNUC__`, `__clang__`, `__TINYC__`, `_MSC_VER`, and `__INCLUDE_LEVEL__` are all unseeded and default to `C_MACRO_UNKNOWN` (`meta_preproc_eval.c`).
   - Every `#if defined(__INCLUDE_LEVEL__) && (__INCLUDE_LEVEL__ == 0)` in `minmax.c`, `xenums.c`, and `hash.c` forks into the `TESTING_*=1` branch, defining `CBASE_IMPLEMENT` and pulling the entire 56-file `cbase` implementation into every `.o` check, while every compiler `#if` forks and runs $O(M^2)$ `pp_join` over hundreds of macros.
   - Measured impact on `cbase/ryu.c`: **1.04 s (56 files)** without `--compiler` vs **0.05 s / 0.01 s CPU (31 files)** with `--compiler gcc`. On `cbase/memory.c`: **0.98 s (56 files)** vs **<0.01 s (22 files)**.

2. **`compile_meta_tool` runs 2–3× per build and thrashes `bin/cy_meta_main`**
   - `build.sh` calls `compile_meta_tool` unconditionally at top level (before `case "$mode"`).
   - `test)` then appends `-DCYSTEMAS_IMPLEMENT=1` to `CPPFLAGS` and calls `compile_meta_tool` again. Because `meta_cppflags="$CPPFLAGS"` is passed as `--key`, the key alternates between the two calls, causing `bin/cy_meta_main` to be stale and rebuilt twice on every `build.sh test`.
   - `generate_meta_headers` then calls `compile_meta_tool` a third time.
   - `build.sh test` also calls `common_test` twice, invoking `common_test_prepare_cbase_archive` (23 checks) twice with identical flags, and `debug` mode invokes `prepare_cy_meta_cbase_archive "$CC"` again after `prepare_cy_meta_cbase_archives`.

3. **`common_cdepends_resolve` runs inside `( ... ) &` background subshells**
   - In `prepare_cy_meta_cbase_archive` (`build.sh`), `common_build_incremental_binary` (`cbase/common.sh`), and `common_test_prepare_cbase_archive` (`cbase/common.sh`), `common_cdepends_resolve` has not been called in the parent shell before forking. Each child runs `cdepends --version` and discards `_common_cdepends_checked=1` on exit.

4. **`generate_meta_headers_cdepends` always runs a redundant second `discover` pass**
   - `build.sh` sets `new_work=1` unconditionally for every discovered edge on pass 1 even when every `*.meta.h` already existed on disk and checked `current`. Because `cdepends discover` already traverses existing `.meta.h` headers on pass 1, pass 2 is completely redundant when no header was missing or regenerated.

5. **No-op `cdepends check` still parses the entire include graph**
   - `OUT.cdepends` currently stores only a 72-byte opaque hash (`Snapshot` + `FileStamp output`), so even when zero files changed, `cdepends check` re-reads, tokenizes, builds preprocessor analysis, and evaluates every file.

6. **Algorithmic bottlenecks in `cmeta` and `cdepends`**
   - **Linear macro table ($O(M^2)$)**: `pp_binding` and `pp_join` in `meta_preproc_eval.c` linearly scan `env->bindings` (1,596+ `#define`s across `cbase`+`cystemas`).
   - **Per-entry whole-file rescans**: `c_preprocessor_evaluate` scans every byte of `text`, every directive, and every token on every header entry **before** checking `#pragma once` or include guards.
   - **Per-`#include` `realpath()` and $O(\text{file\_size})$ `line_number_at()`**: `scanner_visit_include` in `cdepends/main.c` resolves the includer canonical path and counts newlines from byte 0 on every `#include`, solely for error diagnostics.
   - **Full C tokenization for directive-only scanning**: `scanner_load_file` runs full `tokenize()` and `c_preprocessor_analysis_init()` on every byte of C code (6.7 MB / 164 files for `cy_meta_main.c`), allocating `next_significant`, `previous_significant`, `matching_delimiter`, `token_roles`, `token_directives`, and `token_branches` just to inspect `#` directives. Raw read of all 6.7 MB takes <5 ms vs ~190 ms in `cdepends`.
   - **Per-object process spawning & timing wrapper overhead**: Checking 22–60 objects spawns 22–60 `cdepends` processes (re-reading/re-parsing shared headers 22–60×) plus 2× `date +%s%N` per call in `common_cdepends_exec_timed`.
   - **Bonus finding in `src/cy_meta/`**: `cy_meta_main.c` defines `CYSTEMAS_SEPARATE_COMPILATION 1`, then includes `cy_meta_parsing.c`, which `#undef`s it before `cy_meta_main.c` includes `cy_math.c`, pulling all of `cystemas.c` (164 files, 6.7 MB) into `cy_meta_main`.

---

## Multi-Step Plan

Note: `cbase/common.sh` is hard-linked across 24 repositories. Keep all `cbase/common.sh` changes POSIX `sh`-compliant and backward-compatible with `cdepends 1` and with absent `cdepends`.

### Phase 1 — Shell Fixes in `build.sh` & `cbase/common.sh` (Immediate 5×–10× Wall-Clock Drop)

- **Step 1: Resolve `cc` in `common_cdepends_compiler_profile` and cache compiler/OS profiles (done)**
  - In `cbase/common.sh`, teach `common_cdepends_compiler_profile` to resolve `cc` / `*/cc` via `realpath` and `--version` fallback (matching `common_get_compiler`) to `gcc`, `clang`, or `tcc`.
  - Keep `common_compiler_cache_key "cc"` unchanged (`cc`) so `bin/obj/cy-meta-cbase/cc/libcbase.a` stays at the path expected by `cy_meta_polynomial.c`.
  - Cache the host OS profile once in `common.sh` instead of spawning `uname -s` per object, and cache the resolved compiler profile once per archive/incremental loop before subshell fan-out.
- **Step 2: Pre-resolve `cdepends` before subshell fan-out (done)**
  - Call `common_cdepends_resolve || true` once in the parent shell before spawning `( ... ) &` loops in `prepare_cy_meta_cbase_archive` (`build.sh`), `common_build_incremental_binary` (`cbase/common.sh`), and `common_test_prepare_cbase_archive` (`cbase/common.sh`).
- **Step 3: Eliminate duplicate `compile_meta_tool` & archive preparations and stop `cy_meta_main` thrashing (done)**
  - Snapshot base `CPPFLAGS` before mode-specific mutations (e.g., `test)` adding `-DCYSTEMAS_IMPLEMENT=1`) so `compile_meta_tool` uses a stable `--key`.
  - Remove the unconditional top-level `compile_meta_tool` in `build.sh`, invoking it only in modes that need it.
  - Memoize `compile_meta_tool`, `prepare_cy_meta_cbase_archive` (per compiler key), and `common_test_prepare_cbase_archive` (by objdir + compiler + flags) so each runs at most once per `build.sh` invocation.
- **Step 4: Eliminate redundant second pass in `generate_meta_headers_cdepends` (done)**
  - In `build.sh`, only set `new_work=1` when a discovered `*.meta.h` file was missing or regenerated (`stale`). Skip the second `cdepends discover` pass when all discovered headers already existed and checked `current`.
- **Step 5: Reduce shell wrapper overhead (done)**
  - Gate `[timing]` (`date +%s%N` × 2 per call) behind an opt-in environment variable (e.g., `COMMON_CDEPENDS_TIMING=1`).
  - Replace `dirname`/`basename` subprocesses in `common_cdepends_check` with POSIX parameter expansion (`${path%/*}` / `${path##*/}`), and guard `mkdir -p` with `[ -d "$cdep_parent" ] || mkdir -p "$cdep_parent"`.
- **Step 6 (Optional bonus in `cystemas`): Audit `#undef CYSTEMAS_SEPARATE_COMPILATION` in `src/cy_meta/cy_meta_parsing.c`**
  - Preserve `CYSTEMAS_SEPARATE_COMPILATION` around `#include "cy_units.c"` if `cy_meta_main.c` does not intentionally embed all of `cystemas.c`.

### Phase 2 — Algorithmic Hotspots in `cmeta` & `cdepends` (10×–30× Faster Cold Scans & `discover`)

- **Step 1: Hash-index `CMacroEnvironment` (`meta.h`, `meta_preproc_eval.c`)**
  - Add an open-addressing hash table (`slots`, `slot_cap`, using `rapidhash`) inside `CMacroEnvironment`.
  - Reduce `pp_binding`/`c_macro_set` from $O(M)$ to $O(1)$, `pp_join(..., first=true)` to bulk `memcpy`, and `pp_join(..., first=false)` from $O(M^2)$ to $O(M)$.
- **Step 2: Precompute file-invariant evaluation checks & fast-path `#pragma once` / include guards (`meta.h`, `meta_preproc_analysis.c`, `meta_preproc_eval.c`)**
  - Move the mid-token splice scan, `#else`/`#endif`/`#elifdef`/`#elifndef` checks, and `TOKEN_PREPROC` check out of `c_preprocessor_evaluate` and run them once in `c_preprocessor_analysis_init` (storing `bool eval_valid` and detected classic `#ifndef GUARD / #define GUARD ... #endif` guard macro on `CPreprocessorAnalysis`).
  - Short-circuit `c_preprocessor_evaluate` in $O(1)$ on `#pragma once` and satisfied header guards.
- **Step 3: Remove per-`#include` `realpath()`, `line_number_at()`, and repeated `stat()` calls (`cdepends/main.c`)**
  - Store `ParsedFile *file` and `int32 directive_offset` in `IncludeFrame`; compute `line_number_at` lazily only in diagnostic/error paths.
  - Cache `resolve_include_path` results in `Scanner` keyed by `(includer_dir, kind, raw_path)` and cache canonicalized path strings.
- **Step 4: Add a directive-only fast scanner for `cdepends`**
  - Add a directive-only path in `cmeta` that scans bytes line-by-line (accurately tracking `/* ... */` block comments, string/char literals, and `\\\n` continuations) and tokenizes only `#` / `%:` directive lines without allocating `next_significant`, `previous_significant`, `matching_delimiter`, `token_roles`, `token_directives`, or `token_branches`.
  - Keep full `tokenize()` + `c_preprocessor_analysis_init()` unchanged for AST/style tools (`csanecheck`, `cy_meta`).
  - For `select-sources`, add a `memmem64` pre-filter (skip lexing if neither `exclude_define` nor `\\\n` appears in the file) and use directive-only scanning otherwise.

### Phase 3 — Zero-Parse Fast Path via Dependency Manifest in `OUT.cdepends` (Sub-Millisecond Warm Checks)

- **Step 1: Upgrade `CDEPENDS_SNAPSHOT_VERSION` (v2 → v3) to persist a compact binary manifest (`cdepends/main.c`)**
  - Store header (`version=3`, `destination`, `recipe_hash`, `output_stamp`, `flags`, counts, `checksum`), recorded project files `(path, canonical, FileStamp)`, explicit `--dep` files `(path, FileStamp)`, and negative lookup probes (non-existent paths checked before resolved includes / `__has_include` / `<sys>`).
  - Keep `pending` writing the v3 manifest (without output stamp) and `record` attaching `output_stamp` with atomic publish.
- **Step 2: Implement fast-path validation in `cdepends check`**
  - Verify `version`, `destination`, `recipe_hash`, `checksum`, and `!INCOMPLETE`.
  - Verify target output `FileStamp` (`stat` first, then `rapidhash` if size/mtime match).
  - Verify negative lookup probes still fail `stat()`.
  - Verify each recorded project file and `--dep`: `stat()` first (any `(size, sec, nsec)` mismatch immediately falls back to full scan, preserving "touch counts as change"), then `rapidhash` content (preserving equal-timestamp content-replacement detection) with zero tokenization or preprocessor evaluation.
  - Fall back seamlessly to a full scan whenever any check fails.

### Phase 4 — Batched Multi-Target `cdepends` Subcommand (`check-batch` / `record-batch`)

- **Step 1: Implement `cdepends check-batch` (and `record-batch`) in `cdepends/main.c`**
  - Accept shared compile/scan options on CLI and target items on stdin (`target`, `pending`, `state`, `source`, extra flags/keys), emitting `<verdict>\t<target>\t<pending>` per item.
  - Share in-process `StatAndHashCache`, `NegativeProbeCache`, and `ParsedFile` cache across all targets in the batch while keeping isolated per-target `CMacroEnvironment` and verdicts.
  - Bump `--version` to `cdepends 2` while keeping all `cdepends 1` commands backward-compatible; update `common_cdepends_resolve` in `cbase/common.sh` to accept both `cdepends 1` and `cdepends 2` and fall back to per-object `check` on `cdepends 1`.
- **Step 2: Adopt `check-batch` in archive and incremental helpers**
  - Update `common_test_prepare_cbase_archive`, `common_build_incremental_binary` (`cbase/common.sh`), `prepare_cy_meta_cbase_archive`, and `compile_cystemas_archive` (`build.sh`) to check all objects in a single `cdepends check-batch` call and invoke compilers only for `stale` objects.

---

## Expected End-to-End Impact (Warm `CC=tcc ./build.sh test`)

| Stage | Current | After Phase 1 | After Phase 2 | After Phases 3 & 4 |
| --- | --- | --- | --- | --- |
| `cdepends --version` spawns | 23× (~60 ms) | 1× (~2 ms) | 1× (~2 ms) | 1× (~2 ms) |
| `cy-meta-cbase/tcc` + `cc` checks | ~1,300 ms × 2–3 (~3.5 s) | ~40 ms × 1 | ~20 ms × 1 | ~3–5 ms (2 batch calls) |
| `bin/cy_meta_main` check & thrash | ~200 ms × 2 + 2 rebuilds | ~200 ms × 1 (0 rebuilds) | ~20 ms × 1 | ~4 ms (0 rebuilds) |
| `generate_meta_headers` (`discover`) | ~3.92 s × 2 (~7.8 s) | ~3.92 s × 1 | ~60–150 ms × 1 | ~60–150 ms × 1 |
| `test-cbase` archive checks | ~30 ms × 2 | ~25 ms × 1 | ~15 ms × 1 | ~2 ms (1 batch call) |
| `compile_cystemas_archive` (60 objs, `debug`) | ~1–2 s serial | ~1 s | ~150 ms | ~5 ms (1 batch call) |

---

## Verification Matrix (Per Phase)

1. Run `cmeta` unit tests (`./build.sh test` in `cmeta`) and rebuild/install `cdepends` with `-O2` (`./build.sh build cdepends`).
2. Confirm exact `cdepends list` parity before vs. after Phases 2, 3, and 4 on `cbase/ryu.c`, `cbase/memory.c`, `src/cy_io.c`, `src/cy_fit.c`, and `src/cy_meta/cy_meta_main.c`.
3. Verify invalidation edge cases for the v3 manifest fast path:
   - No-op second build (`current` via fast path).
   - Touching an input with identical bytes (`stale`).
   - Equal-timestamp byte replacement (`stale`).
   - Adding a shadowing header in an earlier `-I` directory (`stale`).
   - Deleting a header or changing `-D`/`--key` flags (`stale`).
   - Interrupting a build between `check` and `record` (`stale` on next run).
4. Validate `cbase/common.sh` backward compatibility with `cdepends 1`, `cdepends 2`, and absent `cdepends`.
5. Benchmark warm and cold `CC=tcc ./build.sh test`, `CC=tcc ./build.sh debug`, and `cdepends discover` after each phase.
