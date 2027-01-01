"""Exercise the same resource paths as the ROM application packer."""

import asyncio
import hashlib
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import AsyncMock, Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from pods.pack import notice_pin, package_app
from pods.read_ahead import wait_for_services, warm_archive


class PackageTests(unittest.TestCase):
    def test_template_only_pins_the_matching_notice_pack(self):
        with tempfile.TemporaryDirectory() as directory:
            archive = Path(directory) / "notices.zip"
            data = b"prepared archive"
            archive.write_bytes(data)
            digest = hashlib.sha256(data).hexdigest()
            self.assertEqual(notice_pin(archive, digest), {"size": len(data), "sha256": digest})
            archive.write_bytes(b"incorrect copy")
            with self.assertRaisesRegex(ValueError, "matching Bunker notice pack"):
                notice_pin(archive, digest)

    def test_original_master_pins_match_the_builders(self):
        root = Path(__file__).resolve().parents[3]
        profiles = json.loads((root / "game/regions.json").read_text(encoding="utf-8"))
        install = (root / "switch/source/server/nx_package.c").read_text(encoding="utf-8")
        jp, rest = install.split("#ifdef NIER_JP", 1)[1].split("#else", 1)
        for region, section in (("jp", jp), ("global", rest.split("#endif", 1)[0])):
            with self.subTest(region=region):
                size = int(re.search(r"#define ORIGINAL_SIZE (\d+)", section)[1])
                sha = re.search(r'#define ORIGINAL_SHA "([0-9a-f]{64})"', section)[1]
                self.assertEqual(size, profiles[region]["masterSize"])
                self.assertEqual(sha, profiles[region]["masterSHA256"])

    def test_library_switch_in_the_rom_and_settings_handler(self):
        with tempfile.TemporaryDirectory() as directory:
            app = Path(directory) / "input"
            rom = Path(directory) / "rom"
            page = "lunar_base/web/templates/mods.html"
            sources = {
                "android_mods.py": b'STARTUP_SWITCHES = {\n    "hideRoulette": "hide_roulette",\n}',
                "bunker_en.json": b'{\n  "pods.mods.mod.free_hidden_stories": "Unlock Hidden Stories"\n}',
                page: b'    {% for key, kind, title, what in mods %}{% endfor %}',
            }
            for name, data in sources.items():
                path = app / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(data)
            modules = {}
            package_app(app, rom, modules.__setitem__)
            self.assertIn(b'"unlockAllStories": "unlock_all_stories"', modules["android_mods.py"])
            self.assertIn(b'"Unlock All Stories"', (rom / "app/bunker_en.json").read_bytes())
            self.assertEqual((rom / "app" / page).read_bytes().count(b'name="unlockAllStories"'), 1)
            for name, data in sources.items():
                self.assertEqual((app / name).read_bytes(), data)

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


class ReadinessTests(unittest.IsolatedAsyncioTestCase):
    async def test_overview_waits_for_game_and_both_sites(self):
        server = Mock(stopping=lambda: False)
        server.server_status.side_effect = [0, 0, 1, 1]
        web = SimpleNamespace(started=True, should_exit=False)
        media = SimpleNamespace(started=True, should_exit=False)

        async def advance(delay):
            media.started = server.server_status.call_count != 2

        with patch("pods.read_ahead.asyncio.sleep", side_effect=advance):
            self.assertTrue(await wait_for_services(server, web, media))
        self.assertEqual(server.server_status.call_count, 4)

    async def test_stop_or_failed_service_does_not_publish(self):
        server = Mock(stopping=lambda: False, server_status=lambda: -1)
        site = SimpleNamespace(started=True, should_exit=False)
        self.assertFalse(await wait_for_services(server, site, site))
        server.server_status = lambda: 1
        site.should_exit = True
        self.assertFalse(await wait_for_services(server, site, site))
        site.should_exit = False
        server.stopping = lambda: True
        self.assertFalse(await wait_for_services(server, site, site))


class ArchiveWarmTests(unittest.IsolatedAsyncioTestCase):
    async def test_no_database_skips_request(self):
        with tempfile.TemporaryDirectory() as directory:
            app = AsyncMock()
            self.assertIsNone(await warm_archive(Path(directory) / "archive.db", app, 1234, "token"))
            app.assert_not_called()

    async def test_only_authenticated_home_and_no_redirects(self):
        requests = []

        async def app(scope, receive, send):
            headers = dict(scope["headers"])
            self.assertEqual((scope["method"], headers[b"host"]), ("GET", b"127.0.0.1:1234"))
            requests.append((scope["path"], headers[b"cookie"]))
            self.assertEqual((await receive())["type"], "http.request")
            if len(requests) == 1:
                await send({"type": "http.response.start", "status": 307, "headers": [(b"location", b"/setup")]})
            else:
                await send({"type": "http.response.start", "status": 200})
                await send({"type": "http.response.body", "body": b"x" * 65537, "more_body": True})
            await send({"type": "http.response.body", "body": b""})
            self.assertEqual((await asyncio.wait_for(receive(), 1))["type"], "http.disconnect")

        with tempfile.TemporaryDirectory() as directory:
            database = Path(directory) / "archive.db"
            database.touch()
            self.assertEqual(await warm_archive(database, app, 1234, "stale"), 307)
            self.assertEqual(await warm_archive(database, app, 1234, "ready"), 200)
        self.assertEqual(requests, [("/", b"lunar_archive=stale"), ("/", b"lunar_archive=ready")])
