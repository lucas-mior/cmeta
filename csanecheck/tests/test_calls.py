#!/usr/bin/env python3
"""Standalone tests for call and function-header rules."""

from collections import Counter
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
CSANE = ROOT / "bin/csanecheck"


class CallLayoutTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def test_repeated_strlen_resets_after_assignment_or_argument_use(self):
        path = self.root / "strlen_repeat.c"
        for between, expected in (
            ('s = getenv("NEXT");', 0),
            ('(s) = replacement;', 0),
            ('s += 1;', 0),
            ('s++;', 0),
            ('mutate(s);', 0),
            ('MUTATE(&s);', 0),
            ('mutate((s));', 0),
            ('object->mutate(s);', 0),
            ('object->strlen32(s);', 0),
            ('(*callback)(s);', 0),
            ('mutate(other, s);', 0),
            ('mutate(other(s));', 0),
            ('use(s + offset);', 0),
            ('use(other);', 1),
            ('object->s = replacement;', 1),
            ('use(object->s);', 1),
            ('if (s) { use(other); }', 1),
            ('use(strlen32(s));', 2),
            ('use(opt_strlen32((s)));', 2),
        ):
            with self.subTest(between=between):
                path.write_text(
                    'void f(char *s) {\n'
                    '    use(strlen32(s));\n'
                    f'    {between}\n'
                    '    use(opt_strlen32(s));\n'
                    '}\n', encoding="utf-8")
                result = subprocess.run(
                    [str(CSANE), "--no-project-config", "--file", str(path)],
                    cwd=self.root, text=True, capture_output=True, check=False)
                self.assertIn(result.returncode, (0, 1), result.stderr)
                self.assertEqual(
                    result.stdout.count('error[STYLE-STRLEN32-REPEAT]'),
                    expected, result.stdout + result.stderr)

    def test_strlen_after_snprintf(self):
        path = self.root / "snprintf_length.c"
        for formatter, arguments in (
            ('SNPRINTF', '"stage.%d.max_iter", i + 1'),
            ('fmt_sprintf', 'name_capacity, "stage.%d.input.%s.knot",\n'
             '                j + 1, entry_decl->name'),
            ('fmt_snprintf', 'name_capacity, "stage.%d.max_iter", i + 1'),
            ('fmt_vsprintf', 'name_capacity, format, args'),
            ('fmt_vsnprintf', 'name_capacity, format, args'),
        ):
            for between, expected in (
                ('schema.name = name;', 1),
                ('use(other);', 1),
                ('SNPRINTF(name, "%d", i);', 1),
                ('use(name, strlen32(name));', 1),
                ('use((name), strlen32((name)));', 1),
                ('use(strlen32(name), name);', 1),
                ('use(name, nested(strlen32(name)));', 1),
                ('object->use(name, strlen32(name));', 1),
                ('(*callback)(name, strlen32(name));', 1),
                ('use(name, mutate(name), strlen32(name));', 0),
                ('use(name, (name[0] = 0), strlen32(name));', 0),
                ('if ((status = cy_fit_options_source(resolved, registry,\n'
                 '                                    name, strlen32(name),\n'
                 '                                    &source)) < 0) {\n'
                 '    cy_fit_resolved_options_destroy(&next);\n'
                 '    return status;\n'
                 '}', 1),
                ('mutate(name);', 0),
                ('name = replacement;', 0),
                ("name[0] = '\\0';", 0),
            ):
                with self.subTest(formatter=formatter, between=between):
                    path.write_text(
                        'void f(int i) {\n'
                        '    char name[64];\n'
                        f'    {formatter}((name), {arguments});\n'
                        f'    {between}\n'
                        '    schema.name_len = strlen32((name));\n'
                        '}\n'
                        'void g(char *name) { use(strlen32(name)); }\n',
                        encoding="utf-8")
                    result = subprocess.run(
                        [str(CSANE), "--no-project-config", "--file", str(path)],
                        cwd=self.root, text=True, capture_output=True, check=False)
                    self.assertIn(result.returncode, (0, 1), result.stderr)
                    self.assertEqual(
                        result.stdout.count('error[STYLE-STRLEN32-SNPRINTF]'),
                        expected, result.stdout + result.stderr)

    def test_function_headers_wrap_only_when_needed(self):
        path = self.root / "src" / "header_wrap.c"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text((
            "int32\n"
            "cy_fit_add_initial_state_guess(CyFitProblem *fit, char *name,\n"
            "                               double guess) { return 0; }\n"
            "void\n"
            "short_prototype(int32 first,\n"
            "                int32 second);\n"
            "int32\n"
            "single_line(int32 first, int32 second) { return 0; }\n"
            "void\n"
            "very_long_function_name_that_cannot_fit_on_one_line(\n"
            "    int32 first_argument_with_a_long_name,\n"
            "    int32 second_argument_with_a_long_name\n"
            ");\n"
            "void\n"
            "commented_header(int32 first, /* keep this split */\n"
            "                 int32 second);\n"
            "CY_PUBLIC CY_SHARED int32\n"
            "cy_minimize_residual_constrained(\n"
            "    int32 nx, double *x_io, CyMinimizeBounds *bounds,\n"
            "    CySolverResult *result) { return nx; }\n"
        ), encoding="utf-8")
        (self.root / ".csanecheck-extras.conf").write_text(
            "function-annotation CY_PUBLIC\nfunction-annotation CY_SHARED\n",
            encoding="utf-8")
        result = subprocess.run([str(CSANE), "--file", str(path)],
                                cwd=self.root, text=True,
                                capture_output=True, check=False)
        findings = re.findall(
            r":(\d+):\d+: error\[(FMT-FUNC-WRAP|FMT-FUNC-DECL-FIRST|FMT-FUNC-DEF-FIRST)\]",
            result.stdout,
        )
        self.assertEqual(findings, [("2", "FMT-FUNC-WRAP"),
                                    ("5", "FMT-FUNC-DECL-FIRST"),
                                    ("18", "FMT-FUNC-DEF-FIRST")],
                         result.stdout + result.stderr)

    def test_declaration_first_parameter_respects_column_limit(self):
        source = (
            "static int32\n"
            "cy_simulation_outcome_status(int32 execution_status,\n"
            "                             CySimulationResult *out,\n"
            "                             bool partial_valid);\n"
            "static int32 cy_simulation_outcome_status(int32 execution_status,\n"
            "                                          CySimulationResult *out,\n"
            "                                          bool partial_valid);\n"
            "CY_PUBLIC void public_function(\n"
            "    int32 a, int32 b);\n"
            "CY_SHARED char *\n"
            "shared_function(void);\n"
            "static void\n"
            "callback_function(void (*callback)(int32, int32), int32 a);\n"
            "void\n"
            "attributed_function(char *format, ...) ATTR_PRINTF(1, 2);\n"
            "static int32\n"
            "definition(int32 a) { return a; }\n"
            "void comment(/* preserve */\n"
            "    int32 a);\n"
            "static void declaration_with_a_long_name_and_parameters(\n"
            "    int32 first_argument_with_long_name,\n"
            "    int32 second_argument_with_long_name\n"
            ");\n"
            "static void later_parameter_with_a_long_name(\n"
            "    int32 a,\n"
            "    int32 second_argument_with_a_long_descriptive_name\n"
            ");\n"
        )
        for directory, expected in (
            ("src", ["2", "8", "11", "13", "15"]),
            ("cecup/src", ["2", "8", "11", "13", "15", "20", "24"]),
        ):
            with self.subTest(directory=directory):
                path = self.root / directory / "prototype.c"
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(source, encoding="utf-8")
                result = subprocess.run(
                    [str(CSANE), "--no-project-config", "--file", str(path)],
                    cwd=self.root, text=True, capture_output=True, check=False,
                )
                findings = re.findall(
                    r":(\d+):\d+: error\[FMT-FUNC-DECL-FIRST\]",
                    result.stdout,
                )
                self.assertEqual(findings, expected,
                                 result.stdout + result.stderr)

    def test_inline_function_header_parameter_alignment(self):
        path = self.root / "src" / "inline_headers.c"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text((
            "CY_RUNTIME_SCOPE void cy_dynamics_state_sparsity(CySystemRuntime *,\n"
            "                                               CySparsity *);\n"
            "CY_RUNTIME_SCOPE void cy_dynamics_input_sparsity(CySystemRuntime *,\n"
            "                                               CySparsity *);\n"
            "CY_RUNTIME_SCOPE void cy_output_state_sparsity(CySystemRuntime *,\n"
            "                                             CySparsity *);\n"
            "CY_RUNTIME_SCOPE void cy_output_input_sparsity(CySystemRuntime *,\n"
            "                                             CySparsity *);\n"
        ), encoding="utf-8")
        result = subprocess.run([str(CSANE), "--no-project-config", "--file", str(path)],
                                cwd=self.root, text=True,
                                capture_output=True, check=False)
        findings = re.findall(
            r":(\d+):\d+: error\[(FMT-FUNC-ALIGN|FMT-FUNC-WRAP)\]",
            result.stdout,
        )
        self.assertEqual(findings, [
            ("2", "FMT-FUNC-ALIGN"),
            ("4", "FMT-FUNC-ALIGN"),
            ("5", "FMT-FUNC-WRAP"),
            ("6", "FMT-FUNC-ALIGN"),
            ("7", "FMT-FUNC-WRAP"),
            ("8", "FMT-FUNC-ALIGN"),
        ], result.stdout + result.stderr)

    def test_inline_function_header_wrap_counts_prefix_and_indentation(self):
        path = self.root / "src" / "inline_wrap.c"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text((
            "void short_prototype(int32 first,\n"
            "                     int32 second);\n"
            "CY_RUNTIME_SCOPE void very_long_function_name_with_prefix(\n"
            "    CySystemRuntime *first, CySparsity *second);\n"
            "CY_RUNTIME_SCOPE void cy_dynamics_state_sparsity(CySystemRuntime *,\n"
            "                                                 CySparsity *);\n"
            "    void indented_function_with_very_long_name_and_arguments(int32 first,\n"
            "                                                             int32 second);\n"
            "static int32 same_line_definition(int32 first,\n"
            "                                  int32 second) {\n"
            "    return first + second;\n"
            "}\n"
        ), encoding="utf-8")
        result = subprocess.run([str(CSANE), "--no-project-config", "--file", str(path)],
                                cwd=self.root, text=True,
                                capture_output=True, check=False)
        align = re.findall(r":(\d+):\d+: error\[FMT-FUNC-ALIGN\]",
                           result.stdout)
        wrap = re.findall(r":(\d+):\d+: error\[FMT-FUNC-WRAP\]",
                          result.stdout)
        self.assertEqual(align, [], result.stdout + result.stderr)
        self.assertEqual(wrap, ["1", "9"], result.stdout + result.stderr)

    def test_inline_function_definition_alignment(self):
        path = self.root / "src" / "inline_definition.c"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text((
            "static int32 inline_definition(int32 first,\n"
            "           int32 second) {\n"
            "    return first + second;\n"
            "}\n"
        ), encoding="utf-8")
        result = subprocess.run([str(CSANE), "--no-project-config", "--file", str(path)],
                                cwd=self.root, text=True,
                                capture_output=True, check=False)
        align = re.findall(r":(\d+):\d+: error\[FMT-FUNC-ALIGN\]",
                           result.stdout)
        self.assertEqual(align, ["2"], result.stdout + result.stderr)

    def test_format_arguments_unnecessarily_wrap(self):
        path = self.root / "src" / "format_args_wrap.c"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text((
            "void f(void) {\n"
            "            error2(\"missing option '%.*s.%.*s'\\n\",\n"
            "                   spec->group_len, spec->group,\n"
            "                   spec->name_len, spec->name);\n"
            "}\n"
        ), encoding="utf-8")
        result = subprocess.run([str(CSANE), "--no-project-config", "--file", str(path)],
                                cwd=self.root, text=True,
                                capture_output=True, check=False)
        self.assertEqual(result.returncode, 1, result.stderr)
        findings = re.findall(
            r":(\d+):\d+: error\[(FMT-FORMAT-ARGS-WRAP)\]",
            result.stdout,
        )
        self.assertEqual(findings, [("3", "FMT-FORMAT-ARGS-WRAP")],
                         result.stdout)

    def test_format_arguments_wrap_only_when_they_fit(self):
        path = self.root / "src" / "format_args_long.c"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text((
            "void f(void) {\n"
            "    log(\"values: %d %d %d\",\n"
            "        first_argument_with_a_very_long_descriptive_name,\n"
            "        second_argument_with_a_very_long_descriptive_name,\n"
            "        third_argument_with_a_very_long_descriptive_name);\n"
            "}\n"
        ), encoding="utf-8")
        result = subprocess.run([str(CSANE), "--no-project-config", "--file", str(path)],
                                cwd=self.root, text=True,
                                capture_output=True, check=False)
        self.assertNotIn("FMT-FORMAT-ARGS-WRAP", result.stdout)

    def test_fmt_format_split_threshold(self):
        path = self.root / "format_split.c"
        path.write_text(r'''void f(void) {
    fmt_printf("first " RED("%d")
               " second %d"
               " third %d\n", x, y, z);
    fmt_fprintf(stderr, "first %d"
                " second %d"
                " third %d\n", x, y, nested(z, w));
    fmt_printf("first %d"
               " second %d"
               "\n", x, nested(y, z));
    fmt_printf("first %d second %d"
               " third %d\n", x, y, z);
    fmt_printf("first %d second %d third %d\n",
               long_argument_one, long_argument_two,
               long_argument_three);
    other_printf("first %d"
                 " second %d"
                 " third %d\n", x, y, z);
}
''', encoding="utf-8")
        result = subprocess.run(
            [str(CSANE), "--no-project-config", "--file", str(path)],
            cwd=self.root, text=True, capture_output=True, check=False,
        )
        findings = re.findall(r":(\d+):\d+: error\[FMT-FORMAT-SPLIT\]",
                              result.stdout)
        self.assertEqual(findings, ["2", "5"], result.stdout + result.stderr)

    def test_format_string_as_last_argument_does_not_crash(self):
        path = self.root / "src" / "format_last.c"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text((
            "void f(void) {\n"
            "    log(value,\n"
            "        \"value: %d\");\n"
            "}\n"
        ), encoding="utf-8")
        result = subprocess.run([str(CSANE), "--no-project-config", "--file", str(path)],
                                cwd=self.root, text=True,
                                capture_output=True, check=False)
        self.assertEqual(result.returncode, 1,
                         result.stdout + result.stderr)
        self.assertIn("error[FMT-CALL-WRAP]", result.stdout)

    def test_cy_run_requires_call(self):
        path = self.root / "cy_run.c"
        path.write_text(
            "#define CY_RUN(...) check(__VA_ARGS__)\n"
            "#define BAD(status) CY_RUN(status)\n"
            "#define GOOD() CY_RUN(operation())\n"
            "void test(void) {\n"
            "    CY_RUN(status);\n"
            "    CY_RUN((status));\n"
            "    CY_RUN(0);\n"
            "    CY_RUN(status < 0);\n"
            "    CY_RUN(status = other_status);\n"
            "    CY_RUN((int32)(status));\n"
            "    CY_RUN(SIZEOF(status));\n"
            "    CY_RUN(sizeof(status));\n"
            "    CY_RUN();\n"
            "    CY_RUN(operation());\n"
            "    CY_RUN(status = operation());\n"
            "    CY_RUN((operation()));\n"
            "    CY_RUN(CY_SET_INPUT_NAMES(sys, names));\n"
            "    CY_RUN(sys->operation());\n"
            "    CY_RUN((*operation)());\n"
            "    CY_RUN(operations[i]());\n"
            "    CY_RUN(operation(/* comment */));\n"
            "    CY_RUN_INTERRUPTIBLE(status);\n"
            "}\n", encoding="utf-8")
        result = subprocess.run(
            [str(CSANE), "--no-project-config", "--file", str(path)],
            cwd=self.root, text=True, capture_output=True, check=False)
        findings = re.findall(r":(\d+):\d+: error\[STYLE-CY-RUN-CALL\]",
                              result.stdout)
        self.assertEqual(findings, ["2", *map(str, range(5, 14))],
                         result.stdout + result.stderr)

    def test_forbidden_api_only_direct_calls(self):
        path = self.root / "src/api_calls.c"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text((
            "void f(void) {\n"
            "    strcpy(dst, src);\n"
            "    object.strcpy(dst, src);\n"
            "    object->strcpy(dst, src);\n"
            "    int32 strcpy(int32 dst, int32 src);\n"
            "    memcpy(dst, src, n);\n"
            "    assert(n > 0);\n"
            "    object.memcpy(dst, src, n);\n"
            "}\n"
            "#define COPY(dst, src, n) memcpy(dst, src, n)\n"
        ), encoding="utf-8")
        result = subprocess.run([str(CSANE), "--no-project-config", "--file", str(path)],
                                cwd=self.root, text=True, capture_output=True,
                                check=False)
        self.assertEqual(result.returncode, 1, result.stderr)
        findings = Counter((int(line), rule) for line, rule in
                           re.findall(r":(\d+):\d+: error\[(API-[A-Z-]+)\]",
                                      result.stdout))
        self.assertEqual(findings, Counter({
            (2, "API-NEVER"): 1,
            (6, "API-CBASE-ONLY"): 1,
            (7, "API-CBASE-ONLY"): 1,
            (10, "API-CBASE-ONLY"): 1,
        }), result.stdout)

    def test_forbidden_api_direct_call_edge_cases(self):
        path = self.root / "src/api_edge_cases.c"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text((
            "typedef int32 local_type;\n"
            "void f(void) {\n"
            "    (strcpy)(dst, src);\n"
            "    local_type strcpy(local_type value);\n"
            "    void (*strcpy)(void);\n"
            "    object->strcpy(dst, src);\n"
            "    // strcpy(dst, src);\n"
            "    char *text = \"strcpy(dst, src)\";\n"
            "}\n"
            "#define PASS(strcpy) strcpy\n"
            "#define COPY(dst, src) strcpy(dst, src)\n"
        ), encoding="utf-8")
        result = subprocess.run([str(CSANE), "--no-project-config", "--file", str(path)],
                                cwd=self.root, text=True, capture_output=True,
                                check=False)
        self.assertEqual(result.returncode, 1, result.stderr)
        findings = Counter((int(line), rule) for line, rule in
                           re.findall(r":(\d+):\d+: error\[(API-[A-Z-]+)\]",
                                      result.stdout))
        self.assertEqual(findings, Counter({
            (3, "API-NEVER"): 1,
            (11, "API-NEVER"): 1,
        }), result.stdout)


if __name__ == "__main__":
    unittest.main()
