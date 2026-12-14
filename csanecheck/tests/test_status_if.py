#!/usr/bin/env python3
"""Regression cases for status assignment followed by a check."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
CSANE = ROOT / "bin/csanecheck"


class StatusIfTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def check_findings(self, source, expected, rule="STYLE-STATUS-IF",
                       macro=None, path=None):
        if path is None:
            path = self.root / "sample.c"
        path.write_text(source, encoding="utf-8")
        result = subprocess.run(
            [str(CSANE), "--no-project-config", "--file", str(path)],
            cwd=self.root, text=True, capture_output=True, check=False,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        lines = [int(number) for number in re.findall(
            rf":(\d+):\d+: error\[{rule}\]", result.stdout,
        )]
        self.assertEqual(lines, expected, result.stdout + result.stderr)
        if macro is not None:
            self.assertEqual(re.findall(
                r"error\[STYLE-STATUS-RUN\]: use (\w+)\(", result.stdout,
            ), [macro] * len(expected), result.stdout)

    def test_exact_case_and_reused_status(self):
        self.check_findings(
            "int32 example(void) {\n"
            "    int32 status;\n"
            "    status = cy_option_registry_init(&combined);\n"
            "    if (status < 0) {\n"
            "        goto cleanup;\n"
            "    }\n"
            "    status = cy_option_registry_add_registry(&combined, &other);\n"
            "    if (status < 0) {\n"
            "        goto cleanup;\n"
            "    }\n"
            "cleanup:\n"
            "    return status;\n"
            "}\n",
            [3, 7],
        )

    def test_multiline_calls_comments_and_nested_blocks(self):
        self.check_findings(
            "void example(void) {\n"
            "    int32 status;\n"
            "    {\n"
            "        status = operation(\n"
            "            first, second); // retain note\n"
            "\n"
            "        if (((status < 0))) {\n"
            "            goto cleanup;\n"
            "        }\n"
            "    }\n"
            "cleanup:\n"
            "    use(status);\n"
            "}\n",
            [4],
        )

    def test_other_variables_and_conditions_are_not_flagged(self):
        self.check_findings(
            "void example(void) {\n"
            "    int32 result;\n"
            "    result = operation();\n"
            "    if (result < 0) { return; }\n"
            "    int32 status;\n"
            "    status = operation();\n"
            "    if (status == 0) { return; }\n"
            "    status = operation();\n"
            "    if (status <= 0) { return; }\n"
            "    status = operation();\n"
            "    if ((status < 0) && retry()) { return; }\n"
            "    status = 1;\n"
            "    if (status < 0) { return; }\n"
            "}\n",
            [],
        )

    def test_intervening_actions_and_different_scopes_not_flagged(self):
        self.check_findings(
            "void example(void) {\n"
            "    int32 status;\n"
            "    status = operation();\n"
            "    side_effect();\n"
            "    if (status < 0) { return; }\n"
            "    { status = operation(); }\n"
            "    if (status < 0) { return; }\n"
            "    status = operation();\n"
            "#if defined(FEATURE)\n"
            "    if (status < 0) { return; }\n"
            "#endif\n"
            "}\n",
            [],
        )

    def test_conditional_branch_pair_and_nonstatement_usage(self):
        self.check_findings(
            "void example(void) {\n"
            "    int32 status;\n"
            "#if defined(FEATURE)\n"
            "    status = operation();\n"
            "    if (status < 0) { return; }\n"
            "#endif\n"
            "    object.status = operation();\n"
            "    if (status < 0) { return; }\n"
            "    consume(status = operation());\n"
            "    if (status < 0) { return; }\n"
            "}\n",
            [4],
        )

    def test_run_status_pairs(self):
        source = (
            "void example(void) {\n"
            "    int32 status;\n"
            "    status = operation();\n"
            "    ASSERT_EQ(status, 0);\n"
            "    status = operation(\n"
            "        first, second); // retain note\n"
            "    ASSERT_EQ(status, 0);\n"
            "    {\n"
            "        int32 status = operation();\n"
            "        ASSERT_EQ(status, 0);\n"
            "    }\n"
            "}\n"
        )
        self.check_findings(source, [3, 5, 9], "STYLE-STATUS-RUN", "RUN")
        # The repository marker, not the checkout name or callee, selects CY_RUN.
        src = self.root / "src"
        src.mkdir()
        (src / "cy_public.h").touch()
        self.check_findings(source, [3, 5, 9], "STYLE-STATUS-RUN", "CY_RUN",
                            src / "example.c")
        cbase = self.root / "cbase"
        cbase.mkdir()
        self.check_findings(source, [3, 5, 9], "STYLE-STATUS-RUN", "RUN",
                            cbase / "sample.c")

    def test_run_ignores_nonadjacent_and_other_checks(self):
        self.check_findings(
            "void example(void) {\n"
            "    int32 status;\n"
            "    status = operation();\n"
            "    ASSERT_EQ(status, -1);\n"
            "    status = operation();\n"
            "    ASSERT_EQ(status, 0, other);\n"
            "    status = operation();\n"
            "    use(status);\n"
            "    ASSERT_EQ(status, 0);\n"
            "    status = 0;\n"
            "    ASSERT_EQ(status, 0);\n"
            "    object.status = operation();\n"
            "    ASSERT_EQ(status, 0);\n"
            "    status = operation();\n"
            "#if defined(FEATURE)\n"
            "    ASSERT_EQ(status, 0);\n"
            "#endif\n"
            "    RUN(operation());\n"
            "    ASSERT_EQ(operation(), 0);\n"
            "}\n",
            [], "STYLE-STATUS-RUN",
        )


if __name__ == "__main__":
    unittest.main()
