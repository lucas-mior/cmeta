#!/usr/bin/env python3
"""ASSERT(isfinite(value)) should use ASSERT_FINITE."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[STYLE-ASSERT-FINITE\]")


class AssertFiniteTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "assert_finite.c"
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, options=()):
        self.path.write_text(source, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--file", str(self.path),
             *options],
            cwd=ROOT, capture_output=True, text=True, check=False,
            timeout=10,
        )
        found = [int(line) for line in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)
        self.assertIn(result.returncode, (0, 1), result.stderr)

    def test_direct_and_wrapped_calls(self):
        self.check('''void sample(double value, double *x, int32 i) {
    ASSERT(isfinite(value));
    ASSERT((isfinite(value)));
    ASSERT(/* check */ isfinite((x[i])));
    ASSERT(isfinite(hypot(value, x[i]) + 1.0));
    ASSERT_FINITE(value);
}
''', [2, 3, 4, 5])

    def test_other_expressions_are_not_equivalent(self):
        self.check('''void sample(double a, double b, bool ok) {
    ASSERT(!isfinite(a));
    ASSERT(isfinite(a) && isfinite(b));
    ASSERT(ok || isfinite(a));
    ASSERT(isfinite(a) == ok);
    ASSERT(isfinite(a) ? ok : false);
    ASSERT(helper(isfinite(a)));
    ASSERT(ops.isfinite(a));
    ASSERT(isnan(a));
    ASSERT_CUSTOM(isfinite(a));
    if (isfinite(a)) { use(); }
    // ASSERT(isfinite(a));
}
''', [])

    def test_macro_replacement_and_conditional_branches(self):
        self.check('''#define CHECK_FINITE(a) ASSERT(isfinite(a))
#if FEATURE
void sample(double a) {
    ASSERT(isfinite(a));
}
#else
void sample(double a) {
    ASSERT(isfinite(a));
}
#endif
''', [1, 4, 8])

    def test_allow_rule_exemption(self):
        config = Path(self.temp.name) / "csane.conf"
        config.write_text("allow-rule STYLE-ASSERT-FINITE .*\\.c$\n",
                          encoding="utf-8")
        source = '''void sample(double a) {
    ASSERT(isfinite(a));
}
'''
        self.check(source, [2])
        self.check(source, [], ("--config", str(config)))


if __name__ == "__main__":
    unittest.main()
