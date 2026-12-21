# cdepends

`cdepends` is a proposed C11 host tool for deciding whether a build output
needs to be regenerated, compiled or linked. A build rule supplies its output,
the C translation units it compiles, and any additional files it reads.
`cdepends` follows active includes with cmeta and checks those inputs against
the last successful build. The shell still chooses targets, runs generators
and invokes the compiler. Dependency discovery works the same way with TinyCC,
GCC, Clang, MSVC and a cross compiler. It requires no compiler invocation or
depfile.

## Building step 1

Run `./build.sh build cdepends` from cmeta to create `bin/cdepends`.
The bootstrap uses `HOST_CC` (default `cc`), `HOST_CPPFLAGS`, `HOST_CFLAGS`
(default `-O2`) and `HOST_LDFLAGS`. The implemented commands are `check`
and `record` with explicit files and recipe keys. Give each build attempt
a private pending filename and serialize recipes that write the same target.
Run both commands from the same directory using the same target and state
arguments. The include scanner and `list` belong to subsequent steps.

## Evaluating directives (step 2)

A cmeta client can initialize a `CPreprocessorAnalysis` with ordinary
tokenization and call `c_preprocessor_evaluate` with a zero-initialized
`CMacroEnvironment`, a stable file identity, and an include visitor. Seed
target definitions with `c_macro_set`. Set `unknown_defaults` when the
initial target macro set is open-ended. The visitor receives the directive
location, header name, quote or angle kind, and whether the edge is only
possible. To propagate a header's definitions, evaluate it inside the visitor
using the supplied environment. Keep borrowed token and file-name storage
alive until `c_macro_environment_free`.

Evaluation covers object-like aliases, integer comparisons and logical
operators, conventional guards and `#pragma once`. An unsupported condition
visits all feasible alternatives. If their macro definitions disagree and a
later include needs the unknown value, evaluation returns false. A false
result means the caller must discard the partial scan.

## Include resolution and `list` (step 3)

`cdepends` now implements `list` (with optional `--null`), `--source`, search
paths (`-I`, `-iquote`, `-isystem`, `-include`, and MSVC `/I`, `/D`, `/U`,
`/FI`), ordered `-D`/`-U`, target profiles (`--compiler`, `--os`), and
`__has_include` / `__INCLUDE_LEVEL__` modeling. Parsed files are cached per
physical file within a run and their bytes are reused for content fingerprints.
Incomplete scans fail `list` with a diagnostic and cause `check` to emit
`stale` without allowing `record` to publish reusable state.

## Distribution and shared adapter (step 4)

Run `./build.sh install cdepends` (or `./build.sh install`) from cmeta with
`PREFIX` and optional `DESTDIR` to install `PREFIX/bin/cdepends`. The binary
reports its interface version with `--version` (`cdepends 1`). Shared shell
helpers in `cbase/common.sh` (`common_cdepends_resolve`,
`common_cdepends_check`, `common_cdepends_record`,
`common_cdepends_compiler_profile`, and `common_cdepends_os_profile`) check
`CDEPENDS` first and then `PATH` once per build, falling back to unconditional
rebuilds when the optional tool is absent.

## What the current builds need

The 24 projects share `cbase/common.sh` and `cbase/common_outdated.awk`.
In this checkout each file is hard-linked across all 24 repositories. Stage
shared changes in an isolated checkout before distributing a tested revision.
Three projects call `common_outdated` directly.
It returns shell success for a missing target or a newer existing input. The
AWK queue follows literal quoted `.c` and `.h` includes relative to the
includer or the working directory, skips missing files, and scans both sides of
conditionals. A final `find cbase -newer` makes even an unrelated change under
`cbase/` invalidate a generated file.

| Projects | Build rules the design has to cover |
| --- | --- |
| cystemas | Per-module objects, private included C files, a runtime archive, host tools and generated `*.meta.h` files. TinyCC uses the AWK scan and an owner/fragment table. Other compilers use `-MMD -MP -MF`. A second list excludes the fragments from archive membership. |
| meta_regex, zzzwayland-play | A host preprocessor and a chain of generated headers, including a glob of pattern data. Wayland generates two outputs from the same XML with different scanner arguments. The executable, script and XML are file dependencies in their own right. |
| cecup, st2, piscou, xcftools2 | Markdown becomes a welcome header, shell scripts become embedded headers, piscou's selected backend can require a host-built regex generator, and xcftools2 stages config probes, C, option fragments, manuals and catalogs. Some generators preserve output mtimes when bytes match. |
| stiv, lyricsync, zerdax2 | Multiple products with different sources or flags. Two stiv programs compile a second translation unit. A library and executable built from the same C file can have different closures. |
| bibformat, bright, brn2, clipsim, cmeta, dwm2, dwmblocks2, lsixc, measure, ncmpcpp2, newlines, spokes, urxvt_alpha, xmacros | Direct compilation of selected entry points, often unity builds. Test roots, mode flags, external include directories and target platforms vary. ncmpcpp2's incremental helper call is currently commented out. |

Shared callers matter as much as direct calls. `common_build_incremental_binary`
uses header and directory sweeps and adds `PROJECT_INCREMENTAL_BUILD` to the
main object. `common_build_incremental_archive_binary` switches between
depfiles and a TinyCC sweep and deliberately relinks a public executable shared
by multiple modes. `common_test_prepare_cbase_archive` and cystemas's host-tool
archive each rebuild broadly and keep flag stamps. All four need a migration
path. Running tests, analyzers and generators with side effects remains a
decision for their recipes.

## Proposed command interface

```text
cdepends list [scan options] [--source FILE]... [--dep FILE]...
cdepends check --target OUT --pending FILE [scan options]
               [--source FILE]... [--dep FILE]... [--key VALUE]...
cdepends record --target OUT --pending FILE
```

- Each `--source` starts a fresh preprocessing environment. Its closure
  includes the root and every reachable project include, of any suffix. Pass
  multiple roots for a compiler invocation like stiv's. A header can be a root.
- Each `--dep` adds one required, opaque file to the same rule. It works in
  every configuration, including rules with zero C roots. Use it for a script,
  data, generator binary, object, archive, or a C file a generator reads as
  data. Pass each pathname as one argument. The shell expands globs and passes
  each match separately. The saved list detects removals as well as additions.
- The scan takes ordered `-I`, `-iquote`, `-isystem`, `-D` and `-U` arguments
  and forced includes (`-include FILE`). The adapter derives them from the
  **effective** arguments for this particular compile, including per-source
  defines and pkg-config flags. Accept separated and joined option forms and
  normalize MSVC `/I`, `/D`, `/U` and `/FI` at this boundary. A frontend
  option that may affect inclusion and cannot be represented makes the scan
  incomplete. Never guess the cross target's settings from the running host.
- `--key` adds an ordered recipe value. The shared adapter supplies compiler
  identity, target, mode, actual compile/link arguments, ordered source or
  archive member list, and relevant environment, tool or SDK versions. A
  change from debug to release in the same output path must invalidate it.
  Length-prefix values in state so spaces and empty arguments survive.
- `list` prints the distinct input paths in stable order for inspection.
  `--null` emits NUL-delimited paths for programs. A partial closure produces
  a diagnostic with the source location and a failure status for `list`.
  `check` prints exactly `stale` or `current` on success. Operational errors
  go to stderr and return nonzero with no verdict. Under `sh -e`, assign the
  command's output before testing it so an error stops the build. A simple
  `if cdepends ...` would test command success instead of freshness.

For example, these queries run from the respective project directories. The
first illustrates the archive flags relevant to the two kinds of C inclusion.
The actual recipe passes all of its flags.

```sh
cdepends list -I. -Isrc -Icbase -Icmeta -Iexamples \
    -DCYSTEMAS_SEPARATE_COMPILATION=1 -DTESTING_cy_io=0 \
    --source ./src/cy_io.c

verdict=$(cdepends check --target "$xdg_header" --pending "$pending" \
    --dep "$XDG_SHELL_PROTOCOL" --dep "$WAYLAND_SCANNER" --dep "$0" \
    --key client-header)
if [ "$verdict" = stale ]; then
    "$WAYLAND_SCANNER" client-header "$XDG_SHELL_PROTOCOL" "$xdg_header"
    cdepends record --target "$xdg_header" --pending "$pending"
fi
```

Here `$pending` is a private temporary path allocated by the caller. The
shared shell adapter will handle temporary files and status handling once.
The Wayland source uses its own target and the `private-code` key. Neither
generator rule scans the XML or reads the cbase source tree.

## Evaluating includes with cmeta

Use `tokenize` and `c_preprocessor_analysis_init` on the original source.
`meta_preproc.c` already recovers logical directives and distinguishes quoted,
angled and computed operands through `c_preprocessor_include_info`.
`c_preprocessor_define_info` exposes the name, parameters and replacement
tokens. `meta_preproc_analysis.c` already pairs nested conditional groups and
records malformed ones. This work needs neither a new lexer nor a C AST.

Add an opt-in evaluator alongside those structural APIs in `meta.h` and the
`CMETA_IMPLEMENT` implementation. Walk directives in order with a caller-owned
macro environment. Expose include events with the operand, location and branch
certainty. A resolver supplied by the caller can enter the included file at
that point and return its macro effects to the includer. Retain the raw APIs
for existing cmeta consumers. `csanecheck/csck_includes.c` illustrates file
identity and include edges, but its once-per-file scan and checker-specific
reference analysis cannot model this traversal. Keep filesystem policy and
freshness in cdepends. Reuse cbase's `read_entire_file`, arrays, string and
filesystem facilities.

1. Seed each root with its ordered definitions and undefinitions. Honor
   active `#define`, `#undef`, header guards, `#pragma once`, nested
   `#if/#ifdef/#ifndef/#elif/#else/#endif` and object-like macro aliases.
   Evaluate `defined`, integer literals, parentheses, `!`, comparisons,
   `&&` and `||` with C preprocessing precedence. Distinguish a macro defined
   as zero, one defined with an empty replacement, and an undefined macro.
   Model `__INCLUDE_LEVEL__` from the stack only for a target profile that
   provides it. Compiler predefines, feature probes and macros imported from
   external headers require known target values or an unknown result.
2. For an unknown condition visit every feasible arm from the same incoming
   state. Include the fall-through state if no arm need run. Union the edges
   and retain alternative macro values or mark them unknown at the join.
   Never let a define from one possible arm suppress a dependency in another.
   Follow aliases that yield a quoted or angled header name. cbase's
   `try_include.h` repeatedly includes and then undefines `TRY_INCLUDE_WHICH`.
   Recognize `__has_include` using the same search policy where possible.
   A function-like wrapper such as `HAS_INCLUDE(header)` can initially take
   both branches. Unsupported arithmetic, function expansion, token pasting
   or recursion that leaves an include operand indeterminate must produce an
   incomplete scan. A known superset of all paths is sufficient for freshness.
3. For quotes search the includer's directory, quote directories, then the
   configured include directories. Angles start at the include directories.
   Preserve search order within each class and handle absolute paths directly.
   The working directory participates when supplied as an include directory.
   Scan project and vendored headers found this way, including angle includes.
   Treat the configured system SDK as an external input by default. Supply
   its identity as a key, or track specific headers and libraries explicitly
   with `--dep`. A package whose headers affect project include choices needs
   those choices modeled, scanned with its include roots, or treated as
   uncertain. Re-run lookup each check so a newly present optional header or
   a higher-priority local match with an older mtime is seen.
4. Cache tokenization and directive structure per physical file within a run.
   Resolve relative includes from the actual include spelling's directory.
   Deduplicate the reported paths, but replay directives on re-entry under
   the current macro state. In particular, `cbase.h` can be included for
   declarations and again after defining `CBASE_IMPLEMENT`. Its implementation
   section sits outside the declaration guard. Guarded cycles must terminate
   naturally. An unguarded recursion, exhausted exploration budget, or
   unresolvable possible local edge gets a location and include chain.
5. A missing required root, explicit prerequisite or definitely active local
   include is an error after its producer has run. An unreadable input is an
   error too. Uncertainty that cannot be bounded to a complete set of local
   files yields `stale` on every check, with the reason on stderr. A successful
   compilation in that case cannot establish reusable state. Supplying
   `--dep` always extends the closure. An unrelated explicit edge cannot
   certify an unknown include.

For `cy_io.c`, the archive definition disables the include of `cystemas.c`
and keeps the includes of `cy_io_delimited.c`, `cy_io_metadata.c` and
`cy_io_hdf5.c`. Editing any of those fragments invalidates `cy_io.o`. An edit
to `cy_fit_options.c` belongs to `cy_fit.o`. In a unity build the root reaches
both owners through `cystemas.c`. These decisions follow the source even
after a fragment is added or renamed.

## Recording a successful build

Use a versioned state file per output, by default `OUT.cdepends`. Keep state
in the build directory for generated outputs in the source tree via an
explicit `--state FILE` on both `check` and `record`. A record identifies the
output, recipe, roots, explicit files and resolved input paths, including
which file each lookup selected. Save size, full available modification time
and a content fingerprint for tracked files. Reuse the bytes already read by
the scanner. Fingerprints catch replacements with preserved timestamps.
Record membership explicitly so a removed pattern input or archive member
also triggers a rebuild.

A missing output, missing/incompatible state, changed output, changed recipe
or changed input makes the target stale. First adoption rebuilds once. A touch
counts as a change even with identical bytes. Once a generator succeeds and
keeps an identical output via `cmp`, the new input state acknowledges that
build even if the output mtime is older. Consumers then see the unchanged
generated file. A corrupt record can be discarded and rebuilt. An actual I/O
failure must be reported.

On a stale result, `check` writes the pre-build snapshot to the private pending
file and invalidates the old record before the recipe can modify the output.
`record` verifies the output exists, fingerprints it, and atomically renames a
completed record on the same filesystem. It records the **pre-build** inputs,
so changes during the recipe are checked again next time. For incomplete scans
it consumes the pending file without publishing reusable state. Failed or
interrupted recipes leave the next invocation stale. Serialize writers for
each shared target across check, recipe and record. Different objects can
still compile in parallel. Keep the existing unconditional relink when a
public output also has writers outside this protocol.

## Implementation and rollout

1. **Build the host tool and the explicit-file path.** Add a
   `./build.sh build cdepends` target in cmeta
   that compiles `cdepends/main.c` as a unity translation unit with a native
   C11 compiler. Bootstrap by compiling it unconditionally, even if no
   cdepends is installed. Use the existing cmeta/cbase implementation
   convention. Implement `--dep`, recipe keys and the check/record protocol
   first. Exercise missing output, second no-op, deletion, flag changes,
   failed generation and equal-timestamp replacement without a C parser.
2. **Extend and test cmeta's directive evaluation.** Build on its existing
   preprocessor module tests. Cover an inactive include, competing `#elif`
   definitions, a macro defined in an included header, and repeated inclusion
   with a different value. Check an unknown conditional and malformed input
   cannot yield a false current result. Retain existing structural API
   behavior for other cmeta clients.
3. **Connect include resolution and inspect real closures.** Implement
   `--source`, `list`, the search paths and target profile inputs. Check unity,
   archive and per-module test configurations on cbase and cystemas. Verify
   the `cy_io.o` and `cy_fit.o` cases above and the separate-compilation
   status of `cy_minimize_bobyqa.c`. Measure a cold scan and the second build
   of the cystemas archive. If repeated header parsing dominates, batch
   independent roots in one process and share their immutable parse data
   while keeping separate macro environments and per-object verdicts.
4. **Distribute and pilot without breaking shared cbase.** Install the host
   executable from cmeta under `PREFIX/bin` with `DESTDIR` support. Resolve an
   explicit `CDEPENDS` override first, then a compatible installed tool on
   `PATH`. Verify the interface version once per build. Standalone consumers
   must work outside this multi-project checkout. Introduce the shared adapter
   additively in one cbase revision. Keep existing functions for unmigrated
   callers. During rollout, migrated rules may unconditionally execute their
   recipes when the optional tool is absent. Validate an isolated checkout,
   a host/target cross build, and old scripts sourcing the updated common.sh.
5. **Migrate generators before their consumers.** Start with Wayland and
   meta_regex, including removal of a file from `0patterns`. Model each
   generator's actual inputs, executable and arguments. For cystemas, expose
   a discovery query over the same include walk that reports reachable
   `*.meta.h` operands and their includers, even before those outputs exist.
   On encountering a match, pause traversal of that edge. The project maps
   the operand minus `.meta.h` to its source and invokes `cy_meta_main --force`
   if stale. Resume discovery with the generated header available, including
   any nested generated edges, until all required files exist.
   Diagnose a cycle or a producer that fails to create its output. Keep test
   fixtures with their existing producers. Exclude the output itself from its
   producing rule, and track the source as an opaque input when the generator
   reads it as data. Use the full closure for subsequent compilation. Apply
   the same producer-before-consumer ordering to st2, piscou, cecup and
   xcftools2, preserving staging, multi-output validation and content-stable
   writes.
6. **Migrate object checks and archive membership.** Switch the shared
   incremental and test-archive helpers, cystemas's runtime objects and its
   host `cy_meta` cbase archives to per-object checks with actual flags. Give
   each archive its ordered object list as explicit inputs and recreate the
   archive when membership changes. Keep per-module options such as
   `CYSTEMAS_SHARED_TEST_FIXTURES`. Source selection has its own rule. For
   cystemas, mark private fragments with cbase's existing file-local
   `CBASE_INCLUDE_ONLY` convention and select unmarked `src/*.c` candidates
   for the archive. Expose that marker query through cmeta directive data.
   This keeps `cy_minimize_bobyqa.c` separately compilable in archive mode
   and avoids a second list of fragment names. Verify the resulting member
   list and link products against the existing build before switching.
7. **Verify all consumers, then clean up.** In each project exercise its
   normal build entry point and relevant test modes from a clean checkout,
   then rebuild, touch a reachable input and touch an unrelated file. Check
   targets and generators independently. Include TinyCC, GCC/Clang, the
   supported MSVC-style paths and cross builds in the migration matrix. For
   intentionally unconditional actions check their outputs and side effects.
   Require accurate rebuilds and working no-op cases for the incremental
   rules before retiring either scanner. Then delete the cystemas pair table
   and fragment exclusion list, shell metadata include walker, compiler
   depflag branches, obsolete flag stamps, depfile readers, header sweeps and
   stale-output code duplicated across `build.sh` files. Search every project
   and shared helper for remaining users. Remove `common_outdated()` and
   `common_outdated.awk` in a final shared revision and roll it out to all
   consumers after their callers have migrated. Keep actual generator inputs,
   compile recipes and intentional unconditional actions in the scripts.
