#!/usr/bin/env python3
"""Calls in macro definitions must not break before the first argument."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[(FMT-CALL-FIRST[A-Z-]*)\]")
RULE = "FMT-CALL-FIRST-MACRO"


class CallFirstMacroTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, config="", name="a.c"):
        conf = self.root / "policy.conf"
        conf.write_text(config, encoding="utf-8")
        (self.root / name).write_text(source, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--config", str(conf),
             "--file", name], cwd=self.root,
            capture_output=True, text=True, check=False, timeout=15,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        self.assertEqual([(int(line), rule) for line, rule in
                          DIAGNOSTIC.findall(result.stdout)], expected,
                         result.stdout + result.stderr)

    def macro(self, *lines):
        return " \\\n".join(("#define M(A, KIND)",) + lines) + "\n"

    def test_user_example(self):
        source = self.macro(
            "    do {",
            "        status = cy_call_generated_finite_diff(",
            "            sys, cb->fd_##KIND, "
            "CY_CALLBACK_NAME(cb, fd_##KIND, #KIND),",
            "            t, x, u, p, VALUE, OUT, columns, eps);",
            "    } while (0)")
        self.check(source, [(3, RULE)])
        self.check(source, [], config="allow-rule " + RULE + " .*\n")
        self.check(source, [(3, RULE)],
                   config="allow-rule FMT-CALL-FIRST .*\n")
        self.check(source, [], name="a.meta.h")

    def test_calls(self):
        for call in ("run(", "x = run(", "return run(", "KIND##_run(",
                     "run_##KIND(", "x = y*KIND##_run(", "s->run(",
                     "if (run(", "(void)run("):
            with self.subTest(call=call):
                self.check(self.macro("    " + call, "        A, 1)"),
                           [(2, RULE)])
        self.check("#define M(A) run( \\\n    A, 1)\n", [(1, RULE)])

    def test_upper_case_calls_are_accepted(self):
        for call in ("ASSERT_TRAP_IF_FALSE(", "x = RUN_2(", "ASSERT_##KIND("):
            with self.subTest(call=call):
                self.check(self.macro("    " + call, "        A, 1)"), [])
        # The exception does not cover calls in its arguments.
        self.check(self.macro("    RUN(", "        run(", "            A))"),
                   [(3, RULE)])

    def test_builtins_are_accepted(self):
        for call in ("x = __builtin_choose_expr(", "__builtin_##KIND("):
            with self.subTest(call=call):
                self.check(self.macro("    " + call, "        A, 1)"), [])
        self.check(self.macro("    my__builtin_run(", "        A, 1)"),
                   [(2, RULE)])

    def test_accepted(self):
        self.check(self.macro("    x = run(A,", "            1);"), [])
        self.check(self.macro("    x =", "        run(A, 1);"), [])
        self.check(self.macro("    if (", "        A) {", "    }"), [])
        self.check(self.macro("    run(", "    )"), [])

    def test_function_headers(self):
        for header in ("static void \\\n    KIND##_run(", "static int32 run(",
                       "static int32 *run_##KIND(", "MyType *run(",
                       "static MyType \\\n    KIND(", "static MyType **run("):
            with self.subTest(header=header):
                self.check(self.macro("    " + header, "        int32 x",
                                      "    ) {", "        return;", "    }"),
                           [])

    def test_other_scopes_keep_their_rules(self):
        self.check("void f(void) {\n    run(\n        x, y);\n}\n",
                   [(2, "FMT-CALL-FIRST")])
        self.check("DECLARE_ALL(\n    x, y)\n",
                   [(1, "FMT-CALL-FIRST-TOPLEVEL")])


if __name__ == "__main__":
    unittest.main()
