from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from script_lookup_stats import summarize


class ScriptLookupStats(unittest.TestCase):
    def test_phases_and_frame_buckets(self):
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            (folder / "run.json").write_text(
                '{"launch":1,"start_quest":10,"start_wave":20,"finish_wave":30,"result_done":40}')
            (folder / "frame-cpu.tsv").write_text(
                "".join(f"{n} {10*n} 0 0 0 0 0 0\n" for n in range(1, 5)))
            trace = folder / "script-lookup.tsv"
            trace.write_text("# cache=1 start_ms elapsed_ms hit found\n"
                             "5 1 0 1\n10 2 0 1\n11 1 1 1\n20 0.5 1 1\n30 1 0 0\n40 4 0 1\n41 0.")
            total, load, wave = summarize(folder)
            self.assertEqual((total["calls"], total["hits"], total["found"]), (5, 2, 4))
            self.assertEqual((total["lookup_ms"], total["busiest_frame_ms"]), (5.5, 3))
            self.assertEqual((load["calls"], load["lookup_ms"]), (2, 3))
            self.assertEqual((wave["calls"], wave["lookup_ms"]), (1, 0.5))
            trace.write_text("# cache=0 start_ms elapsed_ms hit found\n5 1 0 1\n")
            with self.assertRaisesRegex(ValueError, "ends before"):
                list(summarize(folder))


if __name__ == "__main__":
    unittest.main()
