#!/usr/bin/env python3
"""Detect removable lines in direct call argument wrapping."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[FMT-CALL-FEWER-LINES\]")


class CallFewerLinesTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def check(self, source, expected, name="calls.c", config=""):
        path = self.root / name
        config_path = self.root / "csanecheck.conf"
        path.write_text(source, encoding="utf-8")
        config_path.write_text(config, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--config",
             str(config_path), "--file", str(path)], cwd=ROOT,
            capture_output=True, text=True, check=False, timeout=15,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        actual = [int(number) for number in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(actual, expected, result.stdout + result.stderr)
        return result.stdout

    def test_reported_example_and_corrected_layout(self):
        self.check('''void f(void) {
            fixture_metadata_path(base_name, ".pass.not_contains",
                                  not_contains_path,
                                  SIZEOF(not_contains_path));
}
''', [2])
        output = self.check('''void f(void) {
            fixture_metadata_path(base_name, ".pass.not_contains",
                                  not_contains_path, SIZEOF(not_contains_path));
}
''', [])
        self.assertNotIn("error[", output)

    def test_two_and_three_line_layouts_preserved(self):
        self.check('''void f(void) {
    foo(first_argument_with_a_very_long_name, second_argument,
        third_argument, fourth_argument);
    foo(first_argument_with_a_very_long_name,
        second_argument, third_argument,
        fourth_argument);
}
''', [4])

    def test_four_lines_can_become_two(self):
        self.check('''void f(void) {
    foo(first_argument_with_a_long_name, second_argument_with_a_long_name,
        third,
        fourth,
        fifth, sixth);
}
''', [2])

    def test_returns_and_assignments(self):
        self.check('''void f(void) {
    return function_with_long_name(first_argument_medium_long,
                                   second_argument,
                                   third_argument, fourth_argument);
    int32 x = calculate(first_argument_medium_long,
                        second_argument,
                        third_argument, fourth_argument);
}
''', [2, 5])

    def test_nested_call_is_one_argument(self):
        self.check('''void f(void) {
    foo(outer(a, b), second_argument_with_a_very_long_name,
        third_argument,
        fourth_argument_with_another_long_name);
}
''', [2])

    def test_do_not_reformat_multiline_nested_argument(self):
        self.check('''void f(void) {
    foo(outer(first_very_long_name,
              second_very_long_name), third_argument,
        fourth_argument,
        fifth_argument);
}
''', [])

    def test_no_line_reduction_at_narrow_column_limit(self):
        self.check('''void f(void) {
    foo(aaaaaaaaaa, bbbbbbbbbb,
        cccccccccc,
        dddddddddd);
}
''', [], config="columns .* 26\n")

    def test_comments_and_preprocessor_excluded(self):
        self.check('''void f(void) {
    foo(first, second, /* comment prevents movement */
        third,
        fourth);
    foo(first, second,
#if defined(OPT)
        third,
#else
        fourth,
#endif
        fifth);
}
''', [])

    def test_related_arguments_use_an_alternate_valid_grouping(self):
        self.check('''void f(void) {
            fmt_strftime_write_name(sink,
                                    locale->weekday,
                                    LENGTH(locale->weekday),
                                    time_info->tm_wday);
}
''', [2])
        self.check('''void f(void) {
            fmt_strftime_write_name(sink,
                                    locale->weekday, LENGTH(locale->weekday),
                                    time_info->tm_wday);
}
''', [])

        self.check('''void f(void) {
    work(prefix,
         holder->long_name,
         holder->long_name_len,
         tail);
}
''', [], config="columns .* 46\n")

    def test_format_string_layout_is_preserved(self):
        self.check('''void f(void) {
    assert_error(file, line, func,
                 "[%s%d]%s = %.17g %s %.17g = %s[%s%d]\\n",
                 type1, bits1, name1, var1, sym, var2, name2, type2, bits2);
}
''', [])

    def test_string_pair_cannot_share_lines_with_other_arguments(self):
        self.check('''void f(void) {
    work(a,
         "123456789",
         "abcdefgh",
         last_arg);
}
''', [], config="columns .* 29\n")

    def test_single_line_preference_remains_separate(self):
        output = self.check('''void f(void) {
    foo(a,
        b,
        c);
}
''', [])
        self.assertIn("FMT-CALL-WRAP", output)

    def test_suppression_and_generated_headers(self):
        source = '''void f(void) {
    foo(first_argument_with_a_long_name, second_argument,
        third_argument,
        fourth_argument, fifth_argument);
}
'''
        self.check(source, [2])
        self.check(source, [], config="allow-rule FMT-CALL-FEWER-LINES .*\n")
        self.check(source, [], name="generated.meta.h")


if __name__ == "__main__":
    unittest.main()
