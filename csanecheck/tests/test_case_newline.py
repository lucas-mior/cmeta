#!/usr/bin/env python3
"""Require a line break after switch case and default labels."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r":(\d+):(\d+): error\[FMT-CASE-NEWLINE\]")


class CaseNewlineTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "case_newline.c"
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

    def test_single_line_case_and_default_are_flagged(self):
        self.check('''int32
f(int32 kind, int32 ninputs, int32 nstates, int32 noutputs) {
    int32 limit = 0;

    switch (kind) {
    case 0: limit = ninputs; break;
    case 1: limit = nstates; break;
    case 2: limit = noutputs; break;
    case 3:
    default: return -1;
    }
    return limit;
}
''', [(6, 5), (7, 5), (8, 5), (10, 5)])

    def test_multiline_case_and_braced_case_are_allowed(self):
        self.check('''int32
f(int32 kind) {
    int32 limit = 0;

    switch (kind) {
    case 0: /* fallthrough */
    case 1:
        limit = 1;
        break;
    case 2: {
        int32 x = 2;
        limit = x;
        break;
    }
    default:
        return -1;
    }
    return limit;
}
''', [])

    def test_single_line_braced_case_and_chained_cases_are_flagged(self):
        self.check('''int32
f(int32 kind) {
    switch (kind) {
    case 0: case 1:
        return 1;
    case 2: { return 2; }
    default:
        return 0;
    }
}
''', [(4, 5), (6, 5)])

    def test_configured_exemption(self):
        config = Path(self.temp.name) / "policy.conf"
        config.write_text("allow-rule FMT-CASE-NEWLINE .*\\.c$\n",
                          encoding="utf-8")
        source = '''int32
f(int32 kind) {
    switch (kind) {
    case 0: return 1;
    default:
        return 0;
    }
}
'''
        self.check(source, [(4, 5)])
        self.check(source, [], config=config)


if __name__ == "__main__":
    unittest.main()
