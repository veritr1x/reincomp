"""The console updater, with a small player in place of the published one."""
import hashlib
import http.client
import importlib.util
import io
import json
import marshal
import struct
import sys
import tempfile
import threading
import unittest
import urllib.error
import zipfile
import zlib
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "pods"))
import nx_update as update
from launcher import HOME, Launcher, Preferences

MARKER, APK = "BUNKER_NX_RUNTIME/1/global/device", b"the installed game file " * 999
ORIGINAL, PATCHED = b"original master data", b"original master data, patched"
SLOTS = ("base.apk", "master.bin", "original-master.bin.e", "region.txt")
PATCH = """
import argparse
def main():
    p = argparse.ArgumentParser(); p.add_argument('--input'); p.add_argument('--output'); a = p.parse_args()
    print('a message that belongs in no console')
    open(a.output, 'wb').write(open(a.input, 'rb').read() + b', patched')
"""


def sha(data):
    return hashlib.sha256(data).hexdigest()


def player(files, code=b""):
    """An NRO with FILES in the root of its RomFS and one file in a folder."""
    table, data = b"", b""
    for parent, name, content in [(0, *item) for item in files.items()] + [(24, "base.apk", b"not the slot")]:
        data += bytes(-len(data) % 16)
        raw = name.encode()
        table += struct.pack("<IIQQII", parent, 0xffffffff, len(data), len(content), 0xffffffff, len(raw))
        table += raw + bytes(-len(raw) % 4)
        data += content
    data += bytes(-len(data) % 4)
    at = 512 + len(data)
    header = struct.pack("<10Q", 80, at, 12, at + 12, 24, at + 36, 12, at + 48, len(table), 512)
    rom = header + bytes(432) + data + b"d" * 12 + b"m" * 24 + b"f" * 12 + table
    body = bytearray(8192)
    body[16:20], body[24:28] = b"NRO0", struct.pack("<I", len(body))
    text = (MARKER.encode() + b"\0" + sha(APK).encode()) if code == b"" else code
    body[4090:4090 + len(text)] = text
    return bytes(body) + struct.pack("<4sI6Q", b"ASET", 0, 56, 3, 59, 5, 64, len(rom)) + b"iconNACP" + rom


def template(magic=importlib.util.MAGIC_NUMBER, slots=SLOTS, notices=None, **kwargs):
    library = io.BytesIO()
    with zipfile.ZipFile(library, "w") as z:
        z.writestr("abc.pyc", magic + bytes(12))
    module = zlib.compress(marshal.dumps(compile(PATCH, "patch", "exec")))
    files = {"packages.bin": marshal.dumps({"patcher.patch_masterdata": ("patch.py", module)}),
             "stdlib.zip": library.getvalue()}
    if notices is not None:
        files["bunker.txt"] = b"2.18.0"
        files["notice-pack.json"] = json.dumps({"size": len(notices), "sha256": sha(notices)}).encode()
        slots = (*slots, "notices.zip")
    return player(files | {name: f"BUNKER_NX_INPUT/{name}\n".encode() for name in slots}, **kwargs)


def contents(data):
    read = update.Template(io.BytesIO(data), len(data))
    return {name: read.file(name) for name in read.files}


class Reply(io.BytesIO):
    status = 200


class Site:
    """GitHub. CUTS gives the number of bytes after which each download ends."""

    def __init__(self, image, version="2.0.0", cuts=()):
        self.image, self.cuts, self.starts, self.requests = image, list(cuts), [], []
        self.notices, self.pack_requests = b"", []
        pin = {"region": "global", "format": 3, "size": len(image), "sha256": sha(image)}
        self.data = {"latest": {"tag_name": "v" + version}, "release.lock.json": {"switchRelease": pin},
                     "regions.json": {"global": {"patchedMasterSHA256": sha(PATCHED), "masterTablesSHA256": "0" * 64}}}

    def json(self, url):
        self.requests.append(url)
        answer = self.data[url.rsplit("/", 1)[1]]
        if isinstance(answer, Exception):
            raise answer
        return answer

    def open(self, url, start=0):
        self.starts.append(start)
        image = self.image
        if url.endswith(".zip"):
            self.pack_requests.append((url, start))
            image = self.notices
        cut = self.cuts.pop(0) if self.cuts else len(image)
        if isinstance(cut, Exception):
            raise cut
        reply = Reply(image[start:start + cut])
        reply.status = 206 if start else 200
        return reply


class Console:
    def __init__(self, program, answer=update.INSTALL):
        self.program, self.answer = program, answer
        self.choice, self.reports, self.space, self.connected, self.restarted = update.WAITING, [], 1 << 40, True, False
        self.cancel_at = None

    def package(self):
        return self.program and (str(self.program), MARKER, sha(APK), sha(ORIGINAL))

    def update(self, state, text, percent):
        self.reports.append((state, text, percent))
        if state == update.OFFER:
            self.choice = self.answer
        if self.cancel_at and self.cancel_at in text:
            self.choice = update.LATER

    def update_choice(self):
        return self.choice

    def online(self):
        return self.connected

    def free_space(self):
        return self.space

    def stopping(self):
        return False

    def restart_game(self):
        self.restarted = True


class ConsoleTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.home, self.rom = Path(folder.name) / "My games", Path(folder.name) / "rom"
        self.home.mkdir()
        self.rom.mkdir()
        for name, data in {"base.apk": APK, "original-master.bin.e": ORIGINAL, "region.txt": b"global\n",
                           "player.txt": b"1.9.10"}.items():
            (self.rom / name).write_bytes(data)
        self.program = self.home / "BunkerGlobal.nro"
        self.program.write_bytes(b"installed")
        self.console = Console(self.program)
        self.preferences = Preferences(self.home / "launcher.json")
        sleep = patch.object(update.time, "sleep")
        sleep.start()
        self.addCleanup(sleep.stop)

    def run_update(self, site):
        ready = self.home / "BunkerGlobal.nro.new"
        stuck = ready.exists()
        self.updates = update.Updates(self.console, self.rom, self.preferences, web=site)
        self.updates.services.set()
        self.updates.start()
        self.updates.thread.join(20)
        self.assertFalse(self.updates.thread.is_alive())
        # Whatever happens, only the startup code may touch the running NRO.
        self.assertEqual(self.program.read_bytes(), b"installed")
        state, text, _ = self.console.reports[-1]
        expected = {"BunkerGlobal.nro", "launcher.json"} | ({ready.name} if stuck or state == update.READY else set())
        self.assertLessEqual({p.name for p in self.home.iterdir()}, expected)
        return state, text

    def assert_failed(self, site, message):
        state, text = self.run_update(site)
        self.assertEqual(state, update.FAILED)
        self.assertIn(message, text)


class UpdateTests(ConsoleTest):
    def test_changed_notices_come_from_matching_bunker_release(self):
        data = b"new notice archive"
        old = self.rom / "notices.zip"
        old.write_bytes(b"x" * len(data))  # equal size alone is not enough
        image = template(notices=data)
        site = Site(image, cuts=[len(image), 5])
        site.notices = data
        self.assertEqual(self.run_update(site)[0], update.READY)
        url = f"https://github.com/veritr1x/bunker/releases/download/v2.18.0/bunker-notices-{sha(data)[:12]}.zip"
        self.assertEqual(site.pack_requests, [(url, 0), (url, 5)])
        files = contents(self.updates.beside(".new").read_bytes())
        self.assertEqual(files["notices.zip"], data)
        self.assertEqual(files["original-master.bin.e"], ORIGINAL)
        self.assertEqual(old.read_bytes(), b"x" * len(data))

    def test_jp_reuses_matching_notices_without_download(self):
        data = b"already installed"
        (self.rom / "notices.zip").write_bytes(data)
        (self.rom / "region.txt").write_bytes(b"jp\n")
        marker = MARKER.replace("global", "jp")
        self.console.package = lambda: (str(self.program), marker, sha(APK), sha(ORIGINAL))
        site = Site(template(notices=data, code=marker.encode() + b"\0" + sha(APK).encode()))
        lock = site.data["release.lock.json"]
        lock["jp"] = {"switchRelease": dict(lock.pop("switchRelease"), region="jp")}
        site.data["regions.json"]["jp"] = site.data["regions.json"].pop("global")
        self.assertEqual(self.run_update(site)[0], update.READY)
        self.assertEqual(site.pack_requests, [])
        files = contents(self.updates.beside(".new").read_bytes())
        self.assertEqual((files["region.txt"], files["notices.zip"]), (b"jp\n", data))

    def test_notices_failures_leave_the_installed_nro_in_place(self):
        data = b"notice archive"
        image = template(notices=data)
        damaged = Site(image)
        damaged.notices = b"?" * len(data)
        self.assert_failed(damaged, "damaged")
        for broken in (image.replace(b"2.18.0", b"../../"), image.replace(b"notice-pack.json", b"broken-pack.json"),
                       image.replace(sha(data).encode(), b"z" * 64)):
            site = Site(broken)
            self.assert_failed(site, "notice pack information")
            self.assertEqual(site.pack_requests, [])
        self.console.space = 2 * (len(image) + len(APK)) + (64 << 20) + len(data)
        short = Site(image)
        self.assert_failed(short, "MB on the SD card")
        self.assertEqual(short.pack_requests, [])
        (self.rom / "notices.zip").write_bytes(data)
        self.console.space = 1 << 40
        self.assert_failed(Site(template()), "missing its notice pack")

    def test_cancel_notices_download(self):
        site = Site(template(notices=b"news"))
        site.notices = b"news"
        self.console.cancel_at = "Downloading notices"
        self.assertEqual(self.run_update(site), (update.NONE, ""))

    def test_install(self):
        image = template()
        self.assertEqual(self.run_update(Site(image))[0], update.READY)
        built = (self.home / "BunkerGlobal.nro.new").read_bytes()
        files, empty = contents(built), contents(image)
        self.assertEqual([files[name] for name in SLOTS], [APK, PATCHED, ORIGINAL, b"global\n"])
        self.assertEqual(files["packages.bin"], empty["packages.bin"])
        self.assertEqual(built[:8192], image[:8192])
        self.assertIn(b"not the slot", built)
        self.assertEqual([r[0] for r in self.console.reports][0], update.OFFER)

    def test_versions(self):
        for new, old, expected in (("1.10.0", "1.9.10", True), ("2.0.0", "2.0.0", False), ("1.9.9", "1.10.0", False),
                                   ("1.10.0-rc1", "1.9.0", False), ("1.10", "1.9.0", False)):
            self.assertIs(update.newer(new, old), expected)

    def test_automatic_install_waits_for_the_services(self):
        self.preferences.change({"autoInstall": True})
        site, waiting = Site(template()), threading.Event()
        updates = update.Updates(self.console, self.rom, self.preferences, web=site)
        report = self.console.update

        def observed(state, text, percent):
            report(state, text, percent)
            if state == update.WORKING:
                waiting.set()

        self.console.update = observed
        updates.start()
        self.assertTrue(waiting.wait(20))
        updates.thread.join(0.3)
        self.assertFalse([p for p in self.home.iterdir() if p.name.endswith(".download")])
        updates.services.set()
        updates.thread.join(20)
        self.assertEqual(self.console.reports[-1][0], update.READY)

    def test_an_update_that_could_not_be_put_in_place(self):
        self.preferences.change({"autoInstall": True})
        ready = self.home / "BunkerGlobal.nro.new"
        ready.write_bytes(b"complete")
        site = Site(template())
        state, text = self.run_update(site)
        self.assertEqual(state, update.FAILED)
        self.assertIn("replace BunkerGlobal.nro with BunkerGlobal.nro.new", text)
        self.assertEqual((site.requests, ready.read_bytes()), ([], b"complete"))

    def test_closing_before_the_services_run(self):
        self.preferences.change({"autoInstall": True})
        updates = update.Updates(self.console, self.rom, self.preferences, web=Site(template()))
        updates.start()
        updates.close()
        self.assertFalse(updates.thread.is_alive())
        self.assertEqual(self.program.read_bytes(), b"installed")

    def test_current_or_offline_starts_quietly(self):
        site = Site(template(), "1.9.10")
        self.assertEqual(self.run_update(site), (update.NONE, ""))
        self.assertEqual(len(site.requests), 1)
        broken = Site(template())
        for failure in (OSError("no route"), {"message": "rate limited"}, []):
            broken.data["latest"] = failure
            self.assertEqual(self.run_update(broken), (update.NONE, ""))
        self.console.connected = False
        site = Site(template())
        self.assertEqual(self.run_update(site), (update.NONE, ""))
        self.assertEqual(site.requests, [])

    def test_no_request_when_checks_are_off(self):
        self.preferences.change({"updates": False, "autoInstall": True})
        site = Site(template())
        self.assertEqual(self.run_update(site), (update.NONE, ""))
        self.assertEqual(site.requests, [])

    def test_answers(self):
        for answer, skipped in ((update.LATER, ""), (update.SKIP, "2.0.0")):
            self.console.choice, self.console.answer = update.WAITING, answer
            site = Site(template())
            self.assertEqual(self.run_update(site), (update.NONE, ""))
            self.assertEqual((site.starts, self.preferences["skipped"]), ([], skipped))
        self.console.reports.clear()
        self.assertEqual(self.run_update(Site(template())), (update.NONE, ""))
        self.assertNotIn(update.OFFER, [r[0] for r in self.console.reports])
        # A later release asks again.
        self.console.choice, self.console.answer = update.WAITING, update.INSTALL
        self.assertEqual(self.run_update(Site(template(), "2.0.1"))[0], update.READY)

    def test_automatic_and_requested_installs_do_not_ask(self):
        self.preferences.change({"autoInstall": True})
        self.assertEqual(self.run_update(Site(template()))[0], update.READY)
        (self.home / "BunkerGlobal.nro.new").unlink()  # put in place by the next start
        self.preferences.change({"autoInstall": False, "updates": False, "skipped": "2.0.0", "install": "2.0.0"})
        self.assertEqual(self.run_update(Site(template()))[0], update.READY)
        self.assertNotIn(update.OFFER, [r[0] for r in self.console.reports])

    def test_requested_install_is_tried_once(self):
        self.preferences.change({"install": "2.0.0"})
        self.console.connected = False
        self.assert_failed(Site(template()), "internet connection")
        self.assertEqual(Preferences(self.preferences.path)["install"], "")

    def test_release_without_a_console_player(self):
        for change in ({"switchRelease": None}, {"format": 2}, {"size": "9"}, {"size": 1 << 40}, {"sha256": "x"}, {"region": "jp"}):
            site = Site(template())
            lock = site.data["release.lock.json"]
            lock.pop("switchRelease") if "switchRelease" in change else lock["switchRelease"].update(change)
            self.assertEqual(self.run_update(site), (update.NONE, ""), change)

    def test_download_resumes(self):
        image = template()
        site = Site(image, cuts=[5000, urllib.error.URLError("reset"), http.client.IncompleteRead(b""), 2000])
        self.assertEqual(self.run_update(site)[0], update.READY)
        self.assertEqual(site.starts, [0, 5000, 5000, 5000, 7000])

    def test_download_gives_up(self):
        site = Site(template(), cuts=[OSError("down")] * 99)
        self.assert_failed(site, "download stopped")
        self.assertEqual(len(site.starts), update.ATTEMPTS)
        self.assert_failed(Site(template(), cuts=[urllib.error.HTTPError("", 404, "", {}, None)]), "error 404")

    def test_damaged_download(self):
        site = Site(template())
        site.image = site.image[:-1] + b"?"
        self.assert_failed(site, "damaged")

    def test_incompatible_release(self):
        other = MARKER.replace("global", "jp").encode() + b"\0" + sha(APK).encode()
        for image, message in ((template(code=other), "new copy of the game"),
                               (template(code=MARKER.encode() + b"\0"), "new copy of the game"),
                               (template(magic=b"\0\1\r\n"), "newer runtime"),
                               (template(slots=(*SLOTS, "second.apk")), "other game files"),
                               (template(slots=SLOTS[:3]), "other game files")):
            self.assert_failed(Site(image), message)

    def test_damaged_inputs(self):
        (self.rom / "base.apk").write_bytes(APK[:-1] + b"?")
        self.assert_failed(Site(template()), "installed NRO is damaged")

    def test_unexpected_master(self):
        site = Site(template())
        site.data["regions.json"]["global"]["patchedMasterSHA256"] = "1" * 64
        with patch.dict(sys.modules, {"patcher": unittest.mock.MagicMock(),
                                      "patcher.master_digest": unittest.mock.MagicMock(table_digest=lambda data: "2" * 64)}):
            self.assert_failed(site, "differs from the release")
        with patch.dict(sys.modules, {"patcher": unittest.mock.MagicMock(),
                                      "patcher.master_digest": unittest.mock.MagicMock(table_digest=lambda data: "0" * 64)}):
            self.assertEqual(self.run_update(site)[0], update.READY)

    def test_card(self):
        self.console.space = 1000
        self.assert_failed(Site(template()), "MB on the SD card")
        self.console.space = 1 << 40
        with patch.object(update, "file_crc", return_value=1):
            self.assert_failed(Site(template()), "returned different data")

    def test_cancel(self):
        for step in ("Downloading", "Checking the download", "Building", "Checking the new"):
            self.console.choice, self.console.cancel_at = update.WAITING, step
            self.assertEqual(self.run_update(Site(template())), (update.NONE, ""), step)

    def test_close_while_asking(self):
        self.console.answer = update.WAITING
        updates = update.Updates(self.console, self.rom, self.preferences, web=Site(template()))
        updates.start()
        updates.close()
        self.assertFalse(updates.thread.is_alive())

    def test_worker_stack_is_restored(self):
        before = threading.stack_size()
        self.run_update(Site(template(), "1.0.0"))
        self.assertEqual(threading.stack_size(), before)

    def test_emulator_and_kept_version_never_check(self):
        self.console.program = None
        site = Site(template())
        updates = update.Updates(self.console, self.rom, self.preferences, web=site)
        updates.start()
        self.assertEqual((self.console.reports, site.requests, updates.thread), ([(update.NONE, "", 0)], [], None))

    def test_insecure_redirect(self):
        with self.assertRaises(urllib.error.URLError):
            update.SecureRedirects().redirect_request(None, None, 302, "", {}, "http://example.org/player")


class PageTests(ConsoleTest):
    """The same settings and actions in the launcher page's Options."""

    def setUp(self):
        super().setUp()
        self.site = Site(template())
        self.updates = update.Updates(self.console, self.rom, self.preferences, web=self.site)
        self.page = Launcher(b"", bytes, lambda: 1, lambda: 2, self.preferences, updates=self.updates)

    def get(self, name, method="GET", body=b""):
        code, _, data = self.page.dispatch(HOME + name, method, body)
        return code, data

    def test_settings(self):
        settings = json.loads(self.get("preferences")[1])
        self.assertEqual((settings["managed"], settings["updates"], settings["autoInstall"]), (False, True, False))
        self.assertNotIn("install", settings)
        self.assertEqual(self.get("preferences", "POST", b'{"updates":false,"autoInstall":true}')[0], 200)
        for body in (b'{"install":"2.0.0"}', b'{"updates":1}', b'{"skipped":null}', b'{"skipped":"' + b"1" * 33 + b'"}'):
            self.assertEqual(self.get("preferences", "POST", body)[0], 400)
        again = Preferences(self.preferences.path)
        self.assertEqual((again["updates"], again["autoInstall"]), (False, True))
        self.assertTrue(json.loads(self.get("state")[1])["portableUpdate"])

    def test_check_is_reused(self):
        answer = {"version": "2.0.0", "current": "1.9.10", "available": True, "portable": True}
        for _ in range(3):
            self.assertEqual(json.loads(self.get("update")[1]), answer)
        self.assertEqual(len(self.site.requests), 3)
        self.site.data["latest"] = OSError("offline")
        with patch.object(update, "CACHE_SECONDS", -1):
            code, text = self.get("update")
        self.assertEqual((code, text.decode()), (503, update.OFFLINE))

    def test_install_restarts_the_game(self):
        self.assertEqual(self.get("install-update", "POST")[0], 204)
        self.assertTrue(self.console.restarted)
        self.assertEqual(Preferences(self.preferences.path)["install"], "2.0.0")
        self.assertEqual(self.run_update(self.site)[0], update.READY)

    def test_unavailable_install_keeps_playing(self):
        self.site.data["release.lock.json"] = {}
        self.assertFalse(json.loads(self.get("update")[1])["portable"])
        self.assertEqual(self.get("install-update", "POST")[0], 409)
        self.assertFalse(self.console.restarted)

    def test_page_without_updates(self):
        self.console.program = None
        updates = update.Updates(self.console, self.rom, self.preferences, web=self.site)
        self.page = Launcher(b"", bytes, lambda: 1, lambda: 2, self.preferences, updates=updates)
        settings = json.loads(self.get("preferences")[1])
        self.assertEqual((settings["managed"], settings["updates"]), (True, False))
        self.assertEqual((self.get("update")[0], self.get("install-update", "POST")[0]), (404, 409))


if __name__ == "__main__":
    unittest.main()
