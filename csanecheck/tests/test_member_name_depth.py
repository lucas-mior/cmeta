#!/usr/bin/env python3
"""Combine member-access count with final member name components."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):(\d+): error\[STYLE-MEMBER-NAME-DEPTH\]")


class MemberNameDepthTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "member_name_depth.c"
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

    def test_todo_example_and_boundaries(self):
        source = '''void sample(void) {
    int32 valid = top_level->med_level.low.value_name_space_long;
    int32 valid2 = top_level->med_level.low.value_name_space;
    int32 valid3 = top_level->value_name_space_long_long;
    int32 valid4 = top_level->med_level.value_name_space_long_long;
    int32 valid5 = top->a.b.c.final_name_space;
    int32 bad = top_level->med_level.low.value_name_space_long_extra;
    int32 bad2 = top_level->med_level.value_name_space_long_long_long;
    int32 bad3 = top->a.b.c.final_name_space_long;
}
'''
        self.check(source, [
            (7, source.splitlines()[6].index("value_name_space_long_extra") + 1),
            (8, source.splitlines()[7].index("value_name_space_long_long_long") + 1),
            (9, source.splitlines()[8].index("final_name_space_long") + 1),
        ])

    def test_parentheses_subscripts_and_calls(self):
        source = '''void sample(void) {
    int32 valid = ((top->med.low)[index].value_name_space_long);
    int32 valid2 = get_top()->med.low[index].value_name_space_long;
    int32 valid3 = (*top->med.low).value_name_space_long;
    int32 bad = ((top->med.low)[index].value_name_space_long_extra);
    int32 bad2 = get_top()->med.low[index].value_name_space_long_extra;
    int32 bad3 = (*top->med.low).value_name_space_long_extra;
    int32 valid4 = get_top(index->a.b.c.value).field;
    int32 valid5 = left->a.b.c.value + right->a.b.c.value;
}
'''
        self.check(source, [
            (5, source.splitlines()[4].index("value_name_space_long_extra") + 1),
            (6, source.splitlines()[5].index("value_name_space_long_extra") + 1),
            (7, source.splitlines()[6].index("value_name_space_long_extra") + 1),
        ])

    def test_designators_and_independent_chains(self):
        source = '''void sample(void) {
    struct Value obj = {.first.second.third.final_name_space_long = 1};
    int32 valid = left->a.b.c + right->value_name_space_long_long;
    int32 valid2 = get(left->a.b.c.value).field;
    int32 valid3 = array[index->a.b.c.value].field;
}
'''
        self.check(source, [])

    def test_only_final_member_counts(self):
        source = '''void sample(void) {
    int32 valid = root->middle.low.value_name_space_long_extra.final;
    int32 valid2 = root->middle.low.value_name_space_long_extra[index].final;
    int32 valid3 = (*root->middle.low.value_name_space_long_extra).final;
    int32 valid4 = (root->middle.low.value_name_space_long_extra).final;
    int32 valid5 = get(root->middle.low.value_name_space_long).final;
    int32 invalid = get(root->middle.low.value_name_space_long_extra).final;
    int32 invalid2 = get((root->middle.low.value_name_space_long_extra)).final;
}
'''
        self.check(source, [
            (7, source.splitlines()[6].index("value_name_space_long_extra") + 1),
            (8, source.splitlines()[7].index("value_name_space_long_extra") + 1),
        ])

    def test_macros_and_conditional_branches(self):
        source = '''#define ACCESS(root) (root)->middle.low.value_name_space_long_extra
#if FEATURE
void sample(void) { top->middle.low.value_name_space_long_extra; }
#else
void sample(void) { top->middle.low.value_name_space_long_extra; }
#endif
'''
        self.check(source, [
            (1, source.splitlines()[0].index("value_name_space_long_extra") + 1),
            (3, source.splitlines()[2].index("value_name_space_long_extra") + 1),
            (5, source.splitlines()[4].index("value_name_space_long_extra") + 1),
        ])

    def test_exemptions(self):
        config = Path(self.temp.name) / "policy.conf"
        config.write_text("allow-rule STYLE-MEMBER-NAME-DEPTH .*\\.c$\n",
                          encoding="utf-8")
        source = "void sample(void) { top->a.b.value_name_space_long_extra; }\n"
        self.check(source, [(1, source.index("value_name_space_long_extra") + 1)])
        self.check(source, [], config=config)


if __name__ == "__main__":
    unittest.main()
