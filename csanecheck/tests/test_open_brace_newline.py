#!/usr/bin/env python3
"""Prohibit an empty line immediately after an opening curly brace."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(
    r":(\d+):(\d+): error\[FMT-OPEN-BRACE-NEWLINE\]: (.*)"
)
MESSAGE = "do not put an empty line immediately after '{'"


class OpenBraceNewlineTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, config="", name="open_brace.c"):
        path = self.root / name
        config_path = self.root / "csanecheck.conf"
        path.write_text(source, encoding="utf-8")
        config_path.write_text(config, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--config", str(config_path),
             "--file", str(path)],
            cwd=ROOT, capture_output=True, text=True, check=False,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        found = [(int(line), int(column), msg)
                 for line, column, msg in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found,
                         [(line, col, MESSAGE) for line, col in expected],
                         result.stdout + result.stderr)

    def test_function_control_type_and_initializer_braces(self):
        source = """struct Bad {

    int32 field;
};

enum BadEnum {

    BAD_ITEM,
};

void f(int32 x) {

    int32 arr[2] = {

        1,
        2,
    };
    if (x) {

        use(arr[0]);
    } else {

        use(arr[1]);
    }
    for (int32 i = 0; i < x; i += 1) {
   
        use(i);
    }
}
"""
        self.check(source, [
            (1, 12),
            (6, 14),
            (11, 17),
            (13, 20),
            (18, 12),
            (21, 12),
            (25, 38),
        ])

    def test_valid_braces_comments_and_strings(self):
        source = """struct Good {
    int32 field;

    int32 other;
};

void f(int32 x) {
    /* Comment right after opening brace, then blank line. */

    int32 arr[2] = {1, 2};
    char *text = "{\\n\\n}";
    // {
    //
    if (x) { /* multi-line

        comment starting on brace line */
        use(arr[0]);
    }
    if (x > 1) { // inline comment

        use(arr[1]);
    }
    if (x > 2) { /* inline block */

        use(text);
    }
}
"""
        self.check(source, [(19, 16), (23, 16)])

    def test_define_after_the_empty_line(self):
        for define in ("#define X 1", "    #define X 1", "# define X 1",
                       "#define X(a) \\\n    (a)"):
            with self.subTest(define=define):
                self.check("void f(void) {\n\n" + define
                           + "\n    use(X);\n}\n", [])
        for line in ("#undef X", "#if X\n#endif", "#include \"x.h\"",
                     "    define(X);", "// #define X 1", "\n#define X 1"):
            with self.subTest(line=line):
                self.check("void f(void) {\n\n" + line
                           + "\n    use(X);\n}\n", [(1, 14)])

    def test_preprocessor_branches_exemptions_and_generated_headers(self):
        source = """void f(int32 x) {
#if defined(OPT)
    if (x) {

        use(x);
    }
#else
    if (x) {
        use(x);
    }
#endif
}
"""
        self.check(source, [(3, 12)])
        self.check(source, [],
                   config="allow-rule FMT-OPEN-BRACE-NEWLINE .*\n")
        self.check(source, [], name="generated.meta.h")


if __name__ == "__main__":
    unittest.main()
