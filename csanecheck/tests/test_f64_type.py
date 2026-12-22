#!/usr/bin/env python3
"""Treat f64 as a built-in primitive type alongside double."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):(\d+): error\[([A-Z0-9-]+)\]")
LAYOUT = re.compile(r"group=LAYOUT status=(\w+) .* unresolved=(\d+)")


class F64PrimitiveTypeTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "f64_sample.c"
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def run_checker(self, source, extra=()):
        self.path.write_text(source, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--file", str(self.path),
             *extra],
            cwd=ROOT, capture_output=True, text=True, check=False,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        return result

    def test_f64_declarations_pointers_casts_and_coverage_are_clean(self):
        source = """f64 *
scale_values(f64 *values, f64 factor, int32 count) {
    f64 *cursor = values;
    f64 total = (f64)-factor + (f64)*cursor;
    f64 fixed[4] = {0};

    {
        f64 local_copy = total;
        use(local_copy);
    }
    if (cursor) {
        for (int32 i = 0; i < count; i += 1) {
            cursor[i] = factor*fixed[0];
        }
    }
    return cursor;
}
"""
        result = self.run_checker(source, ("--rule-coverage",))
        found = DIAGNOSTIC.findall(result.stdout)
        self.assertEqual(found, [], result.stdout + result.stderr)
        match = LAYOUT.search(result.stdout)
        self.assertIsNotNone(match, result.stdout)
        self.assertEqual(match.groups(), ("checked", "0"), result.stdout)

    def test_f64_triggers_pointer_cast_declaration_and_style_rules(self):
        source = """void proto(f64, f64);

void
f(f64 *ptr, f64 value) {
    f64* bad_spacing = ptr;
    f64 a, b;
    f64 cast_gap = (f64) value;
    f64 postponed;
    postponed = value;
    if (ptr != NULL) {
        use(bad_spacing, a, b, cast_gap, postponed);
    }
}
"""
        result = self.run_checker(source)
        rules = [rule for _, _, rule in DIAGNOSTIC.findall(result.stdout)]
        self.assertIn("STYLE-DECL-PARAM-NAME", rules, result.stdout)
        self.assertIn("FMT-POINTER-SPACING", rules, result.stdout)
        self.assertIn("AST-DECL-ONE", rules, result.stdout)
        self.assertIn("FMT-CAST-SPACING", rules, result.stdout)
        self.assertIn("STYLE-POSTPONED-INIT", rules, result.stdout)
        self.assertIn("STYLE-POINTER-NE-NULL", rules, result.stdout)
        self.assertNotIn("FMT-MULTIPLY", rules, result.stdout)


if __name__ == "__main__":
    unittest.main()
