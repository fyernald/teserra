from __future__ import annotations

import unittest

from script_test_support import TreeTestCase

from run_perf_baseline import Row, find_program, markdown, parse_perf_line, row_of, select

LINE = ('PERF {"scene":"sprites","count":10000,"warmup":120,"frames":600,"drawn":9800,"avg_ms":2.5000,'
        '"p50_ms":2.4000,"p99_ms":4.1000,"max_ms":6.0000}')


class ParsePerfLineTest(unittest.TestCase):
    def test_takes_the_perf_line_out_of_other_output(self):
        data = parse_perf_line("log line\n" + LINE + "\n")
        self.assertEqual(data["scene"], "sprites")
        self.assertEqual(data["count"], 10000)
        self.assertEqual(data["avg_ms"], 2.5)

    def test_takes_the_last_one(self):
        other = LINE.replace("sprites", "bodies")
        self.assertEqual(parse_perf_line(LINE + "\n" + other + "\n")["scene"], "bodies")

    def test_no_line_gives_none(self):
        self.assertIsNone(parse_perf_line("nothing here\nPERF not json\n"))


class RowTest(unittest.TestCase):
    def test_row_of_reads_the_numbers(self):
        row = row_of("sprites", 10000, parse_perf_line(LINE))
        self.assertEqual(row.drawn, 9800)
        self.assertEqual(row.frames, 600)
        self.assertAlmostEqual(row.fps, 400.0)
        self.assertAlmostEqual(row.p99, 4.1)

    def test_fps_of_a_row_without_frames_is_zero(self):
        self.assertEqual(Row("idle", 0).fps, 0.0)


class MarkdownTest(unittest.TestCase):
    INFO = {"CPU": "A | B", "Build type": "Release"}

    def test_a_row_per_scene_with_its_numbers(self):
        rows = [row_of("sprites", 10000, parse_perf_line(LINE)), Row("bodies", 5000, error="timed out after 5 s")]
        text = markdown(self.INFO, rows, 600)
        self.assertIn("| CPU | A \\| B |", text)
        self.assertIn("| sprites | 10,000 | 9,800 | **2.50** | 2.40 | 4.10 | 6.00 | 400 |", text)
        self.assertIn("| bodies | 5,000 | | **Failed:** timed out after 5 s |", text)
        self.assertNotIn("Not a timing build", text)

    def test_a_debug_build_is_flagged(self):
        text = markdown({"Build type": "Debug"}, [], 600)
        self.assertIn("**Not a timing build:** `Debug`", text)


class SelectTest(unittest.TestCase):
    def test_only_keeps_the_named_scenes(self):
        scenes = [("idle", 0), ("sprites", 1000), ("sprites", 10000), ("bodies", 1000)]
        self.assertEqual(select(scenes, ["sprites"]), [("sprites", 1000), ("sprites", 10000)])
        self.assertEqual(select(scenes, []), scenes)
        self.assertEqual(select(scenes, ["nothing"]), [])


class FindProgramTest(TreeTestCase):
    def test_finds_the_program_in_the_examples_folder(self):
        import os
        name = "teserra_perf_baseline" + (".exe" if os.name == "nt" else "")
        self.write(f"examples/perf_baseline/{name}", "binary")
        self.assertEqual(find_program(self.root), self.root / "examples" / "perf_baseline" / name)

    def test_none_without_a_build(self):
        self.assertIsNone(find_program(self.root))


if __name__ == "__main__":
    unittest.main()
