"""The layout of the launcher's version information (brand-player.py)."""
import importlib.util
from pathlib import Path
import struct
import unittest

SOURCE = Path(__file__).resolve().parents[1] / "brand-player.py"


def load():
    try:
        spec = importlib.util.spec_from_file_location("brand_player", SOURCE)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module
    except (ImportError, ValueError) as error:  # ctypes.wintypes off Windows
        raise unittest.SkipTest(str(error))


def blocks(data, start, end):
    """Each block between start and end as (key, value length, is text, value offset, end)."""
    while start < end:
        size, length, text = struct.unpack_from("<3H", data, start)
        at = start + 6
        while data[at:at + 2] != b"\0\0":
            at += 2
        key = data[start + 6:at].decode("utf-16-le")
        value = (at + 2 + 3) & ~3
        yield key, length, bool(text), value, start + size
        start = (start + size + 3) & ~3


class VersionResource(unittest.TestCase):
    def test_layout(self):
        data = load().version_resource("0.6.6")
        (root,) = blocks(data, 0, len(data))
        key, length, text, value, end = root
        self.assertEqual((key, length, text), ("VS_VERSION_INFO", 52, False))
        self.assertLessEqual(end, len(data))
        fixed = struct.unpack_from("<13I", data, value)
        self.assertEqual(fixed[0], 0xFEEF04BD)
        self.assertEqual(fixed[2:4], (0 << 16 | 6, 6 << 16 | 0))
        children = {child[0]: child for child in blocks(data, value + 52, end)}
        self.assertEqual(set(children), {"StringFileInfo", "VarFileInfo"})
        _, _, _, first, last = children["StringFileInfo"]
        ((table, _, _, strings, table_end),) = blocks(data, first, last)
        self.assertEqual(table, "040904B0")
        found = {}
        for name, count, is_text, at, _ in blocks(data, strings, table_end):
            self.assertTrue(is_text)
            found[name] = data[at:at + count * 2].decode("utf-16-le").rstrip("\0")
        self.assertEqual(found["ProductName"], "re[in]comp")
        self.assertEqual(found["FileVersion"], "0.6.6.0")
        self.assertEqual(found["ProductVersion"], "0.6.6")
        self.assertEqual(found["OriginalFilename"], "reincomp.exe")

    def test_rejects_a_version_that_does_not_fit(self):
        with self.assertRaises(ValueError):
            load().version_resource("0.70000.1")


if __name__ == "__main__":
    unittest.main()
