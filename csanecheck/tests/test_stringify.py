#!/usr/bin/env python3
"""Cbase stringification must not corrupt C structure or operator checks."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[([^]]+)\]")


class StringifyTests(unittest.TestCase):
    def check(self, source):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "stringify.c"
            path.write_text(source, encoding="utf-8")
            result = subprocess.run(
                [str(CHECKER), "--no-project-config", "--file", str(path),
                 "--coverage", "--report-parse-issues"],
                cwd=ROOT, capture_output=True, text=True, check=False,
                timeout=10,
            )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        self.assertIn("opaque_externals=0", result.stdout)
        self.assertIn("opaque_statements=0", result.stdout)
        self.assertNotIn("STRUCTURE-OPAQUE", result.stdout)
        return result

    def test_json_fragments_and_following_pointer_declarations(self):
        result = self.check('''#define S(...) #__VA_ARGS__
void append_json(String *str) {
    STR_APPEND(str, S({"a":[));
    STR_APPEND(str, S(],"b":{));
    STR_APPEND(str, S("x":1}));
    STR_APPEND(str, S(}));
    return;
}
char *
get_message(char *message, String *str) {
    STR_APPEND(str, S(,"x":(nested(1, 2)),"y":"("));
    return message;
}
void graph(String *str, CySystem *sys) {
    STR_APPEND(str, S({}));
    use(sys);
    return;
}
''')
        self.assertEqual(DIAGNOSTIC.findall(result.stdout), [], result.stdout)
        self.assertIn("function_defs=3", result.stdout)

    def test_real_pointer_and_multiplication_errors_remain(self):
        result = self.check('''void render(String *str) {
    STR_APPEND(str, S(}));
    return;
}
int32 *
product(int32*value, int32 factor) {
    int32 x = *value * factor;
    use(x);
    return value;
}
''')
        self.assertCountEqual(DIAGNOSTIC.findall(result.stdout),
                              [('6', 'FMT-POINTER-SPACING'),
                               ('7', 'FMT-MULTIPLY')], result.stdout)

    def test_nested_parentheses_strings_comments_and_newlines(self):
        result = self.check('''void render(String *str) {
    STR_APPEND(str, S({"x": (a + (b)), "y": ")",
                     "longer_key_to_require_a_multiline_call": /* ) */ [));
    STR_APPEND(str, S(]}));
    return;
}
void use_pointer(char *text) {
    consume(text);
    return;
}
''')
        self.assertEqual(DIAGNOSTIC.findall(result.stdout), [], result.stdout)
        self.assertIn("function_defs=2", result.stdout)


if __name__ == "__main__":
    unittest.main()
