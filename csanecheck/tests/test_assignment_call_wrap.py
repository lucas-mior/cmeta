#!/usr/bin/env python3
"""Prefer argument wrapping to a break after = at equal line count."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[FMT-ASSIGN-CALL-WRAP\]")


class AssignmentCallWrapTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def check(self, source, expected, name="assignment_call.c", config=""):
        path = self.root / name
        config_path = self.root / "csanecheck.conf"
        path.write_text(source, encoding="utf-8")
        config_path.write_text(config, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--config", str(config_path),
             "--file", str(path)], cwd=ROOT, capture_output=True,
            text=True, check=False, timeout=10,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        actual = [int(number) for number in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(actual, expected, result.stdout + result.stderr)

    def test_reported_example_and_corrected_layout(self):
        self.check('''void f(void) {
                int32 name_len =
                    SNPRINTF(data->names[slot], "tf_y%d_u%d_b%d", j, i, k);
}
''', [2])
        self.check('''void f(void) {
                int32 name_len = SNPRINTF(data->names[slot],
                                          "tf_y%d_u%d_b%d", j, i, k);
}
''', [])

    def test_minimum_three_top_level_arguments(self):
        self.check('''void f(void) {
    result_with_long_destination =
        calculate_with_a_long_name();
    result_with_long_destination =
        calculate_with_a_long_name(first);
    result_with_long_destination =
        calculate_with_a_long_name(first_variable, second_variable);
    result_with_long_destination =
        calculate_with_a_long_name(fn(a, b), second_variable);
    result_with_long_destination =
        calculate_with_a_long_name(first, second, third);
    result_with_long_destination =
        calculate_with_a_long_name(fn(a, b), c, second_variable);
}
''', [10, 12])

    def test_three_and_four_line_calls(self):
        self.check('''void f(void) {
    result =
        calculate_with_a_long_name(first, second, third,
                                   fourth, fifth, sixth);
    result =
        calculate_with_a_long_name(first, second,
                                   third, fourth,
                                   fifth, sixth);
}
''', [2, 5])

    def test_other_assignment_targets_and_global(self):
        self.check('''int32 output_value =
    calculate_with_a_long_name(first, second, third, fourth, fifth);
void f(void) {
    result.field =
        calculate_with_a_long_name(first, second, third, fourth, fifth);
    outputs[index] =
        calculate_with_a_long_name(first, second, third, fourth, fifth);
    result =
        context->nested.callback(first, second, third, fourth, fifth, sixth);
    result =
        context.callback(first, second, third, fourth, fifth, sixth, seventh);
}
''', [1, 4, 6, 8, 10])

    def test_no_line_count_preserving_layout(self):
        self.check('''void f(void) {
    value =
        some_call(first_argument_that_cannot_fit_beside_the_function_name,
                  second);
    value =
        very_long_function_name_that_prevents_the_first_argument_from_fitting(
            a, b, c);
    value =
        calculate(a_really_long_argument_that_wont_fit_with_the_prefix, b);
    value =
        calculate(one_really_long_argument_without_other_arguments);
    value =
        calculate();
}
''', [])

    def test_other_expression_forms_not_mistaken_for_direct_calls(self):
        self.check('''void f(void) {
    value =
        compute(a, b) + offset;
    value +=
        calculate(first, second, third, fourth, fifth, sixth);
    value =
        (calculate(first, second, third, fourth, fifth, sixth));
    value =
        array[index];
}
''', [])

    def test_comments_directives_and_trailing_code(self):
        self.check('''void f(void) {
    value = /* must keep comment */
        compute(first, second, third, fourth, fifth, sixth);
    value =
#if defined(OPT)
        compute(first, second, third, fourth, fifth, sixth);
#else
        compute(first, second, third);
#endif
    value =
        compute(first, second, third, fourth, fifth, sixth); /* note */
}
''', [])

    def test_rule_suppression_and_generated_headers(self):
        source = '''void f(void) {
    result_value =
        compute_with_long_name(first, second, third, fourth, fifth, sixth);
}
'''
        self.check(source, [2])
        self.check(source, [], config="allow-rule FMT-ASSIGN-CALL-WRAP .*\n")
        self.check(source, [], name="generated.meta.h")

    def test_no_extra_lines_even_with_narrow_limit(self):
        self.check('''void f(void) {
    value =
        compute_with_long_name(a, b, c, d, e, f, g);
}
''', [], config="columns .* 40\n")


if __name__ == "__main__":
    unittest.main()
