from __future__ import annotations

import unittest
from pathlib import Path

from script_test_support import TreeTestCase

from run_benchmarks import (
    Result,
    Run,
    cmake_cache,
    compiler_of,
    find_programs,
    format_duration,
    markdown,
    parse_results,
    select,
)

REPORT = """\
<?xml version="1.0" encoding="UTF-8"?>
<Catch2TestRun name="teserra_core_bench" rng-seed="1" xml-format-version="3" catch2-version="3.8.0">
  <TestCase name="LinearArena: grid" tags="[!benchmark][arena]" filename="a.cpp" line="10">
    <BenchmarkResults name="fresh vectors" samples="50" resamples="100000" iterations="3" clockResolution="25" estimatedDuration="1">
      <!-- All values in nano seconds -->
      <mean value="252000" lowerBound="250000" upperBound="255000" ci="0.95"/>
      <standardDeviation value="1500" lowerBound="1000" upperBound="2000" ci="0.95"/>
      <outliers variance="0.1" lowMild="0" lowSevere="0" highMild="1" highSevere="0"/>
    </BenchmarkResults>
    <OverallResult success="true"/>
  </TestCase>
  <TestCase name="Jobs | scaling" tags="[!benchmark][jobs]" filename="b.cpp" line="20">
    <Section name="4 workers" filename="b.cpp" line="22">
      <BenchmarkResults name="parallelFor" samples="50" resamples="100000" iterations="1" clockResolution="25" estimatedDuration="1">
        <mean value="11300000" lowerBound="11000000" upperBound="11600000" ci="0.95"/>
        <standardDeviation value="90000" lowerBound="1" upperBound="2" ci="0.95"/>
      </BenchmarkResults>
    </Section>
  </TestCase>
</Catch2TestRun>
"""

INFO = {"CPU": "Test CPU, 16 hardware threads", "Build type": "Release"}


class FormatDurationTest(unittest.TestCase):
    def test_picks_the_unit_that_keeps_the_number_below_a_thousand(self) -> None:
        self.assertEqual(format_duration(850), "850 ns")
        self.assertEqual(format_duration(10_200), "10.2 µs")
        self.assertEqual(format_duration(252_000), "252 µs")
        self.assertEqual(format_duration(1_530_000), "1.53 ms")
        self.assertEqual(format_duration(2_500_000_000), "2.50 s")


class ParseResultsTest(unittest.TestCase):
    def test_reads_every_benchmark_with_its_test_case_also_inside_sections(self) -> None:
        results = parse_results(REPORT)

        self.assertEqual([(r.test_case, r.name) for r in results],
                         [("LinearArena: grid", "fresh vectors"), ("Jobs | scaling", "parallelFor")])
        self.assertEqual(results[0].mean, 252000.0)
        self.assertEqual((results[0].low, results[0].high, results[0].deviation), (250000.0, 255000.0, 1500.0))

    def test_text_before_the_report_is_ignored(self) -> None:
        self.assertEqual(len(parse_results("warning: something\n" + REPORT)), 2)

    def test_output_without_a_report_is_an_error(self) -> None:
        with self.assertRaises(ValueError):
            parse_results("Segmentation fault")


class MarkdownTest(unittest.TestCase):
    def test_machine_table_then_a_table_per_program_with_pipes_escaped(self) -> None:
        run = Run("teserra_core_bench", parse_results(REPORT))

        text = markdown(INFO, [run])

        self.assertIn("| CPU | Test CPU, 16 hardware threads |", text)
        self.assertIn("## teserra_core_bench", text)
        self.assertIn("| LinearArena: grid | fresh vectors | **252 µs** | 250 µs | 255 µs | 1.5 µs |"
                      .replace("1.5 µs", "1.50 µs"), text)
        self.assertIn("| Jobs \\| scaling | parallelFor | **11.3 ms** |", text)
        self.assertNotIn("Not a timing build", text)

    def test_a_failed_program_is_listed_and_a_debug_build_is_warned_about(self) -> None:
        text = markdown({"Build type": "Debug"}, [Run("teserra_renderer_bench", error="exit code 3")])

        self.assertIn("**Failed:** exit code 3", text)
        self.assertIn("Not a timing build:** `Debug`", text)

    def test_results_of_a_program_that_exited_non_zero_are_kept(self) -> None:
        run = Run("p", [Result("t", "b", 1000.0, 900.0, 1100.0, 10.0)], error="exit code 1")

        text = markdown(INFO, [run])

        self.assertIn("**Failed:** exit code 1", text)
        self.assertIn("| t | b | **1.00 µs** |", text)


class BuildDirectoryTest(TreeTestCase):
    def test_finds_the_benchmark_programs_by_name_also_in_a_config_folder(self) -> None:
        suffix = ".exe" if __import__("os").name == "nt" else ""
        for path in (f"benchmarks/teserra_core_bench{suffix}", f"benchmarks/Release/teserra_ecs_bench{suffix}",
                     f"benchmarks/teserra_core_bench{suffix}.pdb", "benchmarks/other_tool"):
            self.write(path, "x")

        names = [p.name for p in find_programs(self.root)]

        self.assertEqual(names, [f"teserra_core_bench{suffix}", f"teserra_ecs_bench{suffix}"])

    def test_reads_the_build_type_and_compiler_from_the_cmake_files(self) -> None:
        self.write("CMakeCache.txt", """
            // comment
            CMAKE_BUILD_TYPE:STRING=Release
            CMAKE_CXX_COMPILER:FILEPATH=C:/VS/bin/cl.exe
        """)
        self.write("CMakeFiles/4.0.1/CMakeCXXCompiler.cmake", """
            set(CMAKE_CXX_COMPILER_ID "MSVC")
            set(CMAKE_CXX_COMPILER_VERSION "19.51.36231.0")
        """)

        cache = cmake_cache(self.root)

        self.assertEqual(cache["CMAKE_BUILD_TYPE"], "Release")
        self.assertEqual(compiler_of(self.root, cache), "MSVC 19.51.36231.0")

    def test_without_cmake_files_the_compiler_is_unknown(self) -> None:
        self.assertEqual(compiler_of(self.root, cmake_cache(self.root)), "unknown")


class SelectTest(unittest.TestCase):
    def test_only_and_skip_match_on_part_of_the_name(self) -> None:
        programs = [Path("teserra_core_bench"), Path("teserra_ecs_bench"), Path("teserra_renderer_bench")]

        self.assertEqual(select(programs, [], []), programs)
        self.assertEqual(select(programs, ["core", "ecs"], []), programs[:2])
        self.assertEqual(select(programs, [], ["renderer"]), programs[:2])


if __name__ == "__main__":
    unittest.main()
