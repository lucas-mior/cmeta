#!/usr/bin/env python3
"""Regressions for the forbid-word directive."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(
    r"(\w+\.[ch]):(\d+):(\d+): error\[STYLE-FORBIDDEN-WORD\]: (.*)"
)
MESSAGE = "'double' is forbidden in this directory"
RULE = "forbid-word double src/ !src/meta/\n"


class ForbiddenWordTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        # A parent named src must not matter.
        self.root = Path(self.temp.name) / "src" / "project"
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")
        for name in ("src/a.c", "src/sub/b.h", "src/meta/c.c",
                     "src/meta/deep/d.c", "src/metadata/e.c", "examples/f.c"):
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("double x;\n", encoding="utf-8")

    def run_checker(self, config, *arguments, cwd=None):
        (self.root / ".csanecheck-extras.conf").write_text(config,
                                                           encoding="utf-8")
        return subprocess.run(
            [str(CHECKER), *arguments], cwd=cwd or self.root,
            capture_output=True, text=True, check=False,
        )

    def files(self, config, *arguments, cwd=None):
        result = self.run_checker(config, *arguments, cwd=cwd)
        self.assertIn(result.returncode, (0, 1), result.stderr)
        return sorted(name for name, *_ in DIAGNOSTIC.findall(result.stdout))

    def test_directories(self):
        forbidden = ["a.c", "b.h", "e.c"]
        self.assertEqual(self.files(RULE), forbidden)
        self.assertEqual(self.files(RULE, str(self.root), cwd=ROOT), forbidden)
        self.assertEqual(self.files(RULE + "forbid-word double src/meta/deep\n"),
                         ["a.c", "b.h", "d.c", "e.c"])
        self.assertEqual(
            self.files("forbid-word double src src/meta/deep !src/meta\n"),
            ["a.c", "b.h", "d.c", "e.c"])
        self.assertEqual(self.files("forbid-word double . !src\n"), ["f.c"])
        self.assertEqual(self.files("forbid-word float src\n"), [])
        self.assertEqual(self.files(RULE, "--no-project-config"), [])
        self.assertEqual(
            self.files(RULE + "allow-rule STYLE-FORBIDDEN-WORD a\\.c$\n"),
            ["b.h", "e.c"])

    def test_tokens(self):
        (self.root / "src/a.c").write_text(
            "// double\n"
            "/* double */\n"
            "static char *name = \"double\";\n"
            "static int32 double_count;\n"
            "#define REAL double\n"
            "static f64 y = (double)1;\n", encoding="utf-8")
        result = self.run_checker(RULE, "--file", "src/a.c")
        self.assertEqual(DIAGNOSTIC.findall(result.stdout),
                         [("a.c", "5", "14", MESSAGE),
                          ("a.c", "6", "17", MESSAGE)])

    def test_config_change_invalidates_cache(self):
        self.assertEqual(self.files("forbid-word double src/sub\n"), ["b.h"])
        self.assertEqual(self.files("forbid-word double examples\n"), ["f.c"])

    def test_invalid_directives(self):
        for operand in ("", "double", "double !src", "double missing",
                        "double src !missing", "double src !", "1x src"):
            with self.subTest(operand=operand):
                result = self.run_checker("forbid-word " + operand + "\n")
                self.assertEqual(result.returncode, 2)
                self.assertIn(".csanecheck-extras.conf:1: forbid-word",
                              result.stderr)


if __name__ == "__main__":
    unittest.main()
