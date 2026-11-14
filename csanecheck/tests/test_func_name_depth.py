#!/usr/bin/env python3
"""Check function names independently of other identifier names."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):(\d+): error\[STYLE-FUNC-NAME-DEPTH\]")


class FuncNameDepthTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "func_depth.c"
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

    def test_prototypes_definitions_and_boundary(self):
        self.check('''void a_b_c_d_e_f_g_h(void);
void a_b_c_d_e_f_g_h_i(void);
static void system_subsystem_variable_name_long_long_much_more_yet(void);
int32 a_b_c_d_e_f_g_h_i(int32 value) {
    return value;
}
''', [(2, 6), (3, 13), (4, 7)])

    def test_nested_prototypes_and_multiline_headers(self):
        self.check('''void outer(void) {
    void a_b_c_d_e_f_g_h_i(void);
    a_b_c_d_e_f_g_h_i();
}
static int32
one_two_three_four_five_six_seven_eight_nine(int32 value) {
    return value;
}
''', [(2, 10), (6, 1)])

    def test_only_functions(self):
        self.check('''#define a_b_c_d_e_f_g_h_i(value) (value)
#define A_B_C_D_E_F_G_H_I 1
typedef int32 a_b_c_d_e_f_g_h_i;
struct a_b_c_d_e_f_g_h_i { int32 value; };
static int32 a_b_c_d_e_f_g_h_i_var = 1;
static int32 (*a_b_c_d_e_f_g_h_i_ptr)(int32 value);
void pointer_use(int32 (*a_b_c_d_e_f_g_h_i_arg)(int32 value));
void sample(void) {
    int32 a_b_c_d_e_f_g_h_i_local = 0;
    struct a_b_c_d_e_f_g_h_i item;
    item.value = a_b_c_d_e_f_g_h_i_local;
    a_b_c_d_e_f_g_h_i(item.value);
}
''', [])

    def test_config_exemption(self):
        config = Path(self.temp.name) / "policy.conf"
        config.write_text("allow-rule STYLE-FUNC-NAME-DEPTH .*\\.c$\n",
                          encoding="utf-8")
        source = "void a_b_c_d_e_f_g_h_i(void);\n"
        self.check(source, [(1, 6)])
        self.check(source, [], config=config)


if __name__ == "__main__":
    unittest.main()
