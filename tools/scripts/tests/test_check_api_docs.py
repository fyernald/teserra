from __future__ import annotations

import unittest

from script_test_support import TreeTestCase

import check_api_docs


class CheckApiDocsTest(TreeTestCase):
    def test_undocumented_symbols_are_read_from_the_warnings_without_line_numbers(self) -> None:
        log = (
            f"{self.root}/engine/core/include/teserra/core/math.hpp:42: warning: Member r (variable) of struct "
            "teserra::Color is not documented.\n"
            "engine/core/include/teserra/core/log.hpp:7: warning: Member TESERRA_LOG_INFO(category,...) (macro "
            "definition) of file log.hpp is not documented.\n"
            f"{self.root}/engine/core/include/teserra/core/math.hpp:9: warning: unable to resolve reference\n"
            "Generating docs...\n"
        )
        self.assertEqual(check_api_docs.undocumented(log, self.root), [
            "engine/core/include/teserra/core/log.hpp: Member TESERRA_LOG_INFO(category,...) (macro definition) of "
            "file log.hpp is not documented.",
            "engine/core/include/teserra/core/math.hpp: Member r (variable) of struct teserra::Color is not "
            "documented.",
        ])

    def test_registration_macros_used_at_file_scope_are_not_symbols(self) -> None:
        log = (
            "a.hpp:30: warning: Member TESERRA_COMPONENT(teserra::scene::UiButton, \"UiButton\") (function) of file "
            "a.hpp is not documented.\n"
            "a.hpp:31: warning: Member TESERRA_FIELDS(teserra::scene::UiButton, disabled) (function) of file a.hpp is "
            "not documented.\n"
            "a.hpp:40: warning: Member nextCodePoint(std::string_view text, usize index) noexcept (function) of "
            "namespace teserra::scene is not documented.\n"
            "a.hpp:50: warning: Member TESERRA_LOG_INFO(category,...) (macro definition) of file a.hpp is not "
            "documented.\n"
        )
        self.assertEqual(check_api_docs.undocumented(log, self.root), [
            "a.hpp: Member TESERRA_LOG_INFO(category,...) (macro definition) of file a.hpp is not documented.",
            "a.hpp: Member nextCodePoint(std::string_view text, usize index) noexcept (function) of namespace "
            "teserra::scene is not documented.",
        ])

    def test_a_new_symbol_is_reported_and_a_documented_one_is_noted(self) -> None:
        listed = ["a.hpp: Member x is not documented.", "a.hpp: Member y is not documented."]
        found = ["a.hpp: Member y is not documented.", "b.hpp: Member z is not documented."]
        self.assertEqual(check_api_docs.compare(found, listed),
                         (["b.hpp: Member z is not documented."], ["a.hpp: Member x is not documented."]))

    def test_repeated_warnings_are_counted(self) -> None:
        # Doxygen warns once per declaration, so a second overload with the same text is a new symbol.
        entry = "a.hpp: Member f() (function) of class A is not documented."
        self.assertEqual(check_api_docs.compare([entry, entry], [entry]), ([entry], []))
        self.assertEqual(check_api_docs.compare([entry], [entry, entry]), ([], [entry]))

    def test_the_list_keeps_its_entries_and_skips_its_comments(self) -> None:
        path = self.root / "undocumented.txt"
        check_api_docs.write_list(path, ["b.hpp: Member z is not documented.", "a.hpp: Member x is not documented."])
        self.assertTrue(path.read_text(encoding="utf-8").startswith("# Public symbols without documentation"))
        self.assertEqual(check_api_docs.read_list(path),
                         ["a.hpp: Member x is not documented.", "b.hpp: Member z is not documented."])
        self.assertEqual(check_api_docs.read_list(self.root / "missing.txt"), [])

    def test_the_filter_documents_the_header_and_escapes_markdown_anchors(self) -> None:
        self.assertEqual(check_api_docs.filter_header("// See [renderer](renderer.md#lights).\n"),
                         "/// \\file\n// See [renderer](renderer.md\\#lights).\n")


if __name__ == "__main__":
    unittest.main()
