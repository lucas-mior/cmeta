#!/usr/bin/env python3
"""Generic arrays must be zeroed with ARRAY_ZERO, not memset64."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[STYLE-ARRAY-ZERO\]")


class ArrayZeroTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "array_zero.c"
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, extra=()):
        self.path.write_text(source, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--file", str(self.path), *extra],
            cwd=ROOT, capture_output=True, text=True, check=False,
            timeout=5,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        found = [int(line) for line in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)

    def test_products_with_array_len(self):
        self.check("""void f(int32 *array, struct State *state, int32 i) {
    memset64(array, 0, SIZEOF(*array)*ARRAY_LEN(array));
    memset64(array, 0, ARRAY_LEN(array)*SIZEOF(*array));
    memset64(array, 0, 4*ARRAY_LEN(array));
    memset64((array), (0), (2*SIZEOF(*array)*(ARRAY_LEN((array)))));
    memset64(array, 0, (int64)ARRAY_LEN(array)*SIZEOF(*array));
    memset64(state->items[i], 0,
             /* bytes */ ARRAY_LEN(state->items[i])*SIZEOF(int32));
    ARRAY_ZERO(array);
}
""", [2, 3, 4, 5, 6, 7])

    def test_other_calls(self):
        self.check("""void f(int32 *array, int32 *other, int32 n) {
    memset64(array, 1, SIZEOF(*array)*ARRAY_LEN(array));
    memset64(array, 0, SIZEOF(*array)*ARRAY_LEN(other));
    memset64(array, 0, SIZEOF(*array)*n);
    memset64(array, 0, SIZEOF(*array)*ARRAY_CAPACITY(array));
    memset64(array, 0, SIZEOF(*array)*(ARRAY_LEN(array) - 1));
    memset64(array, 0, SIZEOF(*array)*ARRAY_LEN(array) + n);
    memset64(array, 0, SIZEOF(*array)*ARRAY_LEN(array)/2);
    memset64(array + 1, 0, SIZEOF(*array)*ARRAY_LEN(array));
    memset64(array, 0, SIZEOF(array));
    memset64(array, 0, ARRAY_LEN(array));
    memset64(array, 0);
    memcpy64(array, 0, SIZEOF(*array)*ARRAY_LEN(array));
}
""", [])

    def test_macros(self):
        self.check("""#define ARRAY_ZERO(ARRAY) \\
    memset64((ARRAY), 0, ARRAY_LEN(ARRAY)*SIZEOF(*(ARRAY)))
#define MY_ZERO(ARRAY) \\
    memset64((ARRAY), 0, ARRAY_LEN(ARRAY)*SIZEOF(*(ARRAY)))
""", [4])

    def test_exemption(self):
        source = ("void f(int32 *a) "
                  "{ memset64(a, 0, ARRAY_LEN(a)*SIZEOF(*a)); }\n")
        self.check(source, [1])
        config = Path(self.temp.name) / "csanecheck.conf"
        config.write_text("allow-rule STYLE-ARRAY-ZERO .*\\.c$\n",
                          encoding="utf-8")
        self.check(source, [], ("--config", str(config)))


if __name__ == "__main__":
    unittest.main()
