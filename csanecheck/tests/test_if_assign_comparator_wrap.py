#!/usr/bin/env python3
"""FMT-IF-ASSIGN-COMPARATOR-WRAP: prefer arg/assignment wrap over comparator."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[FMT-IF-ASSIGN-COMPARATOR-WRAP\]")


class IfAssignComparatorWrapTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "if_assign_comparator_wrap.c"

    def check(self, source, expected, name=None):
        path = self.path if name is None else self.path.with_name(name)
        path.write_text(source, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--file", str(path)],
            cwd=ROOT, text=True, capture_output=True, check=False,
            timeout=5,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        found = [int(line) for line in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)
        return result.stdout

    def test_guideline_rule3_bad_and_good(self):
        self.check('''void f(void) {
    if ((status = some_function_is_very_long(argument_too_long_wont_fit_here,
                                             other1, other2, other3, other4))
            < 0) {
        work();
    }
}
''', [4])
        self.check('''void f(void) {
    if ((status =
            some_function_is_very_long_still(argument_too_long_wont_fit_here,
                                             other1, other2,
                                             other3, other4)) < 0) {
        work();
    }
}
''', [])

    def test_guideline_rule4_last_resource_allowed(self):
        self.check('''void f(void) {
    if ((status =
            some_function_is_very_long_still(argument_too_long_wont_fit_here,
                                             other_argument_too_long,
                                             other_argument_too_long_long))
            < 0) {
        work();
    }
}
''', [])

    def test_break_at_assignment_needed_for_long_final_argument(self):
        self.check('''void f(void) {
    if ((status = boiler_nmpc_split_run_model(cost,
                                              BOILER_NMPC_SPLIT_COMBUSTION))
        < 0) {
        work();
    }
}
''', [4])
        self.check('''void f(void) {
    if ((status =
            boiler_nmpc_split_run_model(cost,
                                        BOILER_NMPC_SPLIT_COMBUSTION)) < 0) {
        work();
    }
}
''', [])

    def test_single_line_call_with_wrapped_comparator_can_wrap_args(self):
        self.check('''void f(void) {
    if ((status = cy_example_simulation_inputs_apply(args, sys, file_input))
        < 0) {
        work();
    }
}
''', [3])

    def test_already_broken_assignment_can_still_wrap_args(self):
        self.check('''void f(void) {
    if ((status =
            some_function_is_very_long_still(argument_too_long_wont_fit_here,
                                             other1, other2, other3, other4))
            < 0) {
        work();
    }
}
''', [5])

    def test_zero_arg_call_can_break_after_assignment(self):
        self.check('''void f(void) {
    if ((status = very_long_zero_argument_function_name_that_hits_margin())
        < 0) {
        work();
    }
}
''', [3])

    def test_direct_join_reported_only_by_comparator_wrap(self):
        output = self.check('''void f(void) {
    if ((status = CY_OPTIONS_GET_FOR_GROUP(generic, "composite", name,
                                           &integer))
        < 0) {
        work();
    }
}
''', [])
        self.assertIn("error[FMT-IF-COMPARATOR-WRAP]", output)

    def test_whole_header_fit_reported_only_by_if_wrap(self):
        output = self.check('''void f(void) {
    if ((status = call(a, b))
        < 0) {
        work();
    }
}
''', [])
        self.assertIn("error[FMT-IF-WRAP]", output)

    def test_non_call_rhs_and_compound_conditions_excluded(self):
        self.check('''void f(void) {
    if ((status = very_long_value_a + very_long_value_b + very_long_value_c)
        < 0) {
        work();
    }
    if ((status = some_function_is_very_long(argument_too_long_wont_fit_here,
                                             other1, other2, other3, other4))
        < 0 && ready) {
        work();
    }
}
''', [])


if __name__ == "__main__":
    unittest.main()
