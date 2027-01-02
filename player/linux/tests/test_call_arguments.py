"""The Linux player can pass what the headers it shares with Windows pass to the game.

Real-time battles land an enemy's delayed hit with a game function of seven
arguments. The Linux host took six and stopped the game at that hit.
"""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[3]
CALL = re.compile(r"\bRun\(\s*GAME_PC\((\w+)\)\s*,\s*\{([^{}]*)\}")


def arguments(text):
    """How many values a braced list holds, without the commas inside calls."""
    depth, count = 0, 1
    for c in text:
        depth += (c in "([") - (c in ")]")
        count += c == "," and not depth
    return count if text.strip() else 0


class CallArgumentsTest(unittest.TestCase):
    def test_counts(self):
        self.assertEqual([arguments(s) for s in ("", "a", "map,hit.to,0", "f(a,b),addr_t(c),d[i]")], [0, 1, 3, 3])

    def test_shared_calls_fit(self):
        host = (ROOT / "player/linux/game_assembly.cpp").read_text(encoding="utf-8")
        body = host[host.index("uint64_t runCallback("):]
        room = int(re.search(r"std::array<uint64_t,(\d+)> x\{\}", body)[1])
        calls = [(arguments(m[2]), path.name, m[1]) for path in sorted((ROOT / "player/native").glob("*.h"))
                 for m in CALL.finditer(path.read_text(encoding="utf-8"))]
        self.assertIn((7, "real-time-battle.h", "832478e4"), calls)
        self.assertEqual([c for c in calls if c[0] > room], [])


if __name__ == "__main__":
    unittest.main()
