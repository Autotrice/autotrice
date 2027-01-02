"""Tests for scripts/movecard_group_codemod.py: run `python -m unittest tests/scripts/test_movecard_group_codemod.py`."""

import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "scripts"))
import movecard_group_codemod as codemod  # noqa: E402


def report_kinds(source):
    return [why for _, why, _ in codemod.report(source)]


class TestReport(unittest.TestCase):
    def test_plain_types_and_forward_declarations(self):
        self.assertEqual(report_kinds("struct S;\n"), [])
        self.assertEqual(report_kinds("struct S { int x; };\n"), ["type"])
        self.assertEqual(report_kinds("namespace {\nstruct S { int x; };\n}\n"), [])
        self.assertEqual(report_kinds("enum class Does { Nothing, Acts, };\n"), ["type"])
        self.assertEqual(report_kinds("namespace {\nenum class Does { Nothing, Acts, };\n}\n"), [])
        self.assertEqual(report_kinds("struct S final { int x; };\n"), ["type"])
        self.assertEqual(report_kinds("namespace {\nstruct S final { int x; };\n}\n"), [])
        self.assertEqual(report_kinds("struct S final : Base { int x; };\n"), ["type"])
        self.assertEqual(report_kinds("namespace {\nstruct S final : Base { int x; };\n}\n"), [])

    def test_trailing_instance_after_type_body(self):
        plain = "struct FizzLog { int checks = 0; } fizzLog;\n"
        self.assertEqual(report_kinds(plain), ["type"])
        self.assertEqual(report_kinds(f"namespace {{\n{plain}}}\n"), [])

        for decl in (
            "struct S { int x; } g = RegisterFoo();\n",
            "struct S { int x; } g = []() { return S{1}; }();\n",
            "struct S { int x; } g{[]() { return 1; }()};\n",
            "struct S final : Base {} g = RegisterFoo();\n",
            "struct S { int x; } g = { RegisterFoo() };\n",
        ):
            with self.subTest(decl=decl):
                self.assertEqual(report_kinds(decl), ["static registration"])
                self.assertEqual(report_kinds(f"namespace {{\n{decl}}}\n"), ["static registration"])

    def test_elaborated_type_variables(self):
        self.assertEqual(report_kinds("struct S g;\n"), ["variable"])
        self.assertEqual(report_kinds("namespace {\nstruct S g;\n}\n"), [])
        self.assertEqual(report_kinds("enum class E e;\n"), ["variable"])
        self.assertEqual(report_kinds("namespace {\nenum class E e;\n}\n"), [])
        self.assertEqual(report_kinds("struct S g = { 1 };\n"), ["variable"])
        self.assertEqual(report_kinds("namespace {\nstruct S g = { 1 };\n}\n"), [])

        for decl in (
            "struct S g{RegisterFoo()};\n",
            "enum class E e{RegisterFoo()};\n",
            "struct S g{[]() { return 1; }()};\n",
            "struct S *g{RegisterFoo()};\n",
            "struct S g = { RegisterFoo() };\n",
            "struct S g = RegisterFoo();\n",
            "int x{[]() { return 1; }()};\n",
        ):
            with self.subTest(decl=decl):
                self.assertEqual(report_kinds(decl), ["static registration"])
                self.assertEqual(report_kinds(f"namespace {{\n{decl}}}\n"), ["static registration"])

    def test_function_returning_elaborated_type(self):
        src = "struct S *makeFoo() { return nullptr; }\n"
        self.assertEqual(report_kinds(src), ["function"])
        self.assertEqual(report_kinds(f"namespace {{\n{src}}}\n"), [])


if __name__ == "__main__":
    unittest.main()
