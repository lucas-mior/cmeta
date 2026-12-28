#!/usr/bin/env python3
"""int32 status variables must be declared at the top of the function."""

import re
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[STYLE-STATUS-SCOPE\]")


class StatusScopeTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, body, expected, name="fixture.c", source=None):
        """Lines are relative to the function body."""
        path = Path(self.temp.name) / name
        if source is None:
            source = "void f(int32 a) {\n" + body + "}\n"
        path.write_text(source, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--file", str(path)],
            cwd=ROOT, capture_output=True, text=True, check=False,
            timeout=10,
        )
        self.assertIn(result.returncode, (0, 1), result.stdout + result.stderr)
        found = [int(line) - 1 for line in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)

    def test_nested_scopes(self):
        for name in ("status", "callback_status", "a_b_status"):
            for before, after in (("if (a) {", "}"), ("while (a) {", "}"),
                                  ("for (;;) {", "}"), ("{", "}"),
                                  ("do {", "} while (a);"),
                                  ("switch (a) {\ncase 0: {", "}\n}")):
                for init in ("", " = g()"):
                    with self.subTest(name=name, before=before, init=init):
                        self.check(f"{before}\nint32 {name}{init};\n"
                                   f"use({name});\n{after}\n",
                                   [before.count("\n") + 2])

    def test_for_variable(self):
        self.check("for (int32 status = 0; status < a; status += 1) {\n}\n",
                   [1])

    def test_function_scope(self):
        self.check("int32 status;\nint32 other_status = 0;\n"
                   "if (a) {\nstatus = g();\n}\n", [])
        self.check("if (a) {\nuse(a);\n}\nint32 status = g();\n", [])

    def test_other_variables(self):
        self.check("if (a) {\nint32 status_code = 0;\nint32 count = 0;\n"
                   "int64 status = 0;\nenum E e_status = 0;\n"
                   "int32 *p_status = 0;\nint32 v_status[2] = {0};\n"
                   "int32 (*fn)(int32 status, int32 b_status) = 0;\n"
                   "use((int32)status);\n}\n", [])

    def test_local_type_members(self):
        self.check("if (a) {\nstruct {\nint32 status;\n} x = {0};\n"
                   "union U {\nint32 status;\n} y = {0};\n"
                   "int32 status = 0;\n}\n", [8])

    def test_outside_functions(self):
        self.check("", [], source="static int32 key_status;\n"
                                  "struct S {\nint32 status;\n};\n"
                                  "#define M do { \\\n    int32 status; \\\n"
                                  "} while (0)\n")

    def test_preprocessor_branches(self):
        self.check("#if A\nif (a) {\n#else\nif (!a) {\n#endif\n"
                   "int32 status = 0;\n}\nint32 b_status = 0;\n", [6])
        self.check("#if A\n#if B\nif (a) {\n#elif C\nif (a + 1) {\n#endif\n"
                   "#else\nif (!a) {\n#endif\nuse(a);\n}\n"
                   "int32 status = 0;\n", [])

    def test_macro_in_function(self):
        self.check("#define M { \\\n    int32 status; \\\n}\n"
                   "int32 status = 0;\n", [])

    def test_generated_file(self):
        self.check("{\nint32 status = 0;\n}\n", [], name="fixture.meta.h")


if __name__ == "__main__":
    unittest.main()
