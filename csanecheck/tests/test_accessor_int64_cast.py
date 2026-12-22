#!/usr/bin/env python3
"""Prohibit (int64) casts inside 2D/3D array accessor macros and helpers."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(
    r":(\d+):(\d+): error\[STYLE-ARRAY-ACCESSOR-INT64-CAST\]: (.*)"
)
MESSAGE = ("do not cast arguments to int64 inside 2D/3D array accessor; "
           "cast inside the macro instead")


class AccessorInt64CastTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, config="", name="accessor_cast.c"):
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

    def test_cy_matrix_at_and_3d_accessor_macros(self):
        source = """#define CY_MATRIX_AT(M, R, STRIDE, C) ((M)[(int64)(R)*(STRIDE) + (C)])
#define TENSOR_3D_AT(T, Z, Y, X, NY, NX) \\
    ((T)[((int64)(Z)*(NY) + (Y))*(NX) + (X)])
f64
f(f64 *mat, f64 *tensor, int32 r, int32 cols, int32 c, int32 z, int32 ny) {
    f64 a = CY_MATRIX_AT(mat, (int64)r, cols, c);
    f64 b = CY_MATRIX_AT(mat, r, (int64)cols, (int64)c);
    f64 d = CY_MATRIX_AT(mat, (int64)(r + 1), cols, ((int64)c));
    f64 e = CY_MATRIX_AT(mat, (int64)r + 1, cols, c + (int64)1);
    f64 g = TENSOR_3D_AT(tensor, (int64)z, r, c, ny, cols);
    f64 ok = CY_MATRIX_AT(mat, r, cols, c);
    return a + b + d + e + g + ok;
}
"""
        self.check(source, [
            (6, 31),
            (7, 34),
            (7, 47),
            (8, 31),
            (8, 54),
            (9, 31),
            (9, 55),
            (10, 34),
        ])

    def test_other_2d_3d_helpers_local_macros_and_policy_accessors(self):
        source = """#define CUSTOM_CELL(A, R, N, C) ((A)[(int64)(R)*(N) + (C)])
f64
f(f64 *buf, int32 r, int32 cols, int32 c) {
    f64 a = CUSTOM_CELL(buf, (int64)r, cols, c);
    f64 b = CY_COLUMN_MAJOR_AT(buf, (int64)r, cols, c);
    f64 d = FILTER_AT(buf, (int64)r, c);
    f64 e = matrix_at(buf, (int64)r, cols, c);
    f64 g = grid_3d_at(buf, (int64)r, cols, c);
    f64 h = POLICY_CELL(buf, (int64)r, cols, c);
    return a + b + d + e + g + h;
}
"""
        self.check(source, [
            (4, 30),
            (5, 37),
            (6, 28),
            (7, 28),
            (8, 29),
        ])
        self.check(
            source,
            [
                (4, 30),
                (5, 37),
                (6, 28),
                (7, 28),
                (8, 29),
                (9, 30),
            ],
            config="allow-macro-rule STYLE-MANUAL-2D-INDEX .* ^POLICY_CELL$\n",
        )

    def test_non_accessors_nested_calls_and_non_int64_casts_are_allowed(self):
        source = """f64
f(void *raw, int32 *indices, int32 r, int32 cols, int32 c) {
    f64 a = CY_MATRIX_AT((f64 *)raw, r, cols, c);
    f64 b = CY_MATRIX_AT((int64 *)raw, r, cols, c);
    f64 d = CY_MATRIX_AT(raw, (int32)r, cols, c);
    f64 e = CY_MATRIX_AT(raw, helper((int64)r), cols, c);
    f64 g = CY_MATRIX_AT(raw, indices[(int64)r], cols, c);
    f64 h = CY_MATRIX_AT(raw, (int64)helper(r), cols, c);
    f64 k = other_function(raw, (int64)r, cols, c);
    f64 m = STR_AT(raw, (int64)r);
    return a + b + d + e + g + h + k + m;
}
"""
        self.check(source, [(8, 31)])

    def test_macro_body_conditional_branches_exemptions_and_generated(self):
        source = """#define WRAP_BAD(M, R, N, C) CY_MATRIX_AT(M, (int64)(R), N, C)
f64
f(f64 *mat, int32 r, int32 cols, int32 c) {
#if defined(OPT)
    return CY_MATRIX_AT(mat, (int64)r, cols, c);
#else
    return CY_MATRIX_AT(mat, r, cols, c);
#endif
}
"""
        self.check(source, [(1, 46), (5, 30)])
        self.check(source, [],
                   config="allow-rule STYLE-ARRAY-ACCESSOR-INT64-CAST .*\n")
        self.check(source, [], name="generated.meta.h")


if __name__ == "__main__":
    unittest.main()
