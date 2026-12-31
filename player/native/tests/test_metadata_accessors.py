"""Both desktop builds resolve simple IL2CPP getters from executable ELF segments."""
from pathlib import Path
import struct
import sys
import tempfile
import unittest

PLAYER = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(PLAYER / 'native'))
sys.path.insert(0, str(PLAYER / 'linux'))
from metadata_accessors import accessors, lower
from build_game_assembly import metadata_getters


class MetadataAccessors(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.library = Path(temp.name) / 'example.so'
        elf = bytearray(0x300)
        elf[:6] = b'\x7fELF\x02\x01'
        struct.pack_into('<H', elf, 18, 183)
        struct.pack_into('<Q', elf, 32, 64)
        struct.pack_into('<HH', elf, 54, 56, 2)
        for i, flags in enumerate((5, 4)):
            struct.pack_into('<IIQQQQ', elf, 64 + 56*i, 1, flags, 0x100*(1+i), 0x1000*(1+i), 0, 0x100)
        ret = 0xd65f03c0
        for i, (op, imm) in enumerate(((0x39400000, 74), (0x79400000, 7), (0xb9400000, 6),
                                       (0xf9400000, 0), (0x91000000, 20))):
            struct.pack_into('<II', elf, 0x100 + 8*i, op | imm << 10, ret)
        struct.pack_into('<II', elf, 0x128, 0x17fffffe, 0)  # B back to ADD
        struct.pack_into('<II', elf, 0x130, 0x14000000, ret)  # cycle
        struct.pack_into('<II', elf, 0x138, 0xf9400020, ret)  # wrong base
        struct.pack_into('<II', elf, 0x140, 0xf9400000, 0xaa0103e0)  # more work
        struct.pack_into('<II', elf, 0x200, 0xf9400000, ret)  # data
        self.library.write_bytes(elf)

    def test_exact_patterns_and_bounds(self):
        addresses = [*range(0x1000, 0x1048, 8), 0x10fc, 0x2000, 0x3000]
        self.assertEqual(accessors(self.library, {x: x for x in addresses}), {
            0x1000: (1, 74), 0x1008: (2, 14), 0x1010: (4, 24), 0x1018: (8, 0),
            0x1020: (0, 20), 0x1028: (0, 20),
        })

    def test_linux_aliases_and_windows_inventory(self):
        exports = {'a': 0x1010, 'alias': 0x1010, 'b': 0x1028, 'complex': 0x1040}
        self.assertEqual(metadata_getters(self.library, exports, exports),
                         'GETTER(0x80001010, 4, 24, 0)\nGETTER(0x80001028, 0, 20, 1)\n')
        inventory = self.library.with_suffix('.csv')
        inventory.write_text('translated_entry,windows_player_name,arm_export_rva\n'
                             'True,il2cpp_length,1010\nFalse,il2cpp_other,1018\n')
        self.assertEqual(lower('R1(il2cpp_length,int,P)\nR1(il2cpp_other,int,P)', self.library, inventory),
                         'LEAF(il2cpp_length,int,4,24,0)\nR1(il2cpp_other,int,P)')


if __name__ == '__main__':
    unittest.main()
