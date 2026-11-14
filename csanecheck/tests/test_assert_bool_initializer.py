#!/usr/bin/env python3
"""Inline a bool initializer when the next statement asserts its value."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(
    r":(\d+):(\d+): error\[STYLE-ASSERT-BOOL-INIT\]"
)


class AssertBoolInitializerTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "assert_bool_initializer.c"
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, policy=""):
        self.path.write_text(source, encoding="utf-8")
        config_path = self.path.parent / "csanecheck.conf"
        config_path.write_text(policy, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--config", str(config_path),
             "--file", str(self.path)],
            cwd=ROOT, capture_output=True, text=True, check=False, timeout=10,
        )
        self.assertIn(result.returncode, (0, 1), result.stdout + result.stderr)
        found = [(int(line), int(column))
                 for line, column in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)

    def test_requested_pattern_and_inline_assert(self):
        self.check("""void f(System *sys) {
    View views[4];
    bool ok = cy_meta_signal_view(sys, cy_meta_emit_signal_order[0],
                                  &views[0]);
    ASSERT(ok);
    ASSERT(cy_meta_signal_view(sys, cy_meta_emit_signal_order[0],
                               &views[0]));
}
""", [(5, 12)])

    def test_comments_blank_lines_and_parenthesized_name(self):
        self.check("""void f(void) {
    bool first = one();

    /* The assertion is still adjacent. */
    ASSERT((first));
    bool second = two(); // after declaration
    ASSERT(((second)));
}
""", [(5, 13), (7, 14)])

    def test_nonmatching_assertions_and_intervening_code(self):
        self.check("""void f(void) {
    bool first = one();
    ASSERT(!first);
    bool second = two();
    ASSERT(second == true);
    bool third = three();
    ASSERT(other);
    bool fourth = four();
    use(fourth);
    ASSERT(fourth);
    bool fifth = five();
    ASSERT_EQ(fifth, true);
    bool sixth = six();
    ASSERT(check(sixth));
}
""", [])

    def test_other_declarations_and_multiple_declarators(self):
        self.check("""void f(void) {
    int32 count = one();
    ASSERT(count);
    bool *pointer = get_pointer();
    ASSERT(pointer);
    bool a = one(), b = two();
    ASSERT(a);
    bool c, d = three();
    ASSERT(d);
    bool ready = true;
    ASSERT(ready);
}
""", [(11, 12)])

    def test_nested_blocks_and_branch_boundaries(self):
        self.check("""void f(bool enabled) {
    if (enabled) {
        bool nested = make();
        ASSERT(nested);
    }
    bool outer = make();
    if (enabled) {
        ASSERT(outer);
    }
    if (enabled) {
        bool branch = make();
        ASSERT(branch);
    }
}
void g(void) {
    bool last = make();
}
void h(void) {
    ASSERT(last);
}
""", [(4, 16), (12, 16)])

    def test_preprocessor_directives_interrupt_adjacency(self):
        self.check("""void f(void) {
    bool a = make();
#define VALUE 1
    ASSERT(a);
    bool b = make();
#if VALUE
    ASSERT(b);
#endif
    bool c = make();
    ASSERT(c);
}
""", [(10, 12)])

    def test_assignment_rule_remains_distinct(self):
        self.check("""void f(void) {
    bool value;
    value = calculate();
    ASSERT(value);
    bool initialized = calculate();
    ASSERT(initialized);
}
""", [(6, 12)])

    def test_rule_can_be_exempted_by_config(self):
        self.check("""void f(void) {
    bool ok = validate();
    ASSERT(ok);
}
""", [], "allow-rule STYLE-ASSERT-BOOL-INIT .*\\.c\n")


if __name__ == "__main__":
    unittest.main()
