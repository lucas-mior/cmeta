#!/usr/bin/env python3
"""STYLE-IF-LEN-ZERO: require <= 0 instead of == 0 for _len checks in if."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):\d+: error\[STYLE-IF-LEN-ZERO\]")


class IfLenZeroTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "if_len_zero.c"

    def check(self, source, expected, config=None):
        self.path.write_text(source, encoding="utf-8")
        command = [str(CHECKER), "--no-project-config", "--file",
                   str(self.path)]
        if config is not None:
            command += ["--config", str(config)]
        result = subprocess.run(
            command, cwd=ROOT, text=True, capture_output=True, check=False,
            timeout=5,
        )
        self.assertIn(result.returncode, (0, 1), result.stderr)
        found = [int(line) for line in DIAGNOSTIC.findall(result.stdout)]
        self.assertEqual(found, expected, result.stdout + result.stderr)
        return result.stdout

    def test_basic_and_member_patterns(self):
        self.check('''void f(void) {
    if (name_len == 0) { work(); }
    if (0 == name_len) { work(); }
    if (obj.name_len == 0) { work(); }
    if (ptr->message_len == 0) { work(); }
    if (0 == ptr->message_len) { work(); }
    if ((name_len) == (0)) { work(); }
    if (get_name_len() == 0) { work(); }
    if (ready) {
        work();
    } else if (unit_len == 0) {
        work();
    }
}
''', [2, 3, 4, 5, 6, 7, 8, 11])

    def test_compound_conditions_in_if(self):
        self.check('''void f(void) {
    if (text == NULL || text_len == 0) { work(); }
    if (diagnostic->message_len == 0 && diagnostic->cause_status == status) {
        work();
    }
    if ((a_len == 0) || (0 == b_len)) { work(); }
}
''', [2, 3, 6, 6])

    def test_allowed_patterns_not_reported(self):
        self.check('''void f(void) {
    if (name_len <= 0) { work(); }
    if (0 >= name_len) { work(); }
    if (name_len < 0) { work(); }
    if (name_len > 0) { work(); }
    if (name_len == 1) { work(); }
    if (len == 0) { work(); }
    if (ptr->len == 0) { work(); }
    if (_len == 0) { work(); }
    if (name_len + 1 == 0) { work(); }
    if (other == 0) { work(); }
    if (check(name_len == 0)) { work(); }
    while (name_len == 0) { work(); }
    bool empty = (name_len == 0);
    ASSERT(name_len == 0);
}
''', [])

    def test_rule_exemption(self):
        source = 'void f(void) { if (name_len == 0) { work(); } }\n'
        self.check(source, [1])
        config = Path(self.temp.name) / "csane.conf"
        config.write_text("allow-rule STYLE-IF-LEN-ZERO .*\\.c$\n",
                          encoding="utf-8")
        self.check(source, [], config)


if __name__ == "__main__":
    unittest.main()
