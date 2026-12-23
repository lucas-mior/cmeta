#!/usr/bin/env python3
"""Regressions for the forbid-zero-equality directive."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):(\d+): error\[STYLE-ZERO-EQUALITY\]")
RULE = "forbid-zero-equality ^n(states|inputs|outputs)$\n"


class ZeroEqualityTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def run_checker(self, config, source):
        (self.root / ".csanecheck-extras.conf").write_text(config,
                                                           encoding="utf-8")
        (self.root / "a.c").write_text(source, encoding="utf-8")
        return subprocess.run(
            [str(CHECKER), "--file", "a.c"], cwd=self.root,
            capture_output=True, text=True, check=False, timeout=15,
        )

    def check(self, expressions, reported, config=RULE):
        source = "void f(void) {\n" + "".join(
            f"    if ({expression}) {{ use(); }}\n"
            for expression in expressions) + "}\n"
        result = self.run_checker(config, source)
        self.assertIn(result.returncode, (0, 1), result.stderr)
        lines = source.splitlines()
        expected = [(str(i + 1), str(line.index("==") + 1))
                    for i, line in enumerate(lines) if reported and "==" in line]
        self.assertEqual(DIAGNOSTIC.findall(result.stdout), expected,
                         result.stdout + result.stderr)

    def test_reported(self):
        self.check(["nstates == 0", "ninputs == 0", "noutputs == 0",
                    "0 == nstates", "s->nstates == 0", "0 == s->a.nstates",
                    "a->nodes[n].noutputs == 0", "0 == a->nodes[n].noutputs",
                    "get(s)->ninputs == 0", "(*s).ninputs == 0",
                    "*nstates == 0", "a > 0 && nstates == 0 && b",
                    "r.nstates + r.noutputs == 0",
                    "nstates /* c */ == 0"], True)

    def test_accepted(self):
        self.check(["nstates <= 0", "nstates == 1", "nstates != 0",
                    "nparams == 0", "ninputs_allocated == 0",
                    "ninitial_states == 0", "nstates == n",
                    "i % nstates == 0", "i % s->a[0].nstates == 0",
                    "n - nstates == 0", "0 == nstates % 2",
                    "nstates[i] == 0", "nstates.len == 0", "0 == nstates[i]"], False)

    def test_calls(self):
        config = "forbid-zero-equality ^CY_N(STATES|INPUTS|OUTPUTS)$\n"
        self.check(["CY_NSTATES(sys) == 0", "0 == CY_NINPUTS(sys)",
                    "CY_NOUTPUTS(&a->nodes[n].sys) == 0",
                    "0 == CY_NSTATES(get(s)->sys) && b",
                    "a && CY_NSTATES((s)) == 0"], True, config=config)
        self.check(["CY_NSTATES(sys) <= 0", "CY_NPARAMS(sys) == 0",
                    "CY_NSTATES(sys) == 1", "i % CY_NSTATES(sys) == 0",
                    "n - CY_NSTATES(sys) == 0", "0 == CY_NSTATES(sys) % 2",
                    "0 == CY_NSTATES(sys)->len", "f(CY_NSTATES(sys)) == 0",
                    "0 == f(CY_NSTATES(sys))", "(CY_NSTATES) == 1"],
                   False, config=config)

    def test_macro_and_text(self):
        result = self.run_checker(
            RULE, "// nstates == 0\n"
                  "#define EMPTY(S) ((S)->nstates == 0)\n"
                  "static char *s = \"nstates == 0\";\n")
        self.assertEqual([line for line, _ in
                          DIAGNOSTIC.findall(result.stdout)], ["2"])

    def test_config(self):
        self.check(["nstates == 0"], False, config="")
        self.check(["nparams == 0", "nstates == 0"], True,
                   config=RULE + "forbid-zero-equality ^nparams$\n")
        self.check(["nstates == 0"], False,
                   config=RULE + "allow-rule STYLE-ZERO-EQUALITY a\\.c$\n")

    def test_invalid_directives(self):
        for operand in ("", "a b", "("):
            with self.subTest(operand=operand):
                result = self.run_checker(
                    "forbid-zero-equality " + operand + "\n", "")
                self.assertEqual(result.returncode, 2)
                self.assertIn(".csanecheck-extras.conf:1:", result.stderr)


if __name__ == "__main__":
    unittest.main()
