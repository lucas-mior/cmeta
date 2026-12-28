#!/usr/bin/env python3
"""Line breaks inside CLAMP."""

import re
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[((?:FMT|ASSIGN|CALL)-[A-Z-]+)\]: (\w+)")
LOWER = "very_very_long_lower_bound"
UPPER = "very_very_long_upper_bound"


class ClampArgsTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, body, expected):
        """Every formatting finding: (line in the body, first message word)."""
        path = Path(self.temp.name) / "fixture.c"
        path.write_text("double\nf(double variable) {\n" + body + "}\n",
                        encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--file", str(path)],
            cwd=ROOT, capture_output=True, text=True, check=False,
            timeout=10,
        )
        self.assertIn(result.returncode, (0, 1), result.stdout + result.stderr)
        found = [(int(line) - 2, rule, word)
                 for line, rule, word in DIAGNOSTIC.findall(result.stdout)]
        expected = [(line, "FMT-CLAMP-ARGS", word) for line, word in expected]
        self.assertEqual(found, expected, result.stdout + result.stderr)

    def layouts(self, start, end=";\n"):
        """The layouts of the guidelines, with calls that need a break."""
        pad = " "*len(start + "CLAMP(")
        call = f"{start}CLAMP(variable,"
        under = " "*len(call + " ")
        return {
            "anchor": f"{call} {LOWER},\n{pad}{UPPER}){end}",
            "below lower": f"{call} {LOWER},\n{under}{UPPER}){end}",
            "same line": f"{call}\n{pad}{LOWER}, {UPPER}){end}",
            "one per line": f"{call}\n{pad}{LOWER},\n{pad}{UPPER}){end}",
        }

    def test_long_calls(self):
        for start in ("    double x = ", "    long_x = ", "    return "):
            for name, body in self.layouts(start).items():
                with self.subTest(start=start, name=name):
                    self.check(body, [(2, "align")] if name == "anchor" else [])

    def test_wrong_column(self):
        call = f"    double x = CLAMP(variable, {LOWER},\n"
        for column in (4, 20, 22, 30, 32):
            self.check(call + " "*column + UPPER + ");\n", [(2, "align")])

    def test_fits_on_one_line(self):
        self.check("    double x = CLAMP(variable, lower_bound, upper_bound);\n",
                   [])
        for body in (
            "    double x = CLAMP(variable,\n"
            "                     lower_bound, upper_bound);\n",
            "    double x = CLAMP(variable,\n"
            "                     lower_bound,\n"
            "                     upper_bound);\n",
            "    double x = CLAMP(variable, lower_bound,\n"
            "                               upper_bound);\n",
            "    return CLAMP(variable,\n"
            "                 lower_bound, upper_bound);\n",
        ):
            with self.subTest(body=body):
                self.check(body, [(1, "CLAMP")])

    def test_neighbors_do_not_hide_a_call_that_fits(self):
        self.check("    double x = CLAMP(variable,\n"
                   "                     lower_bound, upper_bound);\n"
                   f"    double y = CLAMP(variable,\n"
                   f"                     {LOWER}, {UPPER});\n",
                   [(1, "CLAMP")])

    def test_exact_width(self):
        head = "    x = CLAMP(variable, lower,"
        name = "u"*(80 - len(head + " );"))
        self.check(f"    x = CLAMP(variable,\n              lower, {name});\n",
                   [(1, "CLAMP")])
        self.check(f"    x = CLAMP(variable,\n              lower, {name}u);\n",
                   [])

    def test_long_value(self):
        value = "a"*30 + "\n              + " + "b"*30
        self.check(f"    x = CLAMP({value},\n"
                   f"              {LOWER}, {UPPER});\n", [])

    def test_comment_keeps_the_break(self):
        self.check("    x = CLAMP(variable, // why\n"
                   "              lower, upper);\n", [])

    def test_other_functions(self):
        self.check("    x = other(variable, " + "a"*30 + ",\n"
                   "              " + "b"*30 + ");\n", [])


if __name__ == "__main__":
    unittest.main()
