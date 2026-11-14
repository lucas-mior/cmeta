#!/usr/bin/env python3
"""Assert an assigned variable in the assignment, not the next statement."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):(\d+): error\[STYLE-ASSERT-ASSIGN\]")


class AssertAssignmentTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "assert_assignment.c"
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

    def test_requested_pattern_and_correct_form(self):
        self.check("""void f(System *sys) {
    Input *baseline;
    baseline = cy_create_input(sys, 4, 0.5, 10.0);
    ASSERT(baseline);
    ASSERT((baseline = cy_create_input(sys, 4, 0.5, 10.0)));
}
""", [(4, 12)])

    def test_blank_lines_and_comments_do_not_break_adjacency(self):
        self.check("""void f(void) {
    first = make_first();

    // Explanation of the check.
    ASSERT(first);
    second = make_second(); /* between */
    ASSERT((second));
    third = make_third();
    /* one */
    /* two */
    ASSERT(((third)));
}
""", [(5, 12), (7, 13), (11, 14)])

    def test_intervening_statements_suppress_the_diagnostic(self):
        self.check("""void f(void) {
    first = create();
    use(first);
    ASSERT(first);
    second = create();
    second += 1;
    ASSERT(second);
    third = create();
    other = 1;
    ASSERT(third);
    fourth = create();
    ASSERT(other);
    ASSERT(fourth);
}
""", [])

    def test_only_matching_simple_assignment_and_truth_assertion(self):
        self.check("""void f(void) {
    a = create();
    ASSERT(b);
    a = create();
    ASSERT(!a);
    a += 1;
    ASSERT(a);
    a = create();
    ASSERT(a != NULL);
    a = create();
    ASSERT_EQ(a, expected);
    a = create();
    ASSERT(a && enabled);
    a = create();
    ASSERT(log_result(a));
    a = create();
    log_result(a);
}
""", [])

    def test_nested_blocks_and_control_bodies(self):
        self.check("""void f(bool enabled) {
    if (enabled) {
        nested = make();
        ASSERT(nested);
    }
    outer = make();
    if (enabled) {
        ASSERT(outer);
    }
    if (enabled) lone = make();
    ASSERT(lone);
    while (enabled) {
        loop = make();
        ASSERT(loop);
    }
}
""", [(4, 16), (14, 16)])

    def test_declarations_members_indices_and_other_expressions(self):
        self.check("""void f(void) {
    Thing *created = make();
    ASSERT(created);
    item.value = make();
    ASSERT(item);
    values[0] = make();
    ASSERT(values);
    (plain) = make();
    ASSERT(plain);
    plain = first ? foo() : bar();
    ASSERT(plain);
}
""", [(9, 12), (11, 12)])

    def test_preprocessor_lines_interrupt_adjacency(self):
        self.check("""void f(void) {
    first = make();
#define FLAG 1
    ASSERT(first);
    second = make();
#if FLAG
    ASSERT(second);
#endif
    third = make();
    ASSERT(third);
}
""", [(10, 12)])

    def test_no_pair_across_separate_branches_or_functions(self):
        self.check("""void f(void) {
#if ENABLED
    value = create();
#else
    ASSERT(value);
#endif
}
void g(void) {
    value = create();
}
void h(void) {
    ASSERT(value);
}
""", [])

    def test_multiple_pairs_are_each_reported(self):
        self.check("""void f(void) {
    a = one();
    ASSERT(a);
    a = two();
    ASSERT(a);
    b = three();
    ASSERT(b);
}
""", [(3, 12), (5, 12), (7, 12)])

    def test_rule_can_be_exempted_by_config(self):
        self.check("""void f(void) {
    value = make();
    ASSERT(value);
}
""", [], "allow-rule STYLE-ASSERT-ASSIGN .*\\.c\n")


if __name__ == "__main__":
    unittest.main()
