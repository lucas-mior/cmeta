#!/usr/bin/env python3
"""Hand-written clamps must use CLAMP from cbase."""

import re
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[STYLE-CLAMP\]: use (CLAMP\(.*?\)) from")


class ClampTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, body, expected, header="f64 f(f64 x, f64 lo, f64 hi)"):
        path = Path(self.temp.name) / "fixture.c"
        path.write_text(header + " {\n" + body + "}\n", encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--file", str(path)],
            cwd=ROOT, capture_output=True, text=True, check=False,
            timeout=10,
        )
        self.assertIn(result.returncode, (0, 1), result.stdout + result.stderr)
        found = [(int(line) - 1, text)
                 for line, text in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)

    def test_return(self):
        found = [(1, "CLAMP(x, lo, hi)")]
        self.check("if (x < lo) {\nreturn lo;\n}\nif (x > hi) {\nreturn hi;\n}\n"
                   "return x;\n", found)
        self.check("if (x > hi) {\nreturn hi;\n}\nif (x < lo) {\nreturn lo;\n}\n"
                   "return x;\n", found)
        self.check("if (x <= lo) {\nreturn lo;\n} else if (hi <= x) {\n"
                   "return (hi);\n} else {\nreturn x;\n}\n", found)
        self.check("if (lo > x)\nreturn lo;\nif ((x) > hi)\nreturn hi;\n"
                   "return x;\n", found)

    def test_assignment_in_place(self):
        self.check("if (x < 0.0) {\nx = 0.0;\n}\nif (x > 1.0) {\nx = 1.0;\n}\n"
                   "return 2.0*x;\n", [(1, "CLAMP(x, 0.0, 1.0)")])
        self.check("g();\nif (s->v[i] < lo[i]) {\ns->v[i] = lo[i];\n"
                   "} else if (s->v[i] > -h(1)) {\ns->v[i] = -h(1);\n}\n",
                   [(2, "CLAMP(s->v[i], lo[i], -h(1))")])

    def test_assignment_to_another_variable(self):
        body = ("if (x < lo) {{\ny = lo;\n}} else if (x > hi) {{\ny = hi;\n"
                "}} else {{\ny = {};\n}}\n")
        self.check(body.format("x"), [(1, "CLAMP(x, lo, hi)")])
        self.check(body.format("2.0*x"), [])
        self.check("if (x < lo) {\ny = lo;\n}\nif (x > hi) {\ny = hi;\n}\n", [])

    def test_two_clamps(self):
        one = "if ({0} < lo) {{\n{0} = lo;\n}}\nif ({0} > hi) {{\n{0} = hi;\n}}\n"
        self.check(one.format("a") + one.format("b"),
                   [(1, "CLAMP(a, lo, hi)"), (7, "CLAMP(b, lo, hi)")])

    def test_not_clamps(self):
        for body in (
            # one side only, or the same side twice
            "if (x < lo) {\nx = lo;\n}\nreturn x;\n",
            "if (x < lo) {\nx = lo;\n}\nif (x < hi) {\nx = hi;\n}\n",
            # another returned value, variable, target or bound
            "if (x < lo) {\nreturn lo;\n}\nif (x > hi) {\nreturn hi;\n}\n"
            "return 2.0*x;\n",
            "if (x < lo) {\nx = lo;\n}\nif (y > hi) {\ny = hi;\n}\n",
            "if (x < lo) {\ny = lo;\n}\nif (x > hi) {\nz = hi;\n}\n",
            "if (x < lo) {\nx = hi;\n}\nif (x > hi) {\nx = lo;\n}\n",
            "if (x < 0) {\nreturn -1;\n}\nif (x > 9) {\nreturn -2;\n}\n"
            "return x;\n",
            # more work in a branch, or between them
            "if (x < lo) {\nx = lo;\nn += 1;\n}\nif (x > hi) {\nx = hi;\n}\n",
            "if (x < lo) {\nx = lo;\n}\ng();\nif (x > hi) {\nx = hi;\n}\n",
            "if (x < lo) {\nx = lo;\n} else if (x > hi) {\nx = hi;\n"
            "} else {\nn += 1;\n}\n",
            # other conditions and repeated calls
            "if (x < lo && a) {\nx = lo;\n}\nif (x > hi) {\nx = hi;\n}\n",
            "if (g() < lo) {\nreturn lo;\n}\nif (g() > hi) {\nreturn hi;\n}\n"
            "return g();\n",
            # conditional code
            "if (x < lo) {\nx = lo;\n}\n#if A\nif (x > hi) {\nx = hi;\n}\n"
            "#endif\n",
            "return CLAMP(x, lo, hi);\n",
        ):
            with self.subTest(body=body):
                self.check(body, [])

    def test_unsupported_types(self):
        body = ("if (x < lo) {\nreturn lo;\n}\nif (x > hi) {\nreturn hi;\n}\n"
                "return x;\n")
        for kind in ("uint64", "ldouble"):
            self.check(body, [], f"{kind} f({kind} x, {kind} lo, {kind} hi)")
            self.check(f"{kind} x = g();\n\n" + body, [], "f64 f(void)")
        self.check(body, [(1, "CLAMP(x, lo, hi)")],
                   "int32 f(int32 x, uint64 lo, int32 hi)")


if __name__ == "__main__":
    unittest.main()
