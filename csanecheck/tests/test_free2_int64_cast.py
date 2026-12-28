#!/usr/bin/env python3
"""malloc2 and free2 cast their size to int64, so call sites do not."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(
    r":(\d+):(\d+): error\[STYLE-(FREE2|MALLOC2|SIZEOF)-INT64-CAST\]"
)


class Free2Int64CastTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "free2_int64_cast.c"
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected):
        self.path.write_text(source, encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--file", str(self.path)],
            cwd=ROOT, capture_output=True, text=True, check=False,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        found = [(int(line), int(column), rule)
                 for line, column, rule in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)

    def check_size(self, size, rule):
        self.check("void\nf(void) {\n    free2(ptr, " + size + ");\n"
                   "    return;\n}\n",
                   [(3, 16, rule)] if rule else [])
        if rule == "FREE2":
            rule = "MALLOC2"
        self.check("void\nf(void) {\n    ptr = malloc2(" + size + ");\n"
                   "    return;\n}\n",
                   [(3, 19, rule)] if rule else [])

    def test_redundant_casts(self):
        for size in (
            "(int64)nrows*ncols*SIZEOF(*ptr)",
            "(int64)holder->count*SIZEOF(*ptr)",
            "(int64)(count + 1)*SIZEOF(*ptr)",
            "(int64)count(x)*SIZEOF(*ptr)",
            "(int64)ptr_len + 1",
            "(int64)items[i].name_len + 1",
            "(int64)nrows*ncols",
            "(int64)size",
            "(int64)*size",
            "( int64 ) /* gap */ size",
            "(int64)(a*b*c)",
        ):
            with self.subTest(size=size):
                self.check_size(size, "FREE2")

    def test_reported_only_once_with_sizeof_rule(self):
        self.check_size("(int64)count*SIZEOF(*ptr)", "SIZEOF")
        self.check_size("(int64)(count)*SIZEOF(*ptr)", "SIZEOF")

    def test_allowed_sizes(self):
        for size in (
            "count*SIZEOF(*ptr)",
            "nrows*ncols*SIZEOF(*ptr)",
            "term*nrows*ncols",
            "(int64)term*nrows*ncols",
            "(int64)holder->a*b[i]*(c + d)",
            "ptr_len + 1",
            "(uint64)nrows*ncols",
            "((int64)a*b + c)*SIZEOF(*ptr)",
            "a + (int64)b*c",
        ):
            with self.subTest(size=size):
                self.check_size(size, None)

    def test_other_functions(self):
        self.check("""void
f(int32 nrows, int32 ncols) {
    char *a = xmalloc((int64)nrows*ncols, false);
    other(a, (int64)nrows*ncols);
    ops->free2(a, (int64)nrows*ncols);
    ops->malloc2((int64)nrows*ncols);
    // free2(a, (int64)nrows*ncols);
    return;
}
""", [])

    def test_macros(self):
        self.check("""#define FREE(P, N) free2(P, (int64)N + 1)
#define FREE_SPLIT(P, N) \\
    free2(P, \\
          (int64)N + 1)
#define free2(POINTER, SIZE_EXPR) free2_(POINTER, (int64)SIZE_EXPR)
#define NEW(N) malloc2((int64)N + 1)
#define malloc2(SIZE_EXPR) xmalloc((int64)SIZE_EXPR, false)
""", [(1, 29, "FREE2"), (4, 11, "FREE2"), (6, 24, "MALLOC2")])


if __name__ == "__main__":
    unittest.main()
