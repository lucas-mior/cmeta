#!/usr/bin/env python3
"""Ternary expressions either fit on one line or align '?' and ':'."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(
    r":(\d+):(\d+): error\[(FMT-TERNARY-(?:ALIGN|WRAP))\]"
)


class TernaryWrapTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, config="", name="ternary.c"):
        path = self.root / name
        config_path = self.root / "csanecheck.conf"
        path.write_text(source, encoding="utf-8")
        config_path.write_text(config, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--config", str(config_path),
             "--file", str(path)],
            cwd=ROOT, capture_output=True, text=True, check=False,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        found = [(int(line), int(column), rule)
                 for line, column, rule in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)

    def test_user_example(self):
        source = """void f(void) {
    if (1) {
        if (1) {
            if (1) {
                if (!semantics) {
                    semantics = source->semantics ? source->semantics
                        : CY_INPUT_LINEAR;
                }
                if (!semantics) {
                    semantics = source->semantics ? source->semantics
                                                  : CY_INPUT_LINEAR;
                }
                if (!semantics) {
                    semantics = source->semantics
                                ? source->semantics
                                : CY_INPUT_LINEAR;
                }
                semantics = a ? b : c;
            }
        }
    }
}
"""
        self.check(source, [(7, 25, "FMT-TERNARY-ALIGN")])

    def test_same_line_operators_with_wrapped_condition_or_branch(self):
        source = """void f(void) {
    int32 a = very_long_condition_name_that_forces_wrapping_across_lines
              ? first_value : second_value;
    int32 b = first_condition_that_is_very_long_here
              && second_condition_that_is_also_long ? first_val : second_val;
    int32 c = very_long_condition_here ? first_long_value_name :
              second_long_value_name_that_exceeds_eighty_columns;
    int32 d = condition_is_long ? first_val : compute_value(first_long_argument,
                                                            second_long_argument);
    int32 e = condition_is_long ? first_long_term_value
                                  + second_long_term_value : fallback_long_value;
    int32 f = long_condition_exceeding_column_limit_overall_here ?
                                                             x : fallback_value;
}
"""
        self.check(source, [
            (3, 29, "FMT-TERNARY-ALIGN"),
            (5, 65, "FMT-TERNARY-ALIGN"),
            (6, 64, "FMT-TERNARY-ALIGN"),
            (8, 45, "FMT-TERNARY-ALIGN"),
            (11, 60, "FMT-TERNARY-ALIGN"),
            (13, 64, "FMT-TERNARY-ALIGN"),
        ])

    def test_aligned_multiline_exceeding_column_limit_is_allowed(self):
        source = """void f(void) {
    int32 a = very_long_condition_expression_here ? first_long_branch_value
                                                  : second_long_branch_value;
    int32 b = very_long_condition_expression_here
              ? first_long_branch_value
              : second_long_branch_value;
    int32 c = (first_very_long_condition_part
               && second_very_long_condition_part)
              ? first_branch_value
              : second_branch_value;
    int32 d = condition ? compute_first_branch_value(argument_one,
                                                     argument_two)
                        : compute_second_branch_value(argument_three,
                                                      argument_four);
    Pair p = condition ? (Pair){.first = 1, .second = 2}
                       : (Pair){.first = 3, .second = 4};
}
"""
        self.check(source, [])

    def test_wrap_when_ternary_fits_on_one_line(self):
        source = """void f(void) {
    int32 a = cond
              ? x
              : y;
    int32 b = cond ? x
        : y;
    int32 c = cond
        ? x : y;
    int32 d = cond ? x : y;
}
"""
        self.check(source, [
            (3, 15, "FMT-TERNARY-WRAP"),
            (6, 9, "FMT-TERNARY-ALIGN"),
            (5, 20, "FMT-TERNARY-WRAP"),
            (8, 13, "FMT-TERNARY-ALIGN"),
            (8, 9, "FMT-TERNARY-WRAP"),
        ])

    def test_wrap_exact_column_boundary(self):
        prefix = "    int32 x = cond ? "
        middle = "a"
        suffix = ";"
        # Flattened: "    int32 x = cond ? a : " + false_val + ";"
        base_len = len(prefix) + len(middle) + len(" : ") + len(suffix)
        fit_false = "b"*(80 - base_len)
        over_false = "b"*(81 - base_len)
        col = prefix.index("?")
        source = (
            "void f(void) {\n"
            + prefix + middle + "\n"
            + " "*col + ": " + fit_false + suffix + "\n"
            + prefix + middle + "\n"
            + " "*col + ": " + over_false + suffix + "\n"
            + "}\n"
        )
        self.check(source, [(2, col + 1, "FMT-TERNARY-WRAP")])

    def test_column_limit_and_exemptions(self):
        source = """void f(void) {
    int32 value = condition_name
                  ? first_option
                  : second_option;
    int32 bad = condition_name ? first_option
        : second_option;
}
"""
        self.check(source, [
            (3, 19, "FMT-TERNARY-WRAP"),
            (6, 9, "FMT-TERNARY-ALIGN"),
            (5, 32, "FMT-TERNARY-WRAP"),
        ])
        self.check(source, [(6, 9, "FMT-TERNARY-ALIGN")],
                   config="column-limit 40\n")
        self.check(source, [(6, 9, "FMT-TERNARY-ALIGN")],
                   config="allow-rule FMT-TERNARY-WRAP .*\n")
        self.check(source, [(3, 19, "FMT-TERNARY-WRAP"),
                            (5, 32, "FMT-TERNARY-WRAP")],
                   config="allow-rule FMT-TERNARY-ALIGN .*\n")
        self.check(source, [], name="generated.meta.h")

    def test_nested_and_chained_ternaries(self):
        source = """void f(void) {
    int32 chained_ok = first_very_long_condition ? first_long_value
                                                 : second_long_condition ? second_val
                                                                         : third_val;
    int32 vertical_ok = first_very_long_condition
                        ? first_long_value
                        : second_very_long_condition
                        ? second_long_value
                        : third_long_value;
    int32 chained_bad = first_very_long_condition ? first_long_value
        : second_long_condition ? second_long_value
        : third_long_value;
    int32 inner_single = very_long_outer_condition_expression
                         ? very_long_outer_true_branch_value
                         : short_cond ? val_a : val_b;
    int32 nested_true = very_long_outer_condition ? (inner_long_cond ? inner_a
                                                                     : inner_b)
                                                  : outer_long_fallback_value;
    switch (x) {
    case 1 ? 2 : 3:
        break;
    }
}
"""
        self.check(source, [
            (11, 9, "FMT-TERNARY-ALIGN"),
            (12, 9, "FMT-TERNARY-ALIGN"),
            (11, 33, "FMT-TERNARY-WRAP"),
        ])

    def test_condition_boundaries_ignore_preceding_statements(self):
        source = """void f(void) {
    if (ready)
        a ? b : c;
    if (ready)
        (a) ? b : c;
    if (ready)
        -a ? b : c;
    if (ready)
        *p ? b : c;
    return
        a ? b : c;
    int32 x =
        a ? b : c;
    call(first_arg,
         a ? b : c);
    int32 cast_wrapped = (int32)
        long_expression_value_here ? first_long_value_name : second_long_value_name;
    int32 sizeof_wrapped = sizeof(int32)*2
        ? first_long_value_name_here : second_long_value_name_here;
}
"""
        self.check(source, [
            (17, 60, "FMT-TERNARY-ALIGN"),
            (19, 38, "FMT-TERNARY-ALIGN"),
        ])

    def test_macros_comments_directives_and_strings(self):
        source = """#define GOOD_ONE(a, b, c) ((a) ? (b) : (c))
#define GOOD_MULTI(a, b, c) ((a) ? (b) \\
                                 : (c))
#define BAD_MULTI(a, b, c) ((a) ? (b) \\
    : (c))
#define BAD_SAME_LINE(a, b, c) ((a) \\
    ? (b) : (c))
void f(void) {
    int32 kept = cond /* comment */
                 ? a
                 : b;
    char *text = "cond ? a\\n    : b";
    // cond ? a
    //     : b;
#if defined(A)
    int32 branch_bad = very_long_condition_one ? very_long_value_one
        : very_long_value_two;
#else
    int32 branch_good = very_long_condition_one ? very_long_value_one
                                                : very_long_value_two;
#endif
}
"""
        self.check(source, [
            (5, 5, "FMT-TERNARY-ALIGN"),
            (7, 11, "FMT-TERNARY-ALIGN"),
            (17, 9, "FMT-TERNARY-ALIGN"),
        ])


if __name__ == "__main__":
    unittest.main()
