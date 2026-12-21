#!/usr/bin/env python3
"""Prohibit repeated ternary expressions with the same condition."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(
    r":(\d+):(\d+): error\[STYLE-TERNARY-SAME-COND\]: (.*)"
)
MESSAGE = "duplicate ternary condition; use an if-else statement instead"


class TernarySameConditionTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, config="", name="ternary_dup.c"):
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

    def test_consecutive_statements_and_parenthesized_condition(self):
        source = """void f(int32 cond, int32 a, int32 b) {
    int32 first = cond ? a : b;
    int32 second = cond ? b : a;
    int32 third = (cond) ? a + 1 : b + 1;
}
"""
        self.check(source, [(3, 25), (4, 26)])

    def test_same_statement_duplicates(self):
        source = """void f(int32 c1, int32 c2, int32 c3, int32 c4, int32 c5,
       int32 x, int32 y) {
    call(c1 ? x : y, c1 ? y : x);
    int32 sum = (c2 ? x : 0) + (c2 ? y : 1);
    for (int32 i = c3 ? 0 : 1; i < (c3 ? x : y); i += 1) {
        use(i);
    }
    int32 nested = c4 ? (c4 ? x : y) : 0;
    if (sum)
        call(c5 ? x : y, c5 ? y : x);
}
"""
        self.check(source, [(3, 25), (4, 36), (5, 40), (8, 29), (10, 29)])

    def test_different_or_non_consecutive_conditions_are_allowed(self):
        source = """void f(int32 a, int32 b, int32 x, int32 y) {
    int32 first = a ? x : y;
    int32 second = b ? x : y;
    int32 third = a ? y : x;
    use(first, second, third);
    int32 fourth = a ? 1 : 2;
    if (b) {
        int32 inside = a ? 3 : 4;
        use(inside);
    }
    int32 after_if = a ? 5 : 6;
    switch (x) {
    case 0:
        first = a ? 1 : 2;
    case 1:
        second = a ? 3 : 4;
        break;
    }
}
"""
        self.check(source, [])

    def test_consecutive_statement_into_control_header(self):
        source = """void f(int32 k, int32 j, int32 depth, int32 other) {
    int32 between = k < j ? depth : other;
    for (int32 m = (k < j ? k : j) + 1; m < (k > j ? k : j); m += 1) {
        use(m, between);
    }
    int32 after = k < j ? 1 : 2;
}
"""
        self.check(source, [(3, 27)])

    def test_mutated_condition_is_not_flagged(self):
        source = """void f(int32 x, Node *p, Ctx *ctx, int32 *arr, int32 i) {
    x = x > 0 ? x - 1 : 0;
    int32 y = x > 0 ? 1 : 2;
    p = p ? p->next : NULL;
    int32 z = p ? p->val : 0;
    ctx->flag = ctx->flag ? 0 : 1;
    int32 w = ctx->flag ? 1 : 2;
    arr[i] = arr[i] > 0 ? arr[i] - 1 : 0;
    int32 v = arr[i] > 0 ? 1 : 2;
    ctx->first = ctx->flag ? 1 : 2;
    ctx->second = ctx->flag ? 3 : 4;
    int32 local = ctx->flag ? 5 : 6;
    use(y, z, w, v, local);
}
"""
        self.check(source, [(11, 29), (12, 29)])

    def test_preprocessor_branches_and_exemptions(self):
        source = """void f(int32 cond) {
#if defined(A)
    int32 a = cond ? 1 : 2;
    int32 b = cond ? 3 : 4;
#else
    int32 c = cond ? 5 : 6;
#endif
    int32 d = cond ? 7 : 8;
#if defined(B)
    int32 e = cond ? 9 : 10;
#endif
}
"""
        self.check(source, [(4, 20)])
        self.check(source, [], config="allow-rule STYLE-TERNARY-SAME-COND .*\n")
        self.check(source, [], name="generated.meta.h")


if __name__ == "__main__":
    unittest.main()
