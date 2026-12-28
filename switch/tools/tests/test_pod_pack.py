"""Exercise the same resource paths as the ROM application packer."""

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from pods.pack import package_app


class PackageTests(unittest.TestCase):
    def test_archive_files_and_original_pages(self):
        resources = {
            "variation_schedule.csv": b"day,quest\n",
            "record_exchanges.csv": b"id,title\n",
            "campaign_art/limited_30.webp": b"RIFF",
            "archive/static/quest_art/home_banners.json": b"{}",
            "archive/static/quest_art/home_countdown_pack.png": b"PNG",
            "archive/templates/_schedule_entries.html": b"{{ title }}",
            "lunar_base/web/static/js/display.js": b"// script",
            "lunar_base/web/static/fonts/body.woff2": b"wOF2",
        }
        with tempfile.TemporaryDirectory() as directory:
            app = Path(directory) / "input"
            rom = Path(directory) / "rom"
            for name, data in {
                **resources,
                "archive/index.py": b"VERSION = 1",
                "tests/sample.csv": b"ignored",
                "archive.db": b"ignored",
            }.items():
                path = app / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(data)
            modules = {}
            package_app(app, rom, modules.__setitem__)
            self.assertEqual(modules, {"archive/index.py": b"VERSION = 1"})
            tree = rom / "app"
            files = {p.relative_to(tree).as_posix(): p.read_bytes() for p in tree.rglob("*") if p.is_file()}
            self.assertEqual(files, resources)
