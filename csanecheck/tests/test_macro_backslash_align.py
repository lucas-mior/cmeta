#!/usr/bin/env python3
"""Multiline #define backslashes must occupy the same physical column."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(
    r":(\d+):(\d+): error\[FMT-MACRO-BACKSLASH-ALIGN\]"
)


def aligned_macro(lines, column=72):
    return "".join(line.ljust(column) + "\\\n" for line in lines[:-1]) + lines[-1] + "\n"


class MacroBackslashAlignTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "sample.h"
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, policy=""):
        if isinstance(source, str):
            source = source.encode("utf-8")
        self.path.write_bytes(source)
        config = self.path.parent / "csanecheck.conf"
        config.write_text(policy, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--config", str(config),
             "--file", str(self.path)],
            cwd=ROOT, capture_output=True, text=True, check=False, timeout=10,
        )
        self.assertIn(result.returncode, (0, 1), result.stdout + result.stderr)
        found = [(int(line), int(column))
                 for line, column in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)
        return result

    def test_requested_staggered_macro(self):
        source = r'''#define CY_EMIT_DEFAULT_FLAG(FIELD) \
    if (sys->simulation_defaults[CY_META_SIM_FIELD_##FIELD].set) { \
        if (any_default) { \
            STR_APPEND(out, "\n        | "); \
        } \
        STR_APPEND(out, "CY_SIM_DEFAULT_FIELD(" #FIELD ")"); \
        any_default = true; \
    }
'''
        lines = source.splitlines()
        self.check(source, [(i + 1, len(lines[i])) for i in range(1, 7)])

    def test_all_backslashes_aligned(self):
        self.check(aligned_macro([
            "#define CY_EMIT_DEFAULT_FLAG(FIELD)",
            "    if (sys->simulation_defaults[CY_META_SIM_FIELD_##FIELD].set) {",
            "        if (any_default) {",
            r'            STR_APPEND(out, "\n        | ");',
            "        }",
            '        STR_APPEND(out, "CY_SIM_DEFAULT_FIELD(" #FIELD ")");',
            "        any_default = true;",
            "    }",
        ]), [])

    def test_multiple_macros_have_independent_columns(self):
        source = (aligned_macro(["#define FIRST(x)", "    x", "    x + 1"], 34)
                  + "#define BAD(x) \\\n    x \\\n    x + 1\n"
                  + aligned_macro(["#define THIRD", "    1", "    2"], 50))
        self.check(source, [(5, 7)])

    def test_crlf_splices_and_indented_hash(self):
        source = b"  # define X \\\r\n    foo \\\r\n    bar\r\n"
        self.check(source, [(2, 9)])

    def test_ignored_non_defines_and_ordinary_code(self):
        source = r'''#if defined(A) \
        || defined(B) \
  || defined(C)
#endif
char *literal = "#define NOPE \\";
// #define COMMENT \
// wrong \
// other
/* #define BLOCK \
   nope \
   other */
#define SIMPLE 1
#define ONE_SPLICE \
    42
'''
        self.check(source, [])

    def test_only_the_final_physical_backslash_counts(self):
        source = r'''#define M \
    STR_APPEND(out, "\n \\a");                    \
    STR_APPEND(out, "\n \\b");                    \
    done()
'''
        self.check(source, [(2, 51), (3, 51)])

    def test_allowed_configuration_exception(self):
        source = "#define M \\\n    x \\\n    y\n"
        self.check(source, [(2, 7)])
        self.check(source, [], "allow-rule FMT-MACRO-BACKSLASH-ALIGN .*\\.h\n")

    def test_short_macros_and_no_continuations(self):
        self.check("#define ONE 1\n#define TWO \\\n    2\n", [])


if __name__ == "__main__":
    unittest.main()
