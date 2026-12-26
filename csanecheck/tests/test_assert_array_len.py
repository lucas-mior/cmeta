#!/usr/bin/env python3
"""ARRAY_LEN compared with an integer literal should use ASSERT_EQ."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):(\d+): error\[STYLE-ASSERT-ARRAY-LEN\]: (.*)")
MESSAGE = ("use ASSERT_EQ(ARRAY_LEN(array), count) instead of "
           "ASSERT(ARRAY_LEN(array) == count)")


class AssertArrayLenTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "assert_array_len.c"
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, statement, reported):
        self.path.write_text("void f(int32 *a, int32 n) {\n    "
                             + statement + "\n}\n", encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--file", str(self.path)],
            cwd=ROOT, capture_output=True, text=True, check=False,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        self.assertEqual(DIAGNOSTIC.findall(result.stdout),
                         [("2", "5", MESSAGE)] if reported else [],
                         result.stdout + result.stderr)

    def test_reported(self):
        for condition in ("ARRAY_LEN(a) == 0", "ARRAY_LEN(a) == 12",
                          "ARRAY_LEN(s->items[n]) == 3", "3 == ARRAY_LEN(a)",
                          "(ARRAY_LEN(a) == 3)", "(ARRAY_LEN(a)) == (3)",
                          "ARRAY_LEN(a) /* count */ == 3"):
            with self.subTest(condition=condition):
                self.check("ASSERT(" + condition + ");", True)

    def test_not_reported(self):
        for statement in ("ASSERT_EQ(ARRAY_LEN(a), 3);",
                          "ASSERT(ARRAY_LEN(a) == n);",
                          "ASSERT(ARRAY_LEN(a) != 3);",
                          "ASSERT(ARRAY_LEN(a) + 1 == 3);",
                          "ASSERT(ARRAY_LEN(a) == 3 + n);",
                          "ASSERT(ARRAY_LEN(a) == 3 && n);",
                          "ASSERT(n && ARRAY_LEN(a) == 3);",
                          "ASSERT(ARRAY_LEN(a) == 3 ? n : 0);",
                          "ASSERT(LENGTH(a) == 3);",
                          "if (ARRAY_LEN(a) == 3) { use(a); }",
                          "// ASSERT(ARRAY_LEN(a) == 3);"):
            with self.subTest(statement=statement):
                self.check(statement, False)


if __name__ == "__main__":
    unittest.main()
