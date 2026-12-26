#!/usr/bin/env python3
"""A single equality in ASSERT should use ASSERT_EQ or ASSERT_EQ_ENUM."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[STYLE-ASSERT-EQ\]: use (\w+)\(")
XENUM = """#define ENUM_NAME Day
#define ENUM_BITFLAGS %s
#define ENUM_PREFIX_ DAY_
#define ENUM_FIELDS       \\
    XX(DAY_SUNDAY, "sun") \\
    XX(DAY_MONDAY)
#include "xenums.c"
"""


class AssertEqTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.dir = Path(self.temp.name)
        self.path = self.dir / "assert_eq.c"
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def run_checker(self):
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--file", str(self.path)],
            cwd=self.dir, capture_output=True, text=True, check=False,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        return DIAGNOSTIC.findall(result.stdout)

    def check(self, conditions, macro, before="", parameters="int32 a"):
        """Each condition must suggest the macro, or nothing if None."""
        source = before + "void f(" + parameters + ") {\n"
        first = source.count("\n") + 1
        source += "".join("    ASSERT(" + c + ");\n" for c in conditions)
        self.path.write_text(source + "}\n", encoding="utf-8")
        expected = [(str(first + i), macro) for i in range(len(conditions))]
        self.assertEqual(self.run_checker(), expected if macro else [], source)

    def test_values(self):
        self.check(["a == b", "a == 0", "0 == a", "(a == b)", "a == -1",
                    "a == 1.5", "c == 'x'", "s->len == other_len",
                    "f(a, b) == n", "ARRAY_LEN(a) == n", "a + 1 == b*2",
                    "x[i] == (int64)i",
                    "a /* c */ == b"], "ASSERT_EQ")

    def test_other_conditions(self):
        self.check(["x == y && a == b", "a == 1 || b == 2", "a", "a != b",
                    "a == b ? c : d", "a = b == c", "f(a == b)",
                    "!(a == b)", "a == b == c", "(a == b) | c"], None)

    def test_null_and_conditions(self):
        self.check(["f() == NULL", "NULL == p", "a == true", "false == a",
                    "(a < b) == flag", "flag == (a != 0)", "flag == !a",
                    "flag == (a && b)"], None)

    def test_integers_above_llong_max(self):
        self.check(["a == 0x8000000000000000ull",
                    "a == 18446744073709551615ull"], None)
        self.check(["a == 0x7fffffffffffffffull"], "ASSERT_EQ")

    def test_hashes(self):
        self.check(["hash == b", "a == entry->hash", "name_hash == 0",
                    "rapidhash(a, n) == b", "a == getHash(b)",
                    "a == HASH(b)", "hashes[i] == b"], None)
        self.check(["a == 'h' /* hash */", "has == b"], "ASSERT_EQ")

    def test_pointers(self):
        self.check(["p == q", "s->next == p", "p + 1 == q", "f(p) == p",
                    "&a == b", "a == (char *)b", "name(a) == b"], None,
                   before="static char *\nname(int32 a);\n",
                   parameters="char *p, struct S *q")
        self.check(["*p == a", "p[0] == a", "p->len == a", "*p == 0"],
                   "ASSERT_EQ", parameters="struct S *p, int32 a")

    def test_function_pointers(self):
        before = ("typedef struct S {\n"
                  "    void (*h)(int32 a);\n"
                  "    int32 (*rows)[3];\n"
                  "    int32 n;\n"
                  "} S;\n")
        self.check(["s->h == g", "g == s->h", "CB(s)->h == g",
                    "fn == g"], None, before=before,
                   parameters="S *s, void (*fn)(int32 a)")
        self.check(["s->n == a", "CB(s)->n == a"], "ASSERT_EQ",
                   before=before, parameters="S *s, int32 a")

    def test_enum_objects(self):
        self.check(["kind == b", "s->kind == other", "b == kind",
                    "get(a) == b", "a == (enum Kind)b"], None,
                   before="enum Kind\nget(int32 a);\n",
                   parameters="enum Kind kind")

    def test_plain_enum_constants(self):
        self.check(["kind == KIND_A", "KIND_B == s->kind", "f(a) == KIND_A",
                    "kind == (KIND_A|KIND_B)", "2 == KIND_COUNT",
                    "kind == EXTERNAL_CONSTANT"], None,
                   before="enum Kind { KIND_A, KIND_B, KIND_COUNT };\n")

    def test_numeric_macros(self):
        self.check(["a == SIZE", "a == NEGATIVE", "a == SIZE - 1"],
                   "ASSERT_EQ",
                   before="#define SIZE 16\n#define NEGATIVE (-1)\n")
        self.check(["a == ALIAS"], None, before="#define ALIAS KIND_A\n")
        self.check(["a == EMPTY"], None, before="#define EMPTY\n")
        self.check(["a == b"], "ASSERT_EQ",
                   before="#define EMPTY\n#define ENUM_FIELDS\n"
                          "#define ENUM_BITFLAGS\n#define OPEN (\n"
                          '#include "xenums.c"\n')

    def test_xenum_constants(self):
        conditions = ["day == DAY_SUNDAY", "DAY_MONDAY == s->day",
                      "DAY_parse(a) == DAY_MONDAY"]
        self.check(conditions, "ASSERT_EQ_ENUM", before=XENUM % 0)
        self.check(conditions, None, before=XENUM % 1)
        self.check(["day == DAY_OTHER"], None, before=XENUM % 0)

    def test_xenum_fields_in_another_macro(self):
        fields = ('#define DAYS XX(DAY_SUNDAY, "sun") XX(DAY_MONDAY)\n'
                  "#define ENUM_BITFLAGS 0\n#define ENUM_FIELDS DAYS\n")
        self.check(["day == DAY_MONDAY"], "ASSERT_EQ_ENUM",
                   before=fields + '#include "cbase/xenums.c"\n')
        self.check(["day == DAY_MONDAY"], None, before=fields)

    def test_declarations_in_a_header(self):
        header = self.dir / "days.h"
        include = '#include "days.h"\n'
        declarations = ("struct S { char *text; enum Kind kind; };\n"
                        "#define SIZE 16\n")

        header.write_text(XENUM % 0 + declarations, encoding="utf-8")
        # The second run answers from the cached scan of the header.
        for _ in range(2):
            self.check(["day == DAY_MONDAY"], "ASSERT_EQ_ENUM", before=include)
            self.check(["a == SIZE"], "ASSERT_EQ", before=include)
            self.check(["s->text == b", "s->kind == b"], None, before=include)
        # Changing only the header must invalidate the cached findings.
        self.check(["day == DAY_MONDAY"], "ASSERT_EQ_ENUM", before=include)
        header.write_text(XENUM % 1 + declarations, encoding="utf-8")
        self.assertEqual(self.run_checker(), [])


if __name__ == "__main__":
    unittest.main()
