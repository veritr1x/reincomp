import struct
import unittest
from pathlib import Path
from unittest.mock import patch

import hook_check as hooks


def elf(*words, flags=5):
    image = bytearray(128 + 4*len(words))
    image[:6] = b"\x7fELF\x02\x01"
    struct.pack_into("<H", image, 18, 183)
    struct.pack_into("<Q", image, 32, 64)
    struct.pack_into("<HH", image, 54, 56, 1)
    struct.pack_into("<IIQQQQ", image, 64, 1, flags, 128, 0x3000000, 0, 4*len(words))
    struct.pack_into(f"<{len(words)}I", image, 128, *words)
    return image


class HookCheck(unittest.TestCase):
    def test_tail_branches(self):
        base = 0x83000000
        entries = [base, base+16]
        # Forward B, local loop, BL, BR, negative B and a non-hook destination.
        words = (0x14000004, 0x17ffffff, 0x94000002, 0xd61f0000, 0x17fffffc, 0x14000001)
        def scan(image):
            return list(hooks.incoming(image, 0x80000000, entries, set(entries)))
        self.assertEqual(scan(elf(*words)), [(base, base+16), (base+16, base)])
        self.assertEqual(scan(elf(*words, flags=4)), [])
        with self.assertRaises(ValueError):
            scan(elf(*words)[:-1])

    def test_new_caller_of_known_hook(self):
        with patch.object(hooks, "desktop_hooks", return_value={0x83000010}), \
             patch.object(hooks.json, "loads", return_value={"global": {"83000010": "83000000"}}):
            hooks.check(elf(0x14000004), "global")
            with self.assertRaisesRegex(ValueError, "83000004->83000010") as error:
                hooks.check(elf(0x14000004, 0x14000003), "global")
            self.assertNotIn("83000000->", str(error.exception))

    def test_registrations(self):
        text = """
        auto entry = GAME_PC(83000000);
        AddGuestDirectEntry(example::entry, handler);
        AddGuestProbe(GAME_PC(83000004), probe);
        AddGuestOverride(0x83000008ULL, other);
        {GAME_PC(8300000c),"test",nullptr,handler},
        """
        self.assertEqual(hooks.registrations({Path("real-time-battle.h"): text}),
                         set(range(0x83000000, 0x83000010, 4)))
        with self.assertRaises(ValueError):
            hooks.registrations({Path("new.cpp"): "AddGuestProbe(another.address, probe);"})

    def test_regional_hooks(self):
        self.assertTrue({0x82d62510, 0x8386ea64, 0x825aad50} <= hooks.desktop_hooks("global"))
        self.assertIn(0x837e801c, hooks.desktop_hooks("jp"))


if __name__ == "__main__":
    unittest.main()
