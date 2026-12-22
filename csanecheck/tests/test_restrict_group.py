#!/usr/bin/env python3
"""Regressions for grouping consecutive 'f64 *restrict' parameters."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


CHECKER = Path(__file__).resolve().parents[2] / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[FMT-RESTRICT-GROUP\]")


def params(layout):
    """Expand 'S a b/c' to parameters, with '/' as a line break.

    Lowercase names are f64 *restrict; uppercase ones have other types."""
    lines = []
    for line in layout.split("/"):
        lines.append(", ".join(
            f"f64 *restrict {name}" if name[0].islower() else f"Type{name} *{name}"
            for name in line.split()))
    return ",\n  ".join(lines)


class RestrictGroupTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "restrict.c"
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected):
        self.path.write_text(source, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--file", str(self.path)],
            capture_output=True, text=True, check=False,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        found = [int(line) for line in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)

    def test_layouts(self):
        # Line 1 of each layout is source line 2.
        cases = {
            "S a": [],
            "S/a": [],
            "S a b": [],
            "S/a b": [],
            "S a b/T": [],
            "S a/b": [3],
            "S/a/b": [4],
            "S/a b c": [],
            "S a b c/T": [],
            "S/a/b/c": [],
            "S/a/b/c/T": [],
            "a/b/c": [],
            "S/a b/c": [3],
            "S/a/b c": [3],
            "S a/b/c": [2],
            "S/a/b/c T": [3],
            "S a b c d": [],
            "S/a b/c d": [],
            "S a b/c d": [],
            "S/a b/c d T": [],
            "S/a b c d": [3],
            "S/a/b/c/d": [4],
            "S/a b c/d": [3],
            "S/a/b c/d": [4],
            "S/a b/c d/e": [],
            "S/a b/c d/e T": [],
            "S/a b/c d e": [4],
            "S/a b/c d/e f": [],
            "S/a b/c d/e/f": [6],
            # Other parameters separate independent runs.
            "S/a/T/b": [],
            "S/a b/T/c d": [],
            "S/a/b/T/c/d": [4, 7],
        }
        for layout, expected in cases.items():
            for start, end in (("static void\nf(", ") {\n    return;\n}\n"),
                               ("\nvoid f(", ");\n")):
                with self.subTest(layout=layout, start=start):
                    self.check(start + params(layout) + end, expected)

    def test_column_limit(self):
        def definition(name_len, tail):
            pad = " "*(name_len + 1)
            return ("static void\n" + "f"*name_len + "(S *s,\n"
                    + pad + "f64 *restrict a,\n"
                    + pad + "f64 *restrict b" + tail)

        # The pair takes 32 columns, plus ") {" or ",".
        end = ") {\n    return;\n}\n"
        self.check(definition(44, end), [4])
        self.check(definition(45, end), [])
        pad = "\n" + " "*47 + "int32 n" + end
        self.check(definition(46, "," + pad), [4])
        self.check(definition(47, "," + pad), [])

    def test_break_after_parenthesis(self):
        self.check("static void\nf(\n    S *s,\n    f64 *restrict a,\n"
                   "    f64 *restrict b\n) {\n    return;\n}\n", [5])

    def test_prototype_without_names(self):
        self.check("void f(S *,\n       f64 *restrict,\n"
                   "       f64 *restrict);\n", [3])

    def test_other_types(self):
        for kind in ("f64 *", "f32 *restrict ", "f64 **restrict ",
                     "f64 *restrict *", "const f64 *restrict "):
            with self.subTest(kind=kind):
                self.check(f"static void\nf(S *s,\n  {kind}a,\n  {kind}b) {{\n"
                           "    return;\n}\n", [])

    def test_comments_and_directives(self):
        self.check("static void\nf(S *s,\n  f64 *restrict a, // state\n"
                   "  f64 *restrict b) {\n    return;\n}\n", [])
        self.check("static void\nf(S *s,\n  f64 *restrict a,\n#if X\n"
                   "  f64 *restrict c,\n#endif\n  f64 *restrict b) {\n"
                   "    return;\n}\n", [])


if __name__ == "__main__":
    unittest.main()
