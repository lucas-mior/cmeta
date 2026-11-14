#!/usr/bin/env python3
"""Code indentation may use at most seven nested scope levels."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):(\d+): error\[FMT-INDENT-DEPTH\]")


def nested_function(blocks, *, body="consume();", empty=False):
    lines = ["void example(void) {"]
    for depth in range(blocks):
        lines.append("    " * (depth + 1) + "if (1) {")
    if not empty:
        lines.append("    " * (blocks + 1) + body)
    for depth in reversed(range(blocks)):
        lines.append("    " * (depth + 1) + "}")
    lines.append("}")
    return "\n".join(lines) + "\n"


class IndentDepthTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "nested.c"
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, *, filename="nested.c", policy=""):
        self.path = Path(self.temp.name) / filename
        self.path.write_text(source, encoding="utf-8")
        command = [str(CHECKER), "--no-project-config"]
        if policy:
            config = Path(self.temp.name) / "csanecheck.conf"
            config.write_text(policy, encoding="utf-8")
            command.extend(("--config", str(config)))
        command.extend(("--file", str(self.path)))
        result = subprocess.run(command, cwd=ROOT, capture_output=True,
                                text=True, check=False, timeout=15)
        self.assertIn(result.returncode, (0, 1), result.stdout + result.stderr)
        found = [(int(line), int(column))
                 for line, column in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)
        return result

    def test_seven_levels_permitted(self):
        self.check(nested_function(6), [])

    def test_eighth_level_reported_at_opening_scope(self):
        self.check(nested_function(7), [(8, 36)])

    def test_ninth_level_does_not_repeat_eighth_level_finding(self):
        self.check(nested_function(9), [(8, 36)])

    def test_empty_eighth_scope_is_still_reported(self):
        self.check(nested_function(7, empty=True), [(8, 36)])

    def test_sibling_overdeep_scopes_are_each_reported(self):
        first = nested_function(7)
        second = nested_function(7).replace("example", "another")
        self.check(first + second, [(8, 36), (len(first.splitlines()) + 8, 36)])

    def test_else_if_chain_does_not_accumulate_nesting(self):
        source = "void example(int number) {\n    if (number == 0) {\n"
        source += "        consume();\n    }"
        for index in range(1, 9):
            source += f" else if (number == {index}) {{\n"
            source += "        consume();\n    }"
        source += "\n}\n"
        self.check(source, [])

    def test_unbraced_control_bodies_still_count_as_levels(self):
        lines = ["void example(void) {"]
        for depth in range(7):
            lines.append("    " * (depth + 1) + "if (1)")
        lines.append("                            consume();")
        lines.append("}")
        self.check("\n".join(lines) + "\n", [(9, 29)])

    def test_long_continuation_is_not_a_nested_block(self):
        self.check('''void example(void) {
    handle(long_first_argument,
           long_second_argument,
           third_argument,
           fourth_argument,
           fifth_argument);
    int32 data[2][2] = {
        {1, 2},
        {3, 4},
    };
}
''', [])

    def test_macro_and_nonfunction_aggregate_are_ignored(self):
        self.check('''#define SOME_MACRO(x)                                               \\
    do {                                                             \\
        if (x) {                                                     \\
            use(x);                                                  \\
        }                                                            \\
    } while (0)
int32 matrix[2][2][2] = {
    {
        {1},
        {2},
    },
};
''', [])

    def test_config_exemption(self):
        source = nested_function(7)
        self.check(source, [(8, 36)])
        self.check(source, [], policy=r"allow-rule FMT-INDENT-DEPTH .*\.c" + "\n")

    def test_branch_stream_does_not_duplicate_scope(self):
        source = nested_function(7).replace("                                consume();",
                                              "#if FEATURE\n"
                                              "                                consume();\n"
                                              "#else\n"
                                              "                                consume();\n"
                                              "#endif")
        self.check(source, [(8, 36)])


if __name__ == "__main__":
    unittest.main()
