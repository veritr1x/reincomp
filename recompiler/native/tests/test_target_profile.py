"""Thresholds and address filtering for recorded Windows indirect edges."""
import importlib.util
from pathlib import Path
import struct
import tempfile
import unittest


spec = importlib.util.spec_from_file_location("target_profile", Path(__file__).resolve().parents[1] / "target-profile.py")
profile = importlib.util.module_from_spec(spec)
spec.loader.exec_module(profile)


class TargetProfile(unittest.TestCase):
    def test_dominant_entry_across_runs(self):
        with tempfile.TemporaryDirectory() as tmp:
            def run(name, rows):
                file = Path(tmp) / name
                with file.open('wb') as f:
                    for caller, index, pc, hits in rows:
                        f.write(struct.pack('<QII', (caller << 32) | index, pc, hits))
                    f.truncate(16 * (1 << 19))
                return file

            entries = {0x70001000, 0x80001000, 0x80002000}
            a, b, c = sorted(entries)
            first = run('first', [(a, 2, b, 900), (a, 2, c, 200), (a, 1, c, 999),
                                  (b, 0, c, 1700), (b, 0, a, 300), (c, 0, 17, 2000),
                                  (17, 1, c, 2000), (a, 0, b, 1000)])
            second = run('second', [(a, 2, b, 900), (b, 2, c, 1700), (b, 2, 17, 300)])
            # At exactly 90% and 1000 hits the hint is accepted. Unknown
            # addresses count against dominance but cannot be promoted.
            for order in ([first, second], [second, first]):
                self.assertEqual(profile.predictions(order, entries), [[a, 0, b], [a, 2, b]])

    def test_truncation(self):
        with tempfile.TemporaryDirectory() as tmp:
            file = Path(tmp) / 'broken'
            file.write_bytes(bytes(16))
            with self.assertRaisesRegex(ValueError, 'histogram size'):
                profile.predictions([file], set())


if __name__ == '__main__':
    unittest.main()
