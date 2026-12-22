#!/usr/bin/env python3
"""Require an empty line after an early return if statement."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(
    r":(\d+):(\d+): error\[FMT-EARLY-RETURN-NEWLINE\]: (.*)"
)
MESSAGE = "add an empty line after an early return if statement"


class EarlyReturnNewlineTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, config="", name="early_return.c"):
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

    def test_user_example(self):
        source = """static void
bad_function(void *arg, int32 *value) {
    if (arg == NULL) {
        return;
    }
    if (value == NULL) {
        return;
    }
    do_stuff(arg);
    return;
}

static void
good_function(void *arg, int32 *value) {
    if (arg == NULL) {
        return;
    }
    if (value == NULL) {
        return;
    }

    do_stuff(arg);
    return;
}
"""
        self.check(source, [(8, 5)])

    def test_multi_statement_early_return_bodies_and_chaining(self):
        source = """int32
f(int32 a, int32 b) {
    if (a < 0) {
        log_error(a);
        return -1;
    }
    if (b < 0) {
        return -2;
    }
    do_work(a, b);
    if (a == b) {
        cleanup(a);
        return 0;
    }
    finish(b);
    return 1;
}
"""
        self.check(source, [(9, 5), (14, 5)])

    def test_exempt_following_return_else_block_end_and_switch_cases(self):
        source = """int32
f(int32 kind, int32 x) {
    if (kind == 0) {
        return 1;
    } else {
        do_other(x);
    }
    step_one();
    if (kind == 1) {
        do_one(x);
    } else if (kind == 2) {
        return 2;
    }
    step_two();
    switch (kind) {
    case 3:
        if (x == 0) {
            return 3;
        }
    case 4:
        if (x < 0) {
            return 4;
        }
        return 5;
    default:
        break;
    }
    if (x > 10) {
        return 6;
    }
    return 0;
}
"""
        self.check(source, [])

    def test_nested_blocks_loops_and_comments(self):
        source = """int32
f(int32 n, int32 *items) {
    for (int32 i = 0; i < n; i += 1) {
        if (items[i] < 0) {
            return -1;
        }
        process(items[i]);
        if (items[i] == 0) {
            return 0;
        }

        /* Comment after empty line is fine. */
        finish(items[i]);
        if (items[i] == 1) {
            return 1;
        }
        /* Comment without empty line is still missing an empty line. */
        more(items[i]);
        if (items[i] == 2) {
            return 2;
        }
        /* Blank line inside a block comment

           does not count as an empty line. */
        extra(items[i]);
        if (items[i] == 3) {
            return 3;
        } // inline comment

        after_inline(items[i]);
    }
    return 0;
}
"""
        self.check(source, [(6, 9), (16, 9), (21, 9)])

    def test_nested_block_single_trailing_statement_is_allowed(self):
        source = """char *
f(char *p, char *end) {
    int32 search_len;

    if (end) {
        if (p >= end) {
            return NULL;
        }
        search_len = end - p;
    } else {
        search_len = strlen32(p);
    }
    if (search_len > 0) {
        if (p == NULL) {
            return NULL;
        }
        search_len -= 1;
        use(search_len);
    }
    return p;
}

void
top_level_single_trailing_still_flagged(int32 x) {
    if (x < 0) {
        return;
    }
    use(x);
}
"""
        self.check(source, [(16, 9), (27, 5)])

    def test_preprocessor_branches_generated_headers_and_exemptions(self):
        source = """int32
f(int32 x) {
#if defined(OPT)
    if (x < 0) {
        return -1;
    }
    do_opt(x);
#endif
    if (x == 0) {
        return 0;
    }
#if defined(EXTRA)
    do_extra(x);
#endif
    return x;
}
"""
        self.check(source, [(6, 5)])
        self.check(source, [],
                   config="allow-rule FMT-EARLY-RETURN-NEWLINE .*\n")
        self.check(source, [], name="generated.meta.h")


if __name__ == "__main__":
    unittest.main()
