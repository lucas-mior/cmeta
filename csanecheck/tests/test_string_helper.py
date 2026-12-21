#!/usr/bin/env python3
"""Disallow adhoc module string helper functions."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):(\d+): error\[STYLE-STRING-HELPER\]")


class StringHelperTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "string_helper.c"
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, config=None):
        self.path.write_text(source, encoding="utf-8")
        command = [str(CHECKER), "--no-project-config"]
        if config is not None:
            command += ["--config", str(config)]
        command += ["--file", str(self.path)]
        result = subprocess.run(
            command, cwd=ROOT, capture_output=True, text=True, check=False,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        found = [(int(line), int(column)) for line, column in
                 DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)

    def test_prohibited_definitions_and_declarations(self):
        self.check('''static char *foo_strdup(char *s);
static char *
bar_string_dup(char *s) {
    return s;
}
char *
mod_string_copy(char *s) {
    return s;
}
bool
mod_string_equal(char *a, char *b) {
    return a == b;
}
void
mod_string_destroy(char *s) {
    (void)s;
}
void
mod_string_free(char *s) {
    (void)s;
}
''', [(1, 14), (3, 1), (7, 1), (11, 1), (15, 1), (19, 1)])

    def test_allowed_cbase_and_xenum_names(self):
        self.check('''static char *
string_copy(char *s) {
    return s;
}
static void
string_free(char *s) {
    (void)s;
}
static char *
xstrdup(char *s) {
    return s;
}
static char *
xstrndup(char *s, int32 n) {
    (void)n;
    return s;
}
static void
my_enum_str_free(char *s) {
    (void)s;
}
static void
my_enum_alias_free(char *s) {
    (void)s;
}
static char *
_strdup(char *s) {
    return s;
}
''', [])

    def test_configured_exemption(self):
        config = Path(self.temp.name) / "policy.conf"
        config.write_text("allow-rule STYLE-STRING-HELPER .*\\.c$\n",
                          encoding="utf-8")
        self.check("char *foo_strdup(char *s);\n", [(1, 7)])
        self.check("char *foo_strdup(char *s);\n", [], config=config)


if __name__ == "__main__":
    unittest.main()
