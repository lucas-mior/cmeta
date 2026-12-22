#!/usr/bin/env python3
"""Verify that csanecheck summarizes emitted rule findings."""

import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CSANE = ROOT / "bin/csanecheck"


class FindingsSummaryTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.first = self.root / "first.h"
        self.second = self.root / "second.h"
        self.first.write_text("//" + "x" * 79 + "\n"
                              + "//" + "y" * 79 + "\n", encoding="utf-8")
        self.second.write_text("//" + "z" * 79 + "\n", encoding="utf-8")
        self.policy = self.root / "checker.conf"
        self.policy.write_text("allow-rule SRC-COMMENT-RATIO .*\n",
                               encoding="utf-8")

    def run_checker(self, *extra):
        return subprocess.run(
            [str(CSANE), "--no-project-config", "--config",
             str(self.policy), "--file", "first.h", "--file",
             "second.h", *extra],
            cwd=self.root, text=True, capture_output=True, check=False,
        )

    def cache_files(self):
        directory = self.root / ".cache" / "csanecheck"
        self.assertTrue(directory.is_dir(), directory)
        return sorted(directory.glob("*.bin"))

    def cache_file_for(self, name):
        source = (name + ":").encode("utf-8")
        matches = [path for path in self.cache_files()
                   if source in path.read_bytes()]
        self.assertEqual(len(matches), 1, matches)
        return matches[0]

    def mark_cached_diagnostics(self, path):
        original = path.read_bytes()
        marked = original.replace(b"error[SRC-COLUMNS]",
                                  b"error[TST-COLUMNS]")
        self.assertNotEqual(original, marked)
        self.assertEqual(len(original), len(marked))
        path.write_bytes(marked)
        return marked

    def test_reports_total_after_findings(self):
        result = self.run_checker()
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(result.stdout.count("error[SRC-COLUMNS]"), 3,
                         result.stdout)
        self.assertEqual(result.stdout.splitlines()[-1], "Findings: 3")

    def test_omits_summary_when_no_findings(self):
        self.first.write_text("// fine\n", encoding="utf-8")
        self.second.write_text("// fine\n", encoding="utf-8")
        result = self.run_checker()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("Findings:", result.stdout)

    def test_creates_cache_record_for_each_source(self):
        self.assertFalse((self.root / ".cache").exists())
        initial = self.run_checker()
        self.assertEqual(initial.returncode, 1, initial.stderr)
        entries = self.cache_files()
        self.assertEqual(len(entries), 2, entries)
        for name in ("first.h", "second.h"):
            with self.subTest(source=name):
                self.assertGreater(self.cache_file_for(name).stat().st_size, 0)

    def test_cache_hit_replays_stored_diagnostics(self):
        initial = self.run_checker()
        self.assertEqual(initial.returncode, 1, initial.stderr)
        self.assertEqual(len(self.cache_files()), 2)
        first_cache = self.cache_file_for("first.h")
        marked = self.mark_cached_diagnostics(first_cache)

        cached = self.run_checker()
        self.assertEqual(cached.returncode, initial.returncode, cached.stderr)
        self.assertIn("error[TST-COLUMNS]", cached.stdout)
        self.assertEqual(cached.stdout.count("error[TST-COLUMNS]"), 2,
                         cached.stdout)
        self.assertEqual(cached.stdout.count("error[SRC-COLUMNS]"), 1,
                         cached.stdout)
        self.assertEqual(cached.stdout.splitlines()[-1], "Findings: 3")
        self.assertEqual(first_cache.read_bytes(), marked)

    def test_cached_findings_and_changed_file(self):
        initial = self.run_checker()
        self.assertEqual(initial.returncode, 1, initial.stderr)
        self.assertEqual(len(self.cache_files()), 2)
        first_cache = self.cache_file_for("first.h")
        second_cache = self.cache_file_for("second.h")
        first_record = self.mark_cached_diagnostics(first_cache)
        second_record = second_cache.read_bytes()

        cached = self.run_checker()
        self.assertEqual(cached.returncode, 1, cached.stderr)
        self.assertEqual(cached.stdout.count("error[TST-COLUMNS]"), 2,
                         cached.stdout)
        self.assertEqual(cached.stdout.count("error[SRC-COLUMNS]"), 1,
                         cached.stdout)
        self.assertEqual(cached.stdout.splitlines()[-1], "Findings: 3")

        self.second.write_text("// fine\n", encoding="utf-8")
        changed = self.run_checker()
        self.assertEqual(changed.returncode, 1, changed.stderr)
        self.assertEqual(changed.stdout.count("error[TST-COLUMNS]"), 2,
                         changed.stdout)
        self.assertNotIn("error[SRC-COLUMNS]", changed.stdout)
        self.assertEqual(changed.stdout.splitlines()[-1], "Findings: 2")
        self.assertEqual(len(self.cache_files()), 2)
        self.assertEqual(first_cache.read_bytes(), first_record)
        self.assertNotEqual(second_cache.read_bytes(), second_record)
        self.assertNotIn(b"error[SRC-COLUMNS]", second_cache.read_bytes())

        refreshed_record = second_cache.read_bytes()
        updated = self.run_checker()
        self.assertEqual(updated.returncode, changed.returncode, updated.stderr)
        self.assertEqual(updated.stdout, changed.stdout)
        self.assertEqual(second_cache.read_bytes(), refreshed_record)

    def test_c_sources_are_cached_and_replayed_when_unchanged(self):
        source = self.root / "single.c"
        source.write_text("//" + "q" * 79 + "\n", encoding="utf-8")
        cmd = [str(CSANE), "--no-project-config", "--config",
               str(self.policy), "--file", "single.c"]
        initial = subprocess.run(cmd, cwd=self.root, text=True,
                                 capture_output=True, check=False)
        self.assertEqual(initial.returncode, 1, initial.stderr)
        self.assertEqual(initial.stdout.count("error[SRC-COLUMNS]"), 1)
        self.assertEqual(len(self.cache_files()), 1)

        cached_entry = self.cache_file_for("single.c")
        marked = self.mark_cached_diagnostics(cached_entry)
        replayed = subprocess.run(cmd, cwd=self.root, text=True,
                                  capture_output=True, check=False)
        self.assertEqual(replayed.returncode, 1, replayed.stderr)
        self.assertEqual(replayed.stdout.count("error[TST-COLUMNS]"), 1,
                         replayed.stdout)
        self.assertEqual(cached_entry.read_bytes(), marked)

    def test_c_cache_invalidates_on_foreign_use_add_and_remove(self):
        definition = self.root / "definition.c"
        consumer = self.root / "consumer.c"
        definition.write_text("static int helper(void) { return 1; }\n",
                              encoding="utf-8")
        consumer.write_text('#include "definition.c"\n', encoding="utf-8")
        cmd = [str(CSANE), "--no-project-config", "--config",
               str(self.policy), "--file", "definition.c",
               "--file", "consumer.c"]

        first = subprocess.run(cmd, cwd=self.root, text=True,
                               capture_output=True, check=False)
        self.assertEqual(first.returncode, 1, first.stderr)
        self.assertIn("error[STYLE-STATIC-ONCE]", first.stdout)

        # Unchanged re-run hits cache for definition.c.
        def_cache = self.cache_file_for("definition.c")
        original = def_cache.read_bytes()
        marked = original.replace(b"error[STYLE-STATIC-ONCE]",
                                  b"error[TESTX-STATIC-ONCE]")
        self.assertNotEqual(original, marked)
        self.assertEqual(len(original), len(marked))
        def_cache.write_bytes(marked)

        warm = subprocess.run(cmd, cwd=self.root, text=True,
                              capture_output=True, check=False)
        self.assertEqual(warm.returncode, 1, warm.stderr)
        self.assertIn("error[TESTX-STATIC-ONCE]", warm.stdout)

        # Adding a foreign use invalidates untouched definition.c.
        consumer.write_text('#include "definition.c"\n'
                            "int caller(void) { return helper(); }\n",
                            encoding="utf-8")
        added = subprocess.run(cmd, cwd=self.root, text=True,
                               capture_output=True, check=False)
        self.assertEqual(added.returncode, 0, added.stdout + added.stderr)
        self.assertNotIn("STYLE-STATIC-ONCE", added.stdout)

        # Removing the foreign use invalidates untouched definition.c again.
        consumer.write_text('#include "definition.c"\n', encoding="utf-8")
        removed = subprocess.run(cmd, cwd=self.root, text=True,
                                 capture_output=True, check=False)
        self.assertEqual(removed.returncode, 1, removed.stderr)
        self.assertIn("error[STYLE-STATIC-ONCE]", removed.stdout)

    def test_c_cache_invalidates_on_changed_include_through_header(self):
        definition = self.root / "definition.c"
        bridge = self.root / "bridge.h"
        consumer = self.root / "consumer.c"
        definition.write_text("static int helper(void) { return 1; }\n"
                              '#include "bridge.h"\n', encoding="utf-8")
        bridge.write_text("/* empty */\n", encoding="utf-8")
        consumer.write_text("int caller(void) { return helper(); }\n",
                            encoding="utf-8")
        cmd = [str(CSANE), "--no-project-config", "--config",
               str(self.policy), "--file", "definition.c"]

        initial = subprocess.run(cmd, cwd=self.root, text=True,
                                 capture_output=True, check=False)
        self.assertEqual(initial.returncode, 1, initial.stderr)
        self.assertIn("error[STYLE-STATIC-ONCE]", initial.stdout)

        bridge.write_text('#include "consumer.c"\n', encoding="utf-8")
        updated = subprocess.run(cmd, cwd=self.root, text=True,
                                 capture_output=True, check=False)
        self.assertEqual(updated.returncode, 0,
                         updated.stdout + updated.stderr)
        self.assertNotIn("STYLE-STATIC-ONCE", updated.stdout)

    def test_c_cache_invalidates_on_new_discovered_root(self):
        proj = self.root / "proj"
        src = proj / "src"
        src.mkdir(parents=True)
        (src / "definition.c").write_text(
            "static int helper(void) { return 1; }\n", encoding="utf-8")
        cmd = [str(CSANE), "--no-project-config", "--config",
               str(self.policy), "--root", "proj"]

        initial = subprocess.run(cmd, cwd=self.root, text=True,
                                 capture_output=True, check=False)
        self.assertEqual(initial.returncode, 1, initial.stderr)
        self.assertIn("error[STYLE-STATIC-ONCE]", initial.stdout)

        (src / "consumer.c").write_text(
            '#include "definition.c"\n'
            "int caller(void) { return helper(); }\n", encoding="utf-8")
        updated = subprocess.run(cmd, cwd=self.root, text=True,
                                 capture_output=True, check=False)
        self.assertEqual(updated.returncode, 0,
                         updated.stdout + updated.stderr)
        self.assertNotIn("STYLE-STATIC-ONCE", updated.stdout)

    def test_c_cache_invalidates_when_missing_include_appears(self):
        definition = self.root / "definition.c"
        definition.write_text("static int helper(void) { return 1; }\n"
                              '#include "missing.c"\n', encoding="utf-8")
        cmd = [str(CSANE), "--no-project-config", "--config",
               str(self.policy), "--file", "definition.c"]

        # Unresolved .c include conservatively suppresses STYLE-STATIC-ONCE.
        initial = subprocess.run(cmd, cwd=self.root, text=True,
                                 capture_output=True, check=False)
        self.assertEqual(initial.returncode, 0,
                         initial.stdout + initial.stderr)

        # Creating missing.c without a reference to helper exposes the finding.
        (self.root / "missing.c").write_text(
            "int other(void) { return 0; }\n", encoding="utf-8")
        updated = subprocess.run(cmd, cwd=self.root, text=True,
                                 capture_output=True, check=False)
        self.assertEqual(updated.returncode, 1, updated.stderr)
        self.assertIn("error[STYLE-STATIC-ONCE]", updated.stdout)

    def test_c_cache_invalidates_on_policy_change(self):
        source = self.root / "single.c"
        source.write_text("static int helper(void) { return 1; }\n",
                          encoding="utf-8")
        cmd = [str(CSANE), "--no-project-config", "--config",
               str(self.policy), "--file", "single.c"]

        initial = subprocess.run(cmd, cwd=self.root, text=True,
                                 capture_output=True, check=False)
        self.assertEqual(initial.returncode, 1, initial.stderr)
        self.assertIn("error[STYLE-STATIC-ONCE]", initial.stdout)

        self.policy.write_text("allow-rule SRC-COMMENT-RATIO .*\n"
                               "allow-rule STYLE-STATIC-ONCE .*\n",
                               encoding="utf-8")
        updated = subprocess.run(cmd, cwd=self.root, text=True,
                                 capture_output=True, check=False)
        self.assertEqual(updated.returncode, 0,
                         updated.stdout + updated.stderr)
        self.assertNotIn("STYLE-STATIC-ONCE", updated.stdout)

    def run_profiled(self, *names):
        cmd = [str(CSANE), "--no-project-config", "--config",
               str(self.policy)]
        for name in names:
            cmd += ["--file", name]
        result = subprocess.run(
            cmd, cwd=self.root, text=True, capture_output=True, check=False,
            env=dict(os.environ, CSANECHECK_PROFILE="1"))
        self.assertIn(result.returncode, (0, 1), result.stderr)
        graph = re.search(r"^profile graph_nodes=.*$", result.stderr, re.M)
        self.assertIsNotNone(graph, result.stderr)
        counters = {key: int(value) for key, value
                    in re.findall(r"(\w+)=(\d+)", graph.group())}
        return result, counters

    def rechecked(self, result):
        return sum(int(count) for count
                   in re.findall(r" written=(\d+)$", result.stderr, re.M))

    def assert_matches_fresh(self, warm, *names):
        shutil.rmtree(self.root / ".cache")
        fresh, _ = self.run_profiled(*names)
        self.assertEqual((warm.returncode, warm.stdout),
                         (fresh.returncode, fresh.stdout))

    def scan_file_for(self, name):
        directory = self.root / ".cache" / "csanecheck"
        matches = [path for path in directory.glob("*.scan")
                   if name.encode("utf-8") in path.read_bytes()]
        self.assertEqual(len(matches), 1, matches)
        return matches[0]

    @unittest.skipUnless(os.name == "posix", "cache requires POSIX")
    def test_scan_summaries_supply_foreign_names(self):
        definition = self.root / "definition.c"
        consumer = self.root / "consumer.c"
        names = ("definition.c", "consumer.c")
        definition.write_text("static int helper(void) { return 1; }\n",
                              encoding="utf-8")
        cases = (
            ("int caller(void) { return helper(); }\n", False),
            # Members and tags are not references to the function.
            ("struct helper;\n"
             "int caller(struct helper *p) { return p->helper; }\n", True),
        )
        for body, expected in cases:
            with self.subTest(expected=expected):
                consumer.write_text('#include "definition.c"\n' + body,
                                    encoding="utf-8")
                self.run_profiled(*names)
                unchanged, counters = self.run_profiled(*names)
                self.assertEqual(counters["graph_tokenized_bytes"], 0)
                self.assertEqual(counters["scan_hits"], 2)

                with definition.open("a", encoding="utf-8") as file:
                    file.write("/* edited */\n")
                edited, counters = self.run_profiled(*names)
                self.assertEqual(counters["scan_hits"], 1)
                self.assertEqual(counters["scan_misses"], 1)
                self.assertEqual(counters["scan_name_loads"], 1)
                self.assertEqual("STYLE-STATIC-ONCE" in edited.stdout,
                                 expected, edited.stdout)
                self.assert_matches_fresh(edited, *names)

    @unittest.skipUnless(os.name == "posix", "cache requires POSIX")
    def test_edits_recheck_only_dependent_files(self):
        names = ("definition.c", "consumer.c", "shared.h", "unrelated.c",
                 "bystander.c")
        consumer = self.root / "consumer.c"
        include = '#include "definition.c"\n#include "shared.h"\n'
        use = "int caller(void) { return helper(); }\n"
        (self.root / "definition.c").write_text(
            "static int helper(void) { return 1; }\n", encoding="utf-8")
        (self.root / "shared.h").write_text("extern int shared;\n",
                                            encoding="utf-8")
        consumer.write_text(include, encoding="utf-8")
        for name in ("unrelated.c", "bystander.c"):
            (self.root / name).write_text(
                '#include "shared.h"\nstatic int lonely(void) { return 1; }\n',
                encoding="utf-8")
        initial, _ = self.run_profiled(*names)
        self.assertEqual(self.rechecked(initial), len(names))
        self.assertEqual(initial.stdout.count("STYLE-STATIC-ONCE"), 3)

        steps = (
            # (edited file, new content or None to touch, rechecked, findings)
            ("unrelated.c", None, 1, 3),
            ("shared.h", None, 1, 3),
            ("consumer.c", include + "int other;\n", 1, 3),
            # definition.c is unchanged, but its question has a new answer.
            ("consumer.c", include + use, 2, 2),
            ("consumer.c", include + use + "int other;\n", 1, 2),
            ("consumer.c", include, 2, 3),
            # A header can carry the use into another translation unit.
            ("shared.h", "#define USE lonely\n", 3, 1),
        )
        for number, (name, content, rechecked, findings) in enumerate(steps):
            with self.subTest(step=number):
                path = self.root / name
                if content is None:
                    path.touch()
                else:
                    path.write_text(content, encoding="utf-8")
                result, _ = self.run_profiled(*names)
                self.assertEqual(self.rechecked(result), rechecked,
                                 result.stderr)
                self.assertEqual(result.stdout.count("STYLE-STATIC-ONCE"),
                                 findings, result.stdout)
                again, _ = self.run_profiled(*names)
                self.assertEqual(self.rechecked(again), 0)
                self.assertEqual(again.stdout, result.stdout)
        self.assert_matches_fresh(result, *names)

    @unittest.skipUnless(os.name == "posix", "cache requires POSIX")
    def test_damaged_scan_summary_does_not_suppress_findings(self):
        definition = self.root / "definition.c"
        consumer = self.root / "consumer.c"
        names = ("definition.c", "consumer.c")
        definition.write_text("static int helper(void) { return 1; }\n",
                              encoding="utf-8")
        consumer.write_text('#include "definition.c"\n'
                            "int consumer_marker;\n", encoding="utf-8")
        initial, _ = self.run_profiled(*names)
        self.assertIn("STYLE-STATIC-ONCE", initial.stdout)

        # The include section stays valid; only the name section is damaged.
        summary = self.scan_file_for("consumer_marker")
        summary.write_bytes(summary.read_bytes()[:-1])
        with definition.open("a", encoding="utf-8") as file:
            file.write("/* edited */\n")
        edited, counters = self.run_profiled(*names)
        self.assertEqual(counters["scan_hits"], 1)
        self.assertEqual(counters["scan_name_loads"], 0)
        self.assertIn("STYLE-STATIC-ONCE", edited.stdout)
        self.assert_matches_fresh(edited, *names)

    @unittest.skipUnless(os.name == "posix", "symlinks require POSIX")
    def test_scan_summary_resolves_includes_from_the_current_path(self):
        # One physical file has different relative includes per directory.
        for name in ("one", "two"):
            (self.root / name).mkdir()
        (self.root / "one/shared.c").write_text(
            '#include "local.c"\nstatic int helper(void) { return 1; }\n',
            encoding="utf-8")
        (self.root / "two/shared.c").symlink_to("../one/shared.c")
        (self.root / "one/local.c").write_text(
            "int caller(void) { return helper(); }\n", encoding="utf-8")
        (self.root / "two/local.c").write_text("int other;\n",
                                               encoding="utf-8")
        used, _ = self.run_profiled("one/shared.c")
        self.assertNotIn("STYLE-STATIC-ONCE", used.stdout)
        alias, counters = self.run_profiled("two/shared.c")
        self.assertEqual(counters["scan_hits"], 1)
        self.assertIn("STYLE-STATIC-ONCE", alias.stdout)
        self.assert_matches_fresh(alias, "two/shared.c")

    def test_statistics_and_summary_agree(self):
        result = self.run_checker("--stats")
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn("    violations=3\n", result.stdout)
        self.assertEqual(result.stdout.splitlines()[-1], "Findings: 3")


if __name__ == "__main__":
    unittest.main()
