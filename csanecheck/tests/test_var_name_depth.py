#!/usr/bin/env python3
"""Allow at most five underscore-separated components in variable names."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):(\d+): error\[STYLE-VAR-NAME-DEPTH\]")


class VarNameDepthTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "var_depth.c"
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, config=None):
        self.path.write_text(source, encoding="utf-8")
        command = [str(CHECKER), "--no-project-config"]
        if config is not None:
            command += ["--config", str(config)]
        command += ["--file", str(self.path)]
        result = subprocess.run(
            command, cwd=ROOT, capture_output=True, text=True, check=False,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        found = [(int(line), int(column)) for line, column in
                 DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)

    def test_globals_locals_arrays_and_for_initializers(self):
        self.check('''int32 one_two_three_four_five;
int32 one_two_three_four_five_six;
static char *a_b_c_d_e_f = NULL;
void f(void) {
    int32 a_b_c_d_e;
    int32 a_b_c_d_e_f = 1;
    int32 a, b_c_d_e_f_g[4];
    for (int32 a_b_c_d_e_f = 0; a_b_c_d_e_f < 2; a_b_c_d_e_f += 1) {
        a_b_c_d_e_f += 1;
    }
}
''', [(2, 7), (3, 14), (6, 11), (7, 14), (8, 16)])

    def test_parameters_function_pointers_and_members(self):
        self.check('''void f(int32 one_two_three_four_five_six, char **a_b_c_d_e_f);
void g(void (*a_b_c_d_e_f)(int32), int32 (*cb)(int32 a_b_c_d_e_f));
static int32 (*a_b_c_d_e_f)(int32 value);
typedef struct Box {
    int32 a_b_c_d_e_f;
    struct Inner {
        char *a_b_c_d_e_f;
    } nested;
} Box;
union Data {
    double a_b_c_d_e_f;
};
''', [(1, 14), (1, 50), (2, 15), (2, 54), (3, 16),
      (5, 11), (7, 15), (11, 12)])

    def test_not_functions_macros_types_references_or_uppercase(self):
        self.check('''#define a_b_c_d_e_f(x) (x)
#define A_B_C_D_E_F 1
typedef int32 a_b_c_d_e_f;
struct a_b_c_d_e_f { int32 value; };
enum a_b_c_d_e_f { RED = 1 };
int32 a_b_c_d_e_f(void);
int32 a_b_c_d_e_f(void) { return 0; }
void example(struct a_b_c_d_e_f item) {
    int32 good_name = a_b_c_d_e_f();
    int32 upper_CASE_a_b_c_d_e_f = 1;
    int32 _a_b_c_d_e_f = 2;
    int32 a_b_c_d_e = 3;
    item.a_b_c_d_e_f = good_name;
    a_b_c_d_e_f(good_name);
    char *message = "a_b_c_d_e_f";
}
''', [])

    def test_nested_declarations_and_preprocessor(self):
        self.check('''#if defined(FLAG)
int32 a_b_c_d_e_f;
#else
int32 a_b_c_d_e_f;
#endif
void f(int32 (*cb)(int32 a_b_c_d_e_f)) {
    int32 a_b_c_d_e_f = 0;
}
''', [(2, 7), (4, 7), (6, 26), (7, 11)])

    def test_configured_exemption(self):
        config = Path(self.temp.name) / "policy.conf"
        config.write_text("allow-rule STYLE-VAR-NAME-DEPTH .*\\.c$\n",
                          encoding="utf-8")
        self.check("int32 a_b_c_d_e_f;\n", [(1, 7)])
        self.check("int32 a_b_c_d_e_f;\n", [], config=config)


if __name__ == "__main__":
    unittest.main()
