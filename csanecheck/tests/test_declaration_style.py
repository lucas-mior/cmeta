#!/usr/bin/env python3
"""Step 18: shallow declaration and type-style checks."""

import re
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "bin/csanecheck"
DIAGNOSTIC = re.compile(r"error\[([A-Z][A-Z0-9-]+)\]")
RULES = frozenset({
    "STYLE-DECL-PARAM-NAME",
    "TYPE-CONST-SIGNATURE",
    "TYPE-ENUM-TYPEDEF",
    "TYPE-POINTER-TYPEDEF",
    "TYPE-STDINT-T",
    "TYPE-UNION-TYPEDEF",
})


class DeclarationStyleTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.path = self.root / "style.c"
        self.assertTrue(CHECKER.is_file(), "build csanecheck first")

    def check(self, source, expected, name="style.c", config=None):
        self.path = self.root / name
        self.path.write_text(source, encoding="utf-8")
        command = [str(CHECKER), "--no-project-config"]
        if config is not None:
            command.extend(["--config", str(config)])
        command.extend(["--file", str(self.path)])
        result = subprocess.run(
            command,
            cwd=ROOT, capture_output=True, text=True, check=False,
        )
        found = [rule for rule in DIAGNOSTIC.findall(result.stdout)
                 if rule in RULES]
        self.assertEqual(found, expected, result.stdout + result.stderr)
        return result

    def test_const_is_forbidden_only_in_function_signatures(self):
        self.check("""static const int32 data = 1;
int32 declared(const char *);
int32 defined(int32 *const pointer) {
    int32 value = *(const int32 *)pointer;
    return value;
}
""", ["TYPE-CONST-SIGNATURE", "TYPE-CONST-SIGNATURE"])

    def test_standalone_parameter_names_follow_repeated_types(self):
        result = self.check("""static void function1(char *, int32);
static void function2(char *name, char *other);
static void function3(char *, int32 count, int32 cap);
void unique(char *name, int32 count);
void repeated(char *, int32, char *other);
void repeated_all(int32, int32);
void pointers(char *, char **, char ***);
void repeated_pointer(char *, char **, char *);
void callback(void (*)(int32 named), int32);
void callbacks(void (*first)(int32 a), void (*second)(int32 b));
void unnamed_callbacks(void (*)(int32 a), void (*)(int32 b));
void tags(struct Item *, struct Item *, struct Other *);
void variadic(char *, ...);
void attributed(char *, ...) ATTR_PRINTF(1, 2);
void empty(void);
void bound(int32 count, double [count]);
void definition(char *name, int32 count) {}
typedef void (*Callback)(char *name, int32 count);
struct Callbacks { void (*callback)(char *name, int32 count); };
CY_PUBLIC void exported(char *name, int32);
CY_SHARED int32 shared(int32, int32);
void attributed_named(char *format, ...) ATTR_PRINTF(1, 2);
void lowercase_type(example_t, example_t);
""", ["STYLE-DECL-PARAM-NAME"]*17)
        lines = re.findall(r":(\d+):\d+: error\[STYLE-DECL-PARAM-NAME\]",
                           result.stdout)
        self.assertEqual([int(line) for line in lines],
                         [4, 4, 5, 6, 6, 8, 8, 11, 11, 12, 12,
                          20, 21, 21, 22, 23, 23], result.stdout)

    def test_external_api_const_exception_is_function_scoped(self):
        policy = self.root / "policy.conf"
        policy.write_text(
            "allow-function-rule TYPE-CONST-SIGNATURE "
            r"(^|/)fs_windows[.]c$ ^external_api$" "\n",
            encoding="utf-8",
        )
        self.check("""int32 external_api(const char *path) { return path != 0; }
int32 local(const char *path) { return path != 0; }
""", ["TYPE-CONST-SIGNATURE"], name="fs_windows.c", config=policy)
        self.check("""int32 external_api(const char *path) { return path != 0; }
""", ["TYPE-CONST-SIGNATURE"], name="other.c", config=policy)

    def test_size_types_are_not_checked(self):
        self.check("""void f(void) {
    size_t count;
    ptrdiff_t difference;
    ssize_t signed_size;
    int64 converted = (size_t)count;
}
""", [])

    def test_standard_fixed_width_integer_types(self):
        self.check("""void f(void) {
    int8_t a;
    uint16_t b;
    int32_t c;
    uint64_t d;
    int32 good;
    uint64 also_good;
}
""", ["TYPE-STDINT-T"] * 4)

    def test_legacy_integer_types_are_not_checked(self):
        self.check("""void f(void) {
    short a;
    int b;
    long c;
    long long d;
    signed e;
    unsigned f;
    long double precise;
    unsigned char byte;
}
""", [])

    def test_enum_union_and_pointer_typedef_policy(self):
        self.check("""typedef enum Kind {
    KIND_A = 1,
    KIND_COUNT,
} Kind;
typedef union Value {
    int32 integer;
    double real;
} Value;
typedef int32 *IntPointer;
typedef int32 (*FunctionPointer)(int32);
typedef int32 (*ArrayPointer)[4];
""", ["TYPE-ENUM-TYPEDEF", "TYPE-UNION-TYPEDEF",
       "TYPE-POINTER-TYPEDEF", "TYPE-POINTER-TYPEDEF"])

    def test_external_abi_pointer_typedef_exception_is_alias_scoped(self):
        policy = self.root / "policy.conf"
        policy.write_text(
            "allow-typedef-rule TYPE-POINTER-TYPEDEF "
            r"(^|/)cy_input[.]c$ ^magic_t$" "\n",
            encoding="utf-8",
        )
        source = """#if !defined(CY_HAVE_MAGIC_H)
typedef struct magic_set *magic_t;
typedef struct private_set *private_t;
#endif
"""
        self.check(source, ["TYPE-POINTER-TYPEDEF"],
                   name="cy_input.c", config=policy)
        self.check(source, ["TYPE-POINTER-TYPEDEF"]*2,
                   name="other.c", config=policy)
        self.check(source, ["TYPE-POINTER-TYPEDEF"]*2,
                   name="cy_input.c")

    def test_xenums_template_enum_typedef_exception(self):
        self.check("""typedef enum ENUM_NAME ENUM_PREFIX_;
""", [], name="xenums.c")

    def test_function_type_typedef_with_pointer_return_is_not_pointer_typedef(self):
        self.check("""typedef void *Allocator(int64 size, void *context);
""", [])

    def test_main_uses_externally_imposed_integer_signature(self):
        self.check("""int
main(int argc, char **argv) {
    return argc == 0 || argv == 0;
}
""", [])

    def test_step18_rules_are_valid_policy_exemptions(self):
        self.path.write_text("void f(void) {\n    int value;\n}\n",
                             encoding="utf-8")
        policy = self.root / "policy.conf"
        policy.write_text("".join(
            f"allow-rule {rule} .*style\\.c$\n"
            for rule in sorted(RULES)
        ), encoding="utf-8")
        result = subprocess.run(
            [str(CHECKER), "--no-project-config", "--config", str(policy),
             "--file", str(self.path)],
            cwd=ROOT, capture_output=True, text=True, check=False,
        )
        self.assertEqual(result.returncode, 0,
                         result.stdout + result.stderr)
        self.assertNotIn("invalid csanecheck policy directive", result.stderr)
        found = [rule for rule in DIAGNOSTIC.findall(result.stdout)
                 if rule in RULES]
        self.assertEqual(found, [], result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
