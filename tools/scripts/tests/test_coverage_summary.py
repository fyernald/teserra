from __future__ import annotations

import unittest
from pathlib import Path, PurePosixPath

from script_test_support import TreeTestCase

from coverage_summary import markdown, module_of, summarize


def summary(lines: tuple[int, int], functions: tuple[int, int], regions: tuple[int, int]) -> dict:
    return {
        "lines": {"covered": lines[0], "count": lines[1]},
        "functions": {"covered": functions[0], "count": functions[1]},
        "regions": {"covered": regions[0], "count": regions[1]},
    }


class ModuleOfTest(unittest.TestCase):
    def test_engine_modules_and_backends(self) -> None:
        self.assertEqual(module_of(PurePosixPath("engine/core/src/log.cpp")), "core")
        self.assertEqual(module_of(PurePosixPath("engine/ecs/include/teserra/ecs/world.hpp")), "ecs")
        self.assertEqual(module_of(PurePosixPath("engine/rhi/backends/null/src/null_device.cpp")), "rhi_null")
        self.assertEqual(module_of(PurePosixPath("engine/rhi/src/validation.cpp")), "rhi")

    def test_other_files_count_under_their_top_two_directories(self) -> None:
        self.assertEqual(module_of(PurePosixPath("tools/shaderc/src/main.cpp")), "tools/shaderc")


class SummarizeTest(TreeTestCase):
    def test_sums_files_per_module_and_leaves_out_files_outside_the_root(self) -> None:
        root = self.root
        export = {"data": [{"files": [
            {"filename": str(root / "engine/core/src/a.cpp"), "summary": summary((8, 10), (1, 2), (3, 4))},
            {"filename": str(root / "engine/core/src/b.cpp"), "summary": summary((2, 10), (1, 2), (1, 4))},
            {"filename": str(root / "engine/ecs/src/world.cpp"), "summary": summary((0, 0), (0, 0), (0, 0))},
            {"filename": str(Path("/usr/include/c++/vector")), "summary": summary((1, 1), (1, 1), (1, 1))},
        ]}]}

        modules = summarize(export, root)

        self.assertEqual(sorted(modules), ["core", "ecs"])
        self.assertEqual(modules["core"].covered["lines"], 10)
        self.assertEqual(modules["core"].total["lines"], 20)
        self.assertEqual(
            markdown(modules),
            "| Module | Lines | Functions | Regions |\n"
            "|---|---|---|---|\n"
            "| core | 50.0 % | 50.0 % | 50.0 % |\n"
            "| ecs | - | - | - |\n"
            "| **All** | **50.0 %** | **50.0 %** | **50.0 %** |\n",
        )


if __name__ == "__main__":
    unittest.main()
