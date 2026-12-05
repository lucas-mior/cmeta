#!/usr/bin/env python3
"""Comment-density limits for C implementations and headers."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
RULE = re.compile(r"error\[SRC-COMMENT-RATIO\]: (.*)")


class CommentRatioTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, suffix, expected, args=None):
        path = self.root / ("sample" + suffix)
        path.write_bytes(source.encode("utf-8"))
        command = [str(CHECKER), "--no-project-config"]
        if args:
            command.extend(args)
        result = subprocess.run(
            command + ["--file", str(path)], cwd=ROOT,
            capture_output=True, text=True, check=False, timeout=10,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        self.assertEqual(RULE.findall(result.stdout), expected,
                         result.stdout + result.stderr)

    def test_tiny_file_limit_is_inclusive(self):
        for suffix in (".c", ".h"):
            with self.subTest(suffix=suffix):
                self.check("// comment\n" * 49 + "int x;\n" * 50, suffix, [])
                self.check("// comment\n" * 49 + "int x;\n" * 49, suffix, [])
                self.check("// comment\n" * 51 + "int x;\n" * 48, suffix, [
                    "50 of 99 nonblank lines contain comments; exceeds 50% limit",
                ])

    def test_c_limit_is_inclusive(self):
        self.check("// comment\n" * 14 + "int x;\n" * 86, ".c", [])
        self.check("// comment\n" * 15 + "int x;\n" * 85, ".c", [])
        self.check("// comment\n" * 17 + "int x;\n" * 83, ".c", [
            "16 of 100 nonblank lines contain comments; exceeds 15% limit",
        ])

    def test_h_limit_is_inclusive(self):
        self.check("// comment\n" * 44 + "int x;\n" * 56, ".h", [])
        self.check("// comment\n" * 45 + "int x;\n" * 55, ".h", [])
        self.check("// comment\n" * 47 + "int x;\n" * 53, ".h", [
            "46 of 100 nonblank lines contain comments; exceeds 45% limit",
        ])

    def test_100_line_threshold_includes_blank_lines(self):
        source = "// comment\n" * 3 + "int x;\n"
        for suffix, limit in ((".c", 15), (".h", 45)):
            with self.subTest(suffix=suffix):
                self.check(source + "\n" * 95, suffix, [])
                self.check(source + "\n" * 96, suffix, [
                    f"2 of 4 nonblank lines contain comments; exceeds {limit}% limit",
                ])

    def test_c_large_file_uses_eight_percent(self):
        self.check("// comment\n" * 80 + "int x;\n" * 920, ".c", [])
        self.check("// comment\n" * 82 + "int x;\n" * 918, ".c", [
            "81 of 1000 nonblank lines contain comments; exceeds 8% limit",
        ])
        self.check("// comment\n" * 81 + "int x;\n" * 918, ".c", [])

    def test_h_large_file_uses_thirty_five_percent(self):
        self.check("// comment\n" * 350 + "int x;\n" * 650, ".h", [])
        self.check("// comment\n" * 352 + "int x;\n" * 648, ".h", [
            "351 of 1000 nonblank lines contain comments; exceeds 35% limit",
        ])
        self.check("// comment\n" * 351 + "int x;\n" * 648, ".h", [])

    def test_999_lines_respects_small_file_limit(self):
        self.check("// comment\n" * 149 + "int x;\n" * 850, ".c", [])
        self.check("// comment\n" * 151 + "int x;\n" * 848, ".c", [
            "150 of 999 nonblank lines contain comments; exceeds 15% limit",
        ])
        self.check("// comment\n" * 449 + "int x;\n" * 550, ".h", [])
        self.check("// comment\n" * 451 + "int x;\n" * 548, ".h", [
            "450 of 999 nonblank lines contain comments; exceeds 45% limit",
        ])

    def test_4999_lines_respects_middle_file_limit(self):
        self.check("// comment\n" * 399 + "int x;\n" * 4600, ".c", [])
        self.check("// comment\n" * 401 + "int x;\n" * 4598, ".c", [
            "400 of 4999 nonblank lines contain comments; exceeds 8% limit",
        ])
        self.check("// comment\n" * 1749 + "int x;\n" * 3250, ".h", [])
        self.check("// comment\n" * 1751 + "int x;\n" * 3248, ".h", [
            "1750 of 4999 nonblank lines contain comments; exceeds 35% limit",
        ])

    def test_c_very_large_file_uses_four_percent(self):
        self.check("// comment\n" * 199 + "int x;\n" * 4801, ".c", [])
        self.check("// comment\n" * 200 + "int x;\n" * 4800, ".c", [])
        self.check("// comment\n" * 202 + "int x;\n" * 4798, ".c", [
            "201 of 5000 nonblank lines contain comments; exceeds 4% limit",
        ])
        self.check("// comment\n" * 201 + "int x;\n" * 4798, ".c", [])
        self.check("// comment\n" * 202 + "int x;\n" * 4799, ".c", [
            "201 of 5001 nonblank lines contain comments; exceeds 4% limit",
        ])

    def test_h_very_large_file_keeps_thirty_five_percent(self):
        self.check("// comment\n" * 1750 + "int x;\n" * 3250, ".h", [])
        self.check("// comment\n" * 1752 + "int x;\n" * 3248, ".h", [
            "1751 of 5000 nonblank lines contain comments; exceeds 35% limit",
        ])
        self.check("// comment\n" * 1752 + "int x;\n" * 3249, ".h", [
            "1751 of 5001 nonblank lines contain comments; exceeds 35% limit",
        ])

    def test_blank_lines_count_for_file_size_only(self):
        source = "// comment\n" * 2 + "int x;\n" * 8
        self.check(source + "\n" * 989, ".c", [])
        self.check(source + "\n" * 990, ".c", [
            "1 of 10 nonblank lines contain comments; exceeds 8% limit",
        ])
        source = "// comment\n" * 3 + "int x;\n" * 2
        self.check(source + "\n" * 994, ".h", [])
        self.check(source + "\n" * 995, ".h", [
            "2 of 5 nonblank lines contain comments; exceeds 35% limit",
        ])
        source = "// comment\n" * 2 + "int x;\n" * 22
        self.check(source + "\n" * 4975, ".c", [])
        self.check(source + "\n" * 4976, ".c", [
            "1 of 24 nonblank lines contain comments; exceeds 4% limit",
        ])
        source += "int x;\n"
        self.check(source + "\n" * 4975, ".c", [])

    def test_multiple_comments_on_a_single_line_count_once(self):
        self.check("int x; /* one */ /* two */\n"
                   "int y; // inline\nint z;\n", ".c", [
            "2 of 3 nonblank lines contain comments; exceeds 50% limit",
        ])

    def test_multiline_block_comment_counts_each_nonblank_line(self):
        self.check("// copyright\n/* opening\n * body\n */\nint x;\n",
                   ".h", [
            "3 of 5 nonblank lines contain comments; exceeds 50% limit",
        ])

    def test_first_multiline_comment_is_excluded(self):
        self.check("/* copyright\n * notice\n */ // one\n"
                   "// two\n// three\n// four\n", ".c", [
            "4 of 6 nonblank lines contain comments; exceeds 50% limit",
        ])

    def test_literals_do_not_count_as_comments(self):
        self.check('char *a = "// not a comment";\n'
                   'char *b = "/* not a comment */";\n'
                   "char slash = '/';\n", ".c", [])

    def test_blank_lines_do_not_dilute_ratio(self):
        self.check("// one\n\n    \n// two\n// three\n", ".c", [
            "2 of 3 nonblank lines contain comments; exceeds 50% limit",
        ])

    def test_crlf_and_missing_final_newline(self):
        self.check("/* first */\r\n// second\r\n// last", ".h", [
            "2 of 3 nonblank lines contain comments; exceeds 50% limit",
        ])

    def test_empty_file(self):
        self.check("", ".c", [])
        self.check("\n \n\t\n", ".h", [])

    def test_config_exemption(self):
        config = self.root / "checker.conf"
        config.write_text("allow-rule SRC-COMMENT-RATIO .*\n",
                          encoding="utf-8")
        self.check("// only a comment\n", ".c", [],
                   ["--config", str(config)])


if __name__ == "__main__":
    unittest.main()
