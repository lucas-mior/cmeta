#!/usr/bin/env python3
"""Line breaks inside ASSERT_CLOSE with a tolerance."""

import re
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[((?:FMT|ASSIGN|CALL)-[A-Z-]+)\]: (\w+)")
RULE = "FMT-ASSERT-CLOSE-ARGS"
CALL = "    ASSERT_CLOSE("
PAD = " "*len(CALL)
A = "result.states[PENDULUM_X_THETA]"
B = "truth[PENDULUM_X_THETA]"
LONG = "very_long_name_of_the_tolerance"


class AssertCloseArgsTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, body, expected, prefix="static void\nf(void) {\n",
              suffix="    return;\n}\n"):
        """Every formatting finding: (line in the body, rule, first word)."""
        path = Path(self.temp.name) / "fixture.c"
        path.write_text(prefix + body + suffix, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--file", str(path)],
            cwd=ROOT, capture_output=True, text=True, check=False,
            timeout=10,
        )
        self.assertIn(result.returncode, (0, 1), result.stdout + result.stderr)
        offset = prefix.count("\n")
        found = [(int(line) - offset, rule, word)
                 for line, rule, word in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)

    def test_long_calls(self):
        self.check(f"{CALL}{A}, {B},\n{PAD}{LONG});\n", [])
        self.check(f"{CALL}{A},\n{PAD}{B},\n{PAD}{LONG});\n", [])
        self.check(f"{CALL}{A},\n{PAD}{B}, {LONG});\n", [(2, RULE, "put")])

    def test_fits_on_one_line(self):
        self.check(f"{CALL}a, b, 0.01);\n", [])
        for args in (f"a,\n{PAD}b, 0.01", f"a, b,\n{PAD}0.01",
                     f"a,\n{PAD}b,\n{PAD}0.01"):
            with self.subTest(args=args):
                self.check(f"{CALL}{args});\n", [(1, RULE, "ASSERT_CLOSE")])

    def test_exact_width(self):
        name = "b"*(80 - len(f"{CALL}a, , tol);"))
        self.check(f"{CALL}a, {name},\n{PAD}tol);\n",
                   [(1, RULE, "ASSERT_CLOSE")])
        self.check(f"{CALL}a, {name}b,\n{PAD}tol);\n", [])

    def test_neighbors_do_not_hide_a_call_that_fits(self):
        self.check(f"{CALL}a, b,\n{PAD}0.01);\n"
                   f"{CALL}a, {A} + {B},\n{PAD}{LONG});\n",
                   [(1, RULE, "ASSERT_CLOSE")])

    def test_numeric_expected_is_not_paired_with_the_tolerance(self):
        value = "a"*60
        self.check(f"{CALL}{value},\n{PAD}-37.05878275536513, 1e-11);\n",
                   [(2, RULE, "put")])
        self.check(f"{CALL}{value},\n{PAD}-37.05878275536513,\n"
                   f"{PAD}1e-11);\n", [])

    def test_multiline_argument(self):
        value = "a"*40 + f"\n{PAD}+ " + "b"*40
        self.check(f"{CALL}{value}, x,\n{PAD}0.01);\n", [])
        self.check(f"{CALL}{value},\n{PAD}x, 0.01);\n", [(3, RULE, "put")])

    def test_misaligned(self):
        self.check(f"{CALL}{A}, {B},\n        {LONG});\n",
                   [(2, "FMT-ARG-ALIGN", "call")])

    def test_macro_replacement(self):
        """Uppercase names and parameters may change the arguments."""
        value = "a"*40
        for name, expected in (("b"*20, [(3, RULE, "put")]),
                               ("B"*20, []), ("x", [])):
            lines = ["#define CHECK(x)", f"{CALL}{value},",
                     f"{PAD}{name}, {LONG})"]
            body = "".join(line.ljust(70) + "\\\n" for line in lines[:-1])
            with self.subTest(name=name):
                self.check(body + lines[-1] + "\n", expected, "", "")

    def test_two_arguments(self):
        self.check(f"{CALL}a,\n{PAD}b);\n", [(1, "FMT-CALL-WRAP", "call")])
        self.check(f"{CALL}{A} + {B},\n{PAD}{LONG});\n", [])

    def test_other_functions(self):
        self.check(f"    other_close({A},\n{PAD[1:]}{B}, {LONG});\n", [])


if __name__ == "__main__":
    unittest.main()
