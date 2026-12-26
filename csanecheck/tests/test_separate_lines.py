#!/usr/bin/env python3
"""Regressions for the separate-lines directive."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):(\d+): error\[FMT-SEPARATE-LINES\]: (.*)")
RULE = "separate-lines ^ASSERT[A-Z0-9_]*\\( free\n"


class SeparateLinesTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def run_checker(self, config, source, name="a.c"):
        (self.root / ".csanecheck-extras.conf").write_text(config,
                                                           encoding="utf-8")
        (self.root / name).write_text(source, encoding="utf-8")
        return subprocess.run(
            [str(CHECKER), "--file", name], cwd=self.root,
            capture_output=True, text=True, check=False, timeout=15,
        )

    def check(self, source, expected, config=RULE, name="a.c"):
        result = self.run_checker(config, source, name)
        self.assertIn(result.returncode, (0, 1), result.stderr)
        self.assertEqual([int(line) for line, *_ in
                          DIAGNOSTIC.findall(result.stdout)], expected,
                         result.stdout + result.stderr)

    def test_message(self):
        result = self.run_checker(
            RULE, "void f(void) {\n    ASSERT(a);\n    free2(a, 1);\n}\n")
        self.assertEqual(
            DIAGNOSTIC.findall(result.stdout),
            [("3", "5", "add an empty line between lines matching"
                        " '^ASSERT[A-Z0-9_]*\\(' and 'free'")])

    def test_pairs(self):
        self.check("ASSERT_EQUAL(a, b);\nstr_free(&a);\n", [2])
        self.check("ASSERT(a);\r\nfree(a);\r\n", [2])
        self.check("ASSERT(a);\nfree(a);", [2])
        self.check("ASSERT(a);\n\nfree(a);\n", [])
        self.check("ASSERT(a);\n   \nfree(a);\n", [])
        self.check("ASSERT(a);\nuse(a);\nfree(a);\n", [])
        self.check("free(a);\nASSERT(a);\n", [])
        self.check("if (ASSERT(a)) {\nfree(a);\n", [])

    def test_comments_and_literals(self):
        self.check("ASSERT(a); // why\n// note\nfree(a);\n", [3])
        self.check("ASSERT(a);\n/* note\n\n   more */\nfree(a);\n", [5])
        self.check("ASSERT(a);\n/**/\nfree(a);\n", [3])
        self.check("ASSERT(a);\n// note\n\nfree(a);\n", [])
        self.check("ASSERT(a);\nuse(a); // free\n", [])
        self.check("ASSERT(a);\nuse(\"free\");\n", [])
        self.check("// ASSERT(a);\nfree(a);\n", [])
        self.check("ASSERT(a == '(');\nfree(a);\n", [2])

    def test_wrapped_calls(self):
        self.check("ASSERT_EQUAL(a,\n             b);\nfree(a);\n", [3])
        self.check("ASSERT(a\n       == free_count);\nuse(a);\n", [])
        self.check("ASSERT(a);\nuse(a,\n    free_count);\n", [2])
        # Unbalanced branches do not hide the lines after an empty line.
        self.check("#if A\nif (f(a) {\n#endif\n\nASSERT(a);\nfree(a);\n", [6])

    def test_macros(self):
        self.check("#define F(A) \\\n    ASSERT(A); \\\n    free(A);\n", [3])
        self.check("#define F(A) \\\n    ASSERT(A); \\\n    \\\n    free(A);\n",
                   [])

    def test_config(self):
        source = "ASSERT(a);\nfree(a);\nlock(a);\nopen(a);\n"
        self.check(source, [], config="")
        self.check(source, [2, 4], config=RULE + "separate-lines lock open\n")
        self.check(source, [2], config=RULE + RULE)
        self.check(source, [],
                   config=RULE + "allow-rule FMT-SEPARATE-LINES a\\.c$\n")
        self.check(source, [], name="a.meta.h")

    def test_invalid_directives(self):
        for operand in ("", "a", "a b c", "( b", "a ("):
            with self.subTest(operand=operand):
                result = self.run_checker(
                    "separate-lines " + operand + "\n", "")
                self.assertEqual(result.returncode, 2)
                self.assertIn(".csanecheck-extras.conf:1:", result.stderr)


if __name__ == "__main__":
    unittest.main()
