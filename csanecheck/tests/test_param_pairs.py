#!/usr/bin/env python3
"""Regressions for the pair-params directive."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[FMT-PARAM-PAIRS\]: (.*)")
BREAK = re.compile(r":(\d+):\d+: error\[FMT-PARAM-BREAK\]: ")
RULES = ("pair-params ^[a-z] f64 *restrict ?\n"
         "pair-params ^[A-Z]$ f64 *restrict ?\n")


def header(*lines, name="f"):
    """Declare each name as f64 *restrict; keep other text unchanged."""
    text = []
    for line in lines:
        params = [param if " " in param else "f64 *restrict " + param
                  for param in line.split(",")]
        text.append(", ".join(params))
    return name + "(" + (",\n" + " "*(len(name) + 1)).join(text) + ")"


class ParamPairsTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def run_checker(self, source, config):
        path = self.root / "src" / "params.c"
        path.parent.mkdir(exist_ok=True)
        path.write_text(source, encoding="utf-8")
        (self.root / ".csanecheck-extras.conf").write_text(config,
                                                           encoding="utf-8")
        return subprocess.run(
            [str(CHECKER), "--file", str(path)],
            cwd=self.root, capture_output=True, text=True, check=False,
        )

    def check(self, source, expected, config=RULES):
        result = self.run_checker(source, config)
        self.assertIn(result.returncode, (0, 1), result.stderr)
        found = [(int(line), message)
                 for line, message in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)

    def check_all(self, params, expected):
        for start, end in (("static void\n", " {\n    return;\n}\n"),
                           ("void\n", ";\n"), ("typedef void\n", ";\n")):
            with self.subTest(params=params, start=start):
                self.check(start + params + end, expected)

    def test_good(self):
        for lines in (
            ("S *sys, f64 t", "x,u", "p,f", "y", "A,B", "C,D", "f64 eps"),
            ("S *sys, f64 t", "x,u", "p,void *data"),
            ("S *sys, f64 t", "p", "int32 n,u"),
            ("S *sys, f64 t", "X0,U0,Y0"),
            ("S *sys, f64 *x", "f64 *u", "f64 *p"),
            ("x,u,p",),
            ("void *data", "x"),
        ):
            self.check_all(header(*lines), [])

    def test_bad(self):
        same = "parameter '{}' must be on the same line as '{}'"
        apart = "parameter '{}' must not be on the same line as '{}'"
        for lines, line, message in (
            (("S *sys", "x", "u"), 4, same.format("u", "x")),
            (("S *sys", "x,u,p"), 3, apart.format("p", "u")),
            (("S *sys", "x,u", "p", "f"), 5, same.format("f", "p")),
            (("S *sys", "y,A", "B"), 3, apart.format("A", "y")),
            (("S *sys", "y", "A", "B"), 5, same.format("B", "A")),
            (("S *sys", "A,B,C"), 3, apart.format("C", "B")),
            (("S *sys,x", "u"), 3, same.format("u", "x")),
        ):
            self.check_all(header(*lines), [(line, message)])

    def test_pair_end(self):
        config = RULES + "pair-end ^p$\n"
        same = "parameter '{}' must be on the same line as '{}'"
        apart = "parameter '{}' must not be on the same line as '{}'"
        for lines, expected in (
            (("S *s", "x,u", "p,f", "y", "A,B"), []),
            (("S *s", "x,u", "p", "f,y", "A,B"), []),
            (("S *s", "x,u,p", "f,y", "A,B"), []),
            (("S *s", "x,u", "p", "f", "A"), []),
            (("S *s", "x,u,p", "f", "A"), []),
            (("S *s", "x,u,p", "int32 n"), []),
            (("S *s", "x,p", "f"), []),
            (("S *s", "x", "u,p"), [(4, same.format("u", "x"))]),
            (("S *s", "x", "p"), [(4, same.format("p", "x"))]),
            (("S *s", "x,u,f"), [(3, apart.format("f", "u"))]),
            (("S *s", "x,u,p,f"), [(3, apart.format("f", "p"))]),
            (("S *s", "x,u,p", "f", "y"), [(5, same.format("y", "f"))]),
            (("S *s", "x,u", "p", "f", "y"), [(6, same.format("y", "f"))]),
            (("S *s", "x,u", "p,f,y"), [(4, apart.format("y", "f"))]),
            (("S *s", "x,u,p,A"), [(3, apart.format("A", "p"))]),
            (("S *s", "x,u", "p,A"), [(4, apart.format("A", "p"))]),
        ):
            with self.subTest(lines=lines):
                self.check("void\n" + header(*lines) + ";\n", expected, config)

        for operand in ("", "[", "^p$ ^x$"):
            with self.subTest(operand=operand):
                result = self.run_checker("int32 x;\n",
                                          "pair-end " + operand + "\n")
                self.assertEqual(result.returncode, 2, result.stderr)

    def test_pairs_that_do_not_fit(self):
        # "NAME(" + "f64 *restrict x, f64 *restrict u" is 32 columns + NAME.
        def lines(length, split):
            name = "f" + "_g"*((length - 1)//2) + "g"*((length - 1) % 2)
            pair = ("x", "u") if split else ("x,u",)
            return header("S *s", *pair, name=name)

        same = [(4, "parameter 'u' must be on the same line as 'x'")]
        # 80 columns: 1 for the '(', 32 for the pair, and the header's end.
        self.check("void\n" + lines(45, True) + ";\n", same)
        self.check("void\n" + lines(46, True) + ";\n", [])
        self.check("static void\n" + lines(44, True) + " {\n}\n", same)
        self.check("static void\n" + lines(45, True) + " {\n}\n", [])
        # The next parameter starts a new pair.
        name = "f" + "g"*46
        self.check("void\n" + header("S *s", "x", "u", "p", name=name)
                   + ";\n", [])

    def test_ignored(self):
        self.check("void\nf(S *sys, f64 *restrict x, /* state */\n"
                   "  f64 *restrict u, f64 *restrict p);\n", [])
        self.check("void\nf(S *sys,\n  f64 *restrict,\n"
                   "  f64 *restrict);\n", [])
        bad = "void\n" + header("S *sys", "x", "u") + ";\n"
        self.check(bad, [], config="")
        self.check(bad, [],
                   RULES + "allow-rule FMT-PARAM-PAIRS params\\.c$\n")

    def test_break_params_in_callback_types(self):
        config = "break-params S *sys, f64 t, | f64 *restrict ?\n"
        for params, expected in (
            ("struct S *, f64,\n  f64 *restrict x, f64 *restrict u", []),
            ("struct S *, f64, f64 *restrict x,\n  f64 *restrict u", ["2"]),
            ("S *sys, f64 t, f64 *restrict x,\n  f64 *restrict u", ["2"]),
        ):
            with self.subTest(params=params):
                result = self.run_checker(
                    "typedef void\nf(" + params + ");\n", config)
                self.assertEqual(BREAK.findall(result.stdout), expected,
                                 result.stdout + result.stderr)

    def test_invalid_directives(self):
        for operand in ("", "^x", "^x f64 *x", "^x ? ?", "^x f64 ?, f64 ?",
                        "^x f64 ?[2]", "[ f64 ?"):
            with self.subTest(operand=operand):
                result = self.run_checker("int32 x;\n",
                                          "pair-params " + operand + "\n")
                self.assertEqual(result.returncode, 2)
                self.assertIn(".csanecheck-extras.conf:1: pair-params",
                              result.stderr)


if __name__ == "__main__":
    unittest.main()
