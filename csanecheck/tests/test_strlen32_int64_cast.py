#!/usr/bin/env python3
"""Direct casts of strlen32 results to int64 are forbidden."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(
    r":(\d+):(\d+): error\[STYLE-STRLEN32-INT64-CAST\]: (.*)"
)
MESSAGE = "do not cast strlen32 results to int64"


class Strlen32Int64CastTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "strlen32_int64_cast.c"
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected):
        self.path.write_text(source, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--file", str(self.path)], cwd=ROOT,
            capture_output=True, text=True, check=False,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        found = [(int(line), int(column), message)
                 for line, column, message in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(
            found, [(line, column, MESSAGE) for line, column in expected],
            result.stdout + result.stderr,
        )

    def test_direct_and_parenthesized_calls(self):
        self.check("""int64 f(char *color) {
    int64 length = (int64)strlen32(color) + 1;
    int64 a = (int64)(strlen32(color));
    int64 b = (int64)((strlen32(color)));
    int64 c = ( int64 /* type */ ) /* gap */ strlen32(color);
    return use((int64)strlen32(color + 1));
}
""", [(2, 20), (3, 15), (4, 15), (5, 15), (6, 16)])

    def test_macro_replacements_and_conditional_branches(self):
        self.check("""#define BAD(S) ((int64)strlen32(S))
#define WRAPPED(S) ((int64)((strlen32(S))))
#define GOOD(S) (strlen32(S) + 1)
#if defined(OPTION)
int64 f(char *s) { return (int64)strlen32(s); }
#else
int64 f(char *s) { return (int64)(strlen32(s)); }
#endif
""", [(1, 17), (2, 21), (5, 27), (7, 27)])

    def test_nonmatching_expressions(self):
        self.check("""int32 strlen32(char *s);
int64 f(char *s, Record *r) {
    int64 a = strlen32(s) + 1;
    int64 b = (int64)(strlen32(s) + 1);
    int64 c = (int64)opt_strlen32(s);
    int64 d = (uint64)strlen32(s);
    int64 e = (int64)r->strlen32(s);
    int64 f = (int64)r->other(strlen32(s));
    int64 g = (int64)(strlen32(s), 1);
    int64 h = (int64)other_strlen32(s);
    int64 i = (int64)-strlen32(s);
    // (int64)strlen32(s)
    char *text = "(int64)strlen32(s)";
    return a + b + c + d + e + f + g + h + i;
}
""", [])

    def test_config_rule_exception(self):
        self.path.write_text("int64 f(char *s) { return (int64)strlen32(s); }\n",
                             encoding="utf-8")
        config = self.path.with_suffix(".conf")
        config.write_text("allow-rule STYLE-STRLEN32-INT64-CAST .*\n",
                          encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--config", str(config),
             "--file", str(self.path)], cwd=ROOT,
            capture_output=True, text=True, check=False,
        )
        self.assertIn(result.returncode, (0, 1), result.stdout + result.stderr)
        self.assertNotRegex(result.stdout, DIAGNOSTIC)
        self.assertNotIn("unknown rule", result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
