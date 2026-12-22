#!/usr/bin/env python3
"""Regressions for the break-params directive and .csanecheck-extras.conf."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[FMT-PARAM-BREAK\]: (.*)")
RULE = "break-params CySystem *sys, f64 t, | f64 *restrict ?\n"
MESSAGE = ("first parameter line break must be right after "
           "'CySystem *sys, f64 t,'")


class ParamBreakTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def run_checker(self, source, config, *options):
        path = self.root / "src" / "params.c"
        path.parent.mkdir(exist_ok=True)
        path.write_text(source, encoding="utf-8")
        (self.root / ".csanecheck-extras.conf").write_text(config,
                                                           encoding="utf-8")
        return subprocess.run(
            [str(CHECKER), *options, "--file", str(path)],
            cwd=self.root, capture_output=True, text=True, check=False,
        )

    def check(self, source, expected, config=RULE, options=()):
        result = self.run_checker(source, config, *options)
        self.assertIn(result.returncode, (0, 1), result.stderr)
        found = [int(line) for line, _ in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)
        return result

    def test_definitions(self):
        cases = {
            "good": (
                "f(CySystem *sys, f64 t,\n"
                "  f64 *restrict x, f64 *restrict u) {\n", []),
            "single_line": (
                "f(CySystem *sys, f64 t, f64 *restrict x) {\n", []),
            "break_too_late": (
                "f(CySystem *sys, f64 t, f64 *restrict x,\n"
                "  f64 *restrict u) {\n", [2]),
            "break_too_early": (
                "f(CySystem *sys,\n"
                "  f64 t, f64 *restrict x) {\n", [3]),
            "extra_early_break": (
                "f(CySystem *sys,\n"
                "  f64 t,\n"
                "  f64 *restrict x) {\n", [4]),
            "break_after_parenthesis": (
                "f(\n"
                "    CySystem *sys, f64 t,\n"
                "    f64 *restrict x\n"
                ") {\n", []),
            "break_after_parenthesis_too_late": (
                "f(\n"
                "    CySystem *sys, f64 t, f64 *restrict x,\n"
                "    f64 *restrict u\n"
                ") {\n", [3]),
            "only_matching_parameters": (
                "f(CySystem *sys, f64 t, f64 *restrict x\n"
                "  ) {\n", []),
            "leading_parameters_do_not_fit": (
                "f" + "g"*60 + "(CySystem *sys,\n"
                + " "*62 + "f64 t,\n"
                + " "*62 + "f64 *restrict x) {\n", []),
        }
        for name, (header, expected) in cases.items():
            with self.subTest(case=name):
                self.check("static void\n" + header + "    return;\n}\n",
                           expected)

    def test_unmatched_parameters(self):
        for params in (
            "Other *sys, f64 t, f64 *restrict x,\n  f64 *restrict u",
            "CySystem *other, f64 t, f64 *restrict x,\n  f64 *restrict u",
            "CySystem *sys, f64 t0, f64 *restrict x,\n  f64 *restrict u",
            "CySystem *sys, f64 t, f64 dt,\n  f64 *restrict x",
            "CySystem *sys, f64 t, f64 *x,\n  f64 *restrict u",
            "CySystem *sys, f64 t, f64 *restrict x[2],\n  f64 *restrict u",
            "CySystem *, f64, f64 *restrict x,\n  f64 *restrict u",
            "CySystem *sys,\n  f64 t",
            "void",
        ):
            with self.subTest(params=params):
                self.check("static void\nf(" + params + ") {\n    return;\n}\n",
                           [])

    def test_prototypes_may_omit_names(self):
        for params in ("CySystem *, f64, f64 *restrict x",
                       "CySystem *, f64 t, f64 *restrict",
                       "CySystem *sys, f64 t, f64 *restrict x"):
            with self.subTest(params=params):
                self.check("void f(" + params + ",\n"
                           "       f64 *restrict u);\n", [1])
        self.check("void f(CySystem *, f64,\n"
                   "       f64 *restrict x, f64 *restrict u);\n", [])
        self.check("void f(CySystem *, f64, f64 *,\n"
                   "       f64 *restrict u);\n", [])

    def test_first_matching_rule_wins(self):
        config = ("# comment\n"
                  "break-params A *a, | B *b\n"
                  "break-params A *a, B *b, | C *c\n")
        self.check("static void\nf(A *a, B *b,\n  C *c) {\n    return;\n}\n",
                   [2], config)

    def test_exemption_and_message(self):
        source = ("static void\nf(CySystem *sys, f64 t, f64 *restrict x,\n"
                  "  f64 *restrict u) {\n    return;\n}\n")
        result = self.check(source, [2])
        self.assertEqual(DIAGNOSTIC.findall(result.stdout)[0][1], MESSAGE)
        self.check(source, [],
                   RULE + "allow-rule FMT-PARAM-BREAK params\\.c$\n")
        self.check(source, [], options=("--no-project-config",))
        self.check(source, [], config="")

    def test_config_found_from_another_directory(self):
        source = ("static void\nf(CySystem *sys, f64 t, f64 *restrict x,\n"
                  "  f64 *restrict u) {\n    return;\n}\n")
        self.run_checker(source, RULE)
        with tempfile.TemporaryDirectory() as other:
            result = subprocess.run(
                [str(CHECKER), "--file", str(self.root / "src/params.c")],
                cwd=other, capture_output=True, text=True, check=False,
            )
        self.assertEqual(DIAGNOSTIC.findall(result.stdout), [("2", MESSAGE)])

    def test_invalid_directives(self):
        for operand in ("", "|", "A *a, B *b", "| A *a", "A *a |, B *b",
                        "A *a, |", "A *a, | B *b,", "A *a, | B *b, | C *c",
                        "A *a, , | B *b", "A *a, | ...", "A *a, | B b[2]"):
            with self.subTest(operand=operand):
                result = self.run_checker("int32 x;\n",
                                          "break-params " + operand + "\n")
                self.assertEqual(result.returncode, 2)
                self.assertIn(".csanecheck-extras.conf:1: break-params",
                              result.stderr)


if __name__ == "__main__":
    unittest.main()
