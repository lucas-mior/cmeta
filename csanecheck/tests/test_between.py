#!/usr/bin/env python3
"""Prohibit manual inclusive/out-of-range bounds checks when BETWEEN applies."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(
    r":(\d+):(\d+): error\[STYLE-BETWEEN\]: (.*)"
)
IN_RANGE = "use BETWEEN(value, min, max) for inclusive bounds"
OUT_OF_RANGE = "use !BETWEEN(value, min, max) for out-of-range bounds"


class BetweenStyleTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, config="", name="between_style.c"):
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
        self.assertEqual(found, expected, result.stdout + result.stderr)

    def test_multi_clause_out_of_range_and_between_replacement(self):
        bad = """int32
validate(Model *model) {
    if (model->nstates < 0 || model->nstates > CY_MAX_NSTATES
        || model->ninputs < 0 || model->ninputs > CY_MAX_NINPUTS
        || model->noutputs < 0 || model->noutputs > CY_MAX_NOUTPUTS
        || model->nevents < 0 || model->nevents > CY_MAX_NEVENTS) {
        return -1;
    }

    return 0;
}
"""
        self.check(bad, [
            (3, 9, OUT_OF_RANGE),
            (4, 12, OUT_OF_RANGE),
            (5, 12, OUT_OF_RANGE),
            (6, 12, OUT_OF_RANGE),
        ])

        good = """int32
validate(Model *model) {
    if (!BETWEEN(model->nstates, 0, CY_MAX_NSTATES)
        || !BETWEEN(model->ninputs, 0, CY_MAX_NINPUTS)
        || !BETWEEN(model->noutputs, 0, CY_MAX_NOUTPUTS)
        || !BETWEEN(model->nevents, 0, CY_MAX_NEVENTS)) {
        return -1;
    }

    return 0;
}
"""
        self.check(good, [])

    def test_inclusive_and_out_of_range_variants(self):
        source = """bool
check_bounds(int32 x, int32 a, int32 b) {
    bool r1 = x >= a && x <= b;
    bool r2 = a <= x && x <= b;
    bool r3 = x <= b && x >= a;
    bool r4 = b >= x && x >= a;
    bool r5 = (x < a) || (x > b);
    bool r6 = x > b || x < a;
    return r1 || r2 || r3 || r4 || r5 || r6;
}
"""
        self.check(source, [
            (3, 15, IN_RANGE),
            (4, 15, IN_RANGE),
            (5, 15, IN_RANGE),
            (6, 15, IN_RANGE),
            (7, 16, OUT_OF_RANGE),
            (8, 15, OUT_OF_RANGE),
        ])

    def test_char_literal_bounds_are_exempt(self):
        source = """uint32
parse_hex_digit(char c) {
    if ((c >= '0') && (c <= '9')) {
        return (uint32)(c - '0');
    }
    if ((c >= 'a') && (c <= 'f')) {
        return (uint32)(c - 'a' + 10);
    }
    if ((c >= 'A') && (c <= 'F')) {
        return (uint32)(c - 'A' + 10);
    }
    if (c < '0' || c > '9') {
        return 0;
    }
    if (('a' <= c) && (c <= 'z')) {
        return 1;
    }
    if ((c >= (uint8)'0') && (c <= (uint8)'9')) {
        return 2;
    }
    if ((c >= ' ') && (c <= 0x7e)) {
        return 3;
    }

    return 99;
}
"""
        self.check(source, [])

    def test_non_equivalent_ranges_and_exemptions(self):
        source = """#define BETWEEN(x, a, b) ((a) <= (x) && (x) <= (b))
#define ASSERT_BETWEEN(x, a, b) ASSERT((a) <= (x) && (x) <= (b))

bool
edge_cases(int32 x, int32 n, int32 first, int32 last) {
    ASSERT(x >= 0 && x <= n);
    if (x < 0 || x >= n) {
        return false;
    }
    if (x >= 0 && x < n) {
        return false;
    }
    if (x > 0 && x < n) {
        return false;
    }
    if (x <= 0 || x > n) {
        return false;
    }
    if (first < 0 || last < first) {
        return false;
    }

    return true;
}
"""
        self.check(source, [])

    def test_config_suppression_and_meta_header_exemption(self):
        source = """bool
f(int32 x) {
    return x >= 0 && x <= 10;
}
"""
        self.check(source, [(3, 12, IN_RANGE)])
        self.check(source, [], config="allow-rule STYLE-BETWEEN .*\n")
        self.check(source, [], name="generated.meta.h")


if __name__ == "__main__":
    unittest.main()
