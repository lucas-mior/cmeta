#!/usr/bin/env python3
"""Prohibit nested ternary operators and suggest if-else instead."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(
    r":(\d+):(\d+): error\[STYLE-TERNARY-NESTED\]: (.*)"
)
MESSAGE = "nested ternary operator; use an if-else statement instead"


class TernaryNestedTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, config="", name="ternary_nested.c"):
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
        found = [(int(line), int(column), msg)
                 for line, column, msg in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found,
                         [(line, col, MESSAGE) for line, col in expected],
                         result.stdout + result.stderr)

    def test_nested_in_condition_true_and_false_branches(self):
        source = """void f(int32 a, int32 b, int32 c, int32 d, int32 e) {
    int32 chained = a ? b : c ? d : e;
    int32 in_false = a ? b : (c ? d : e);
    int32 in_true = a ? (b ? c : d) : e;
    int32 in_true_bare = a ? b ? c : d : e;
    int32 in_cond = (a ? b : c) ? d : e;
    int32 in_call = a ? pick(b ? c : d) : e;
    int32 in_cond_call = pick(a ? b : c) ? d : e;
    int32 triple = a ? 1 : b ? 2 : c ? 3 : 4;
    use(chained, in_false, in_true, in_true_bare,
        in_cond, in_call, in_cond_call, triple);
}
"""
        self.check(source, [
            (2, 31),
            (3, 33),
            (4, 28),
            (5, 32),
            (6, 24),
            (7, 32),
            (8, 33),
            (9, 30),
            (9, 38),
        ])

    def test_non_nested_ternaries_are_allowed(self):
        source = """void f(int32 a, int32 b, int32 c, int32 d) {
    int32 x = a ? 1 : 2;
    int32 y = b ? 3 : 4;
    int32 sum = (a ? 1 : 2) + (b ? 3 : 4);
    call(a ? 1 : 2, b ? 3 : 4);
    for (int32 i = a ? 0 : 1; i < (b ? c : d); i += 1) {
        use(i);
    }
    use(x, y, sum);
}
"""
        self.check(source, [])

    def test_control_headers_and_compound_literals(self):
        source = """void f(int32 a, int32 b, int32 c, int32 d) {
    if (a ? b : (c ? d : 0)) {
        use(a);
    }
    Pair p = a ? (Pair){.x = b ? 1 : 2} : (Pair){0};
    use(p);
}
"""
        self.check(source, [(2, 20), (5, 32)])

    def test_macros_top_level_branches_and_exemptions(self):
        source = """#define MACRO_CHAIN(a, b, c) ((a) ? 1 : (b) ? 2 : (c))
enum {
    GLOBAL_CONST = 1 ? 2 : 0 ? 3 : 4,
};
void f(int32 a, int32 b) {
#if defined(OPT)
    int32 x = a ? 1 : b ? 2 : 3;
#else
    int32 x = a ? 1 : 2;
#endif
    char *s = "a ? b : c ? d : e";
    use(x, s);
}
"""
        self.check(source, [(7, 25)])
        self.check(source, [], config="allow-rule STYLE-TERNARY-NESTED .*\n")
        self.check(source, [], name="generated.meta.h")


if __name__ == "__main__":
    unittest.main()
