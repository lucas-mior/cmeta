#!/usr/bin/env python3
"""Member chains count the root plus each successive field access."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):(\d+): error\[STYLE-MEMBER-DEPTH\]")


class MemberDepthTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "member_depth.c"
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

    def test_todo_example_and_four_access_boundary(self):
        source = '''void example(void) {
    int32 valid = top_level->med_level.low.lower->value;
    int32 invalid = top_level->med_level.low.lower->value.x;
}
'''
        self.check(source, [(3, source.splitlines()[2].index(".x") + 1)])

    def test_mixed_member_access_with_indexing_calls_and_parentheses(self):
        source = '''void example(void) {
    int32 invalid = ((top->med.low)[index].lower)->value.x;
    int32 also_bad = get_top()->med.low[index].lower.value.tail;
    int32 okay = get_top(arg->med.low.lower.value)->leaf;
}
'''
        self.check(source, [
            (2, source.splitlines()[1].index(".x") + 1),
            (3, source.splitlines()[2].index(".tail") + 1),
        ])

    def test_separate_expressions_and_designators(self):
        source = '''void example(void) {
    int32 okay = left->a.b.c.d + right->a.b.c.d;
    int32 not_joined = get(left->a.b.c.d).field;
    int32 indexed = get(array[index->a.b.c.d]).field;
    struct Example value = {.a.b.c.d.e.f = 1};
}
'''
        self.check(source, [])

    def test_macro_body_and_conditional_branches(self):
        source = '''#define FIELD_OF(root) (root)->a.b.c.d.e
#if FEATURE
void example(void) {
    int32 value = root->a.b.c.d.e;
}
#else
void example(void) {
    int32 value = root->a.b.c.d.e;
}
#endif
'''
        self.check(source, [
            (1, source.splitlines()[0].index(".e") + 1),
            (4, source.splitlines()[3].index(".e") + 1),
            (8, source.splitlines()[7].index(".e") + 1),
        ])

    def test_parenthesized_dereference_and_macro_argument(self):
        source = '''#define ROOT(object) (*(object))
void example(void) {
    int32 bad = (*root->med.low.lower.value).field;
    int32 good = (*root->med.low.lower).field;
}
'''
        self.check(source, [
            (3, source.splitlines()[2].index(".field") + 1),
        ])

    def test_exemptions(self):
        config = Path(self.temp.name) / "policy.conf"
        config.write_text("allow-rule STYLE-MEMBER-DEPTH .*\\.c$\n",
                          encoding="utf-8")
        source = "void example(void) { root->a.b.c.d.e; }\n"
        self.check(source, [(1, source.index(".e") + 1)])
        self.check(source, [], config=config)


if __name__ == "__main__":
    unittest.main()
