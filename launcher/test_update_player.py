"""Regression tests for building a portable update in the launcher or a standalone browser."""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import http.client
import json
import os
from pathlib import Path
import queue
import shutil
import subprocess
import sys
import tempfile
from threading import Event
import time
import unittest
from unittest.mock import patch
import urllib.request
from urllib.parse import urlsplit

from update_player import apply_update, browser_job, rebuild


@unittest.skipUnless(sys.platform == "win32", "requires Windows file sharing")
class InstallUpdateTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.folder = Path(directory.name)
        self.exe = self.folder / "custom player.exe"
        self.exe.write_bytes(b"installed")
        self.stage = self.folder / ".bunker-update-123/player.exe"
        self.stage.parent.mkdir()
        self.stage.write_bytes(b"verified update")
        self.data = self.folder / ".bunker-player/data"
        self.data.mkdir(parents=True)
        self.error_log = self.data / "last-update-error.log"
        self.error_log.write_text("earlier failure")

    def apply(self, args=()):
        digest = hashlib.sha256(self.stage.read_bytes()).hexdigest()
        return apply_update(self.stage, self.exe, digest, 0, list(args))

    def test_temporary_lock_on_old_player(self):
        with self.exe.open("rb") as held, patch("update_player.subprocess.Popen") as restart:
            with patch("update_player.time.sleep", side_effect=lambda _: held.close()) as retry:
                self.apply(["-launcher"])
            retry.assert_called_once()
        self.assertEqual(self.exe.read_bytes(), b"verified update")
        self.assertFalse(self.error_log.exists())
        restart.assert_called_once_with([self.exe, "-launcher"], cwd=self.folder)

    def two_files(self):
        import struct
        package = b"payload" + b'{"format":1}'
        package += b"BUNKER.WINDOWS.1" + struct.pack("<IQ", 12, 7)
        self.stage.write_bytes(b"new launcher" + package)
        current = self.exe.with_suffix(".pak")
        current.write_bytes(b"old data")
        return current, package

    def test_two_file_player_stays_two_files(self):
        current, package = self.two_files()
        with patch("update_player.subprocess.Popen"):
            self.apply()
        self.assertEqual(self.exe.read_bytes(), b"new launcher")
        self.assertEqual(current.read_bytes(), package)
        self.assertFalse(self.stage.parent.exists())

    def test_temporary_lock_on_installed_package(self):
        current, package = self.two_files()
        with current.open("rb") as reader, patch("update_player.subprocess.Popen") as restart:
            def unlock(_):
                self.assertEqual(self.exe.read_bytes(), b"installed")
                self.assertEqual(reader.read(), b"old data")
                reader.close()

            with patch("update_player.time.sleep", side_effect=unlock) as retry:
                self.apply()
            retry.assert_called_once()
        self.assertEqual(self.exe.read_bytes(), b"new launcher")
        self.assertEqual(current.read_bytes(), package)
        restart.assert_called_once()

    def test_busy_player_keeps_both_original_files(self):
        for suffix in (".exe", ".pak"):
            with self.subTest(file=suffix):
                current, _ = self.two_files()
                with self.exe.with_suffix(suffix).open("rb"), patch("update_player.RENAME_TIMEOUT", 0), \
                     patch("update_player.subprocess.Popen") as restart, self.assertRaisesRegex(RuntimeError, "holding the file open"):
                    self.apply()
                self.assertEqual(self.exe.read_bytes(), b"installed")
                self.assertEqual(current.read_bytes(), b"old data")
                restart.assert_not_called()
                self.stage.with_suffix(".pak").unlink(missing_ok=True)

    def test_lock_acquired_during_swap_restores_pair_before_retry(self):
        current, package = self.two_files()
        replace = os.replace
        readers = []

        def lock_once(source, target):
            self.assertEqual(self.exe.read_bytes(), b"new launcher")
            if not readers:
                readers.append(current.open("rb"))
                self.addCleanup(readers[0].close)
            replace(source, target)

        def unlock(_):
            self.assertEqual(self.exe.read_bytes(), b"installed")
            self.assertEqual(current.read_bytes(), b"old data")
            readers[0].close()

        with patch("update_player.os.replace", side_effect=lock_once), patch("update_player.time.sleep", side_effect=unlock) as retry, \
             patch("update_player.subprocess.Popen"):
            self.apply()
        retry.assert_called_once()
        self.assertEqual(self.exe.read_bytes(), b"new launcher")
        self.assertEqual(current.read_bytes(), package)

    def test_read_only_package_does_not_touch_launcher(self):
        import stat
        current, _ = self.two_files()
        current.chmod(stat.S_IREAD)
        self.addCleanup(current.chmod, stat.S_IWRITE)
        with patch("update_player.os.rename") as rename, patch("update_player.time.sleep") as retry, \
             self.assertRaisesRegex(RuntimeError, r"\.pak is read-only"):
            self.apply()
        rename.assert_not_called()
        retry.assert_not_called()
        self.assertEqual(current.read_bytes(), b"old data")

    def test_package_access_denied_rolls_back_launcher(self):
        import ctypes
        current, _ = self.two_files()
        with patch("update_player.os.replace", side_effect=ctypes.WinError(5)), \
             patch("update_player.time.sleep") as retry, patch("update_player.subprocess.Popen") as restart, \
             self.assertRaisesRegex(RuntimeError, r"\.pak.*WinError 5"):
            self.apply()
        retry.assert_not_called()
        restart.assert_not_called()
        self.assertEqual(self.exe.read_bytes(), b"installed")
        self.assertEqual(current.read_bytes(), b"old data")
        self.assertEqual(self.error_log.read_text(), "earlier failure")

    def test_blocked_rollback_keeps_recoverable_files_and_does_not_restart(self):
        import ctypes
        current, package = self.two_files()

        def deny_while_new_launcher_is_open(source, target):
            self.assertEqual(self.exe.read_bytes(), b"new launcher")
            self.addCleanup(self.exe.open("rb").close)
            raise ctypes.WinError(5)

        with patch("update_player.os.replace", side_effect=deny_while_new_launcher_is_open), \
             patch("update_player.RENAME_TIMEOUT", 0), patch("update_player.subprocess.Popen") as restart, \
             self.assertRaisesRegex(RuntimeError, r"Could not restore the previous launcher from .*old\.exe"):
            self.apply()
        restart.assert_not_called()
        self.assertEqual(current.read_bytes(), b"old data")
        self.assertEqual(self.stage.with_name("old.exe").read_bytes(), b"installed")
        self.assertEqual(self.stage.with_suffix(".pak").read_bytes(), package)

    def test_one_file_player_stays_one_file(self):
        with patch("update_player.subprocess.Popen"):
            self.apply()
        self.assertEqual(self.exe.read_bytes(), b"verified update")
        self.assertFalse(self.exe.with_suffix(".pak").exists())

    def test_permanent_failure_restores_old_player(self):
        import ctypes
        rename = os.rename
        for code in (5, 32, 33):
            with self.subTest(code=code):
                def deny_stage(source, target):
                    if source == self.stage:
                        raise ctypes.WinError(code)
                    rename(source, target)

                with patch("update_player.os.rename", side_effect=deny_stage), patch("update_player.RENAME_TIMEOUT", 0), \
                     patch("update_player.subprocess.Popen") as restart, self.assertRaises(RuntimeError) as caught:
                    self.apply()
                message = str(caught.exception)
                self.assertIn(f"move new in failed (WinError {code})", message)
                self.assertIn("write to" if code == 5 else "holding the file open", message)
                self.assertEqual(self.exe.read_bytes(), b"installed")
                self.assertEqual(self.stage.read_bytes(), b"verified update")
                self.assertEqual(self.error_log.read_text(), "earlier failure")
                restart.assert_not_called()

    def test_stage_sharing_violation_keeps_old_name_during_retry(self):
        with self.stage.open("rb") as held, patch("update_player.subprocess.Popen"):
            def unlock(_):
                self.assertEqual(self.exe.read_bytes(), b"installed")
                held.close()

            with patch("update_player.time.sleep", side_effect=unlock) as retry:
                self.apply()
            retry.assert_called_once()
        self.assertEqual(self.exe.read_bytes(), b"verified update")

    def test_access_denied_moving_old_names_step_and_preserves_log(self):
        import ctypes
        with patch("update_player.os.rename", side_effect=ctypes.WinError(5)), \
             patch("update_player.time.sleep") as retry, self.assertRaises(RuntimeError) as caught:
            self.apply()
        self.assertIn("move old aside failed (WinError 5)", str(caught.exception))
        self.assertIn("write to", str(caught.exception))
        self.assertEqual(self.exe.read_bytes(), b"installed")
        self.assertEqual(self.error_log.read_text(), "earlier failure")
        retry.assert_not_called()

    def test_rollback_sharing_violation_recovers_original(self):
        import ctypes
        rename = os.rename

        def lock_both(source, target):
            if source == self.stage or source.name == "old.exe":
                raise ctypes.WinError(32)
            rename(source, target)

        with patch("update_player.os.rename", side_effect=lock_both), patch("update_player.RENAME_TIMEOUT", 0), \
             self.assertRaises(RuntimeError) as caught:
            self.apply()
        self.assertIn("move new in failed (WinError 32)", str(caught.exception))
        self.assertIn("rollback failed (WinError 32)", str(caught.exception))
        self.assertEqual(self.exe.read_bytes(), b"installed")

    def test_running_image_is_replaced_while_old_process_lives(self):
        system = Path(os.environ["SystemRoot"]) / "System32"
        shutil.copyfile(system / "ping.exe", self.exe)
        shutil.copyfile(system / "cmd.exe", self.stage)
        old = subprocess.Popen([self.exe, "-t", "127.0.0.1"], creationflags=subprocess.CREATE_NO_WINDOW,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            new = self.apply(["/d", "/c", "echo updated>restarted.txt"])
            self.assertEqual(new.wait(timeout=10), 0)
            result = self.folder / "restarted.txt"
            self.assertEqual(result.read_text().strip(), "updated")
            self.assertIsNone(old.poll())
            self.assertEqual((self.stage.parent / "old.exe").read_bytes(), (system / "ping.exe").read_bytes())
        finally:
            old.terminate()
            old.wait(timeout=10)

    def install(self, digest):
        """The launcher's -update: it runs the helper and waits for it."""
        helper = Path(__file__).with_name("update_player.py")
        return subprocess.run([sys.executable, "-I", "-B", helper, "install", self.data.parent, self.stage, self.exe, digest],
                              capture_output=True, text=True, timeout=120, creationflags=subprocess.CREATE_NO_WINDOW)

    def test_launcher_that_waits_is_replaced_and_nothing_is_started(self):
        system = Path(os.environ["SystemRoot"]) / "System32"
        shutil.copyfile(system / "ping.exe", self.exe)
        old = subprocess.Popen([self.exe, "-t", "127.0.0.1"], creationflags=subprocess.CREATE_NO_WINDOW,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            done = self.install(hashlib.sha256(b"verified update").hexdigest())
            self.assertEqual((done.returncode, done.stderr), (0, ""))
            self.assertEqual(self.exe.read_bytes(), b"verified update")
            self.assertIsNone(old.poll())
            self.assertFalse(self.error_log.exists())
        finally:
            old.terminate()
            old.wait(timeout=10)

    def test_launcher_that_waits_is_told_why_it_failed(self):
        done = self.install(hashlib.sha256(b"another update").hexdigest())
        self.assertEqual((done.returncode, done.stderr.strip()), (1, "The staged game update changed"))
        self.assertEqual(self.exe.read_bytes(), b"installed")
        self.assertFalse((self.data / "update-error.txt").exists())


class LauncherWebViewTest(unittest.TestCase):
    def test_local_update_uses_the_selected_pin_and_never_serves_runtime_parts(self):
        result = b"local compiler package"
        digest = hashlib.sha256(result).hexdigest()
        kit = json.dumps(dict(region="jp", bunkerVersion="1.2.3", preparedRuntimeFormat=1,
                              firstLaunchCompiler={"exeSHA256": digest}, files={})).encode()
        manifest = json.dumps(dict(sourceExeSHA256="a" * 64, kitSHA256=hashlib.sha256(kit).hexdigest(),
                                   parts=[dict(size=32, sha256="b" * 64)])).encode()
        files = {"windows-jp/runtime/runtime.json": manifest, "windows-jp/kit.json": kit, "bundles/notices.json": b'{"parts":[]}'}
        urls = queue.Queue()
        cancel = Event()

        def progress(line, **kwargs):
            if line.startswith("UPDATE_PAGE "):
                urls.put(line.removeprefix("UPDATE_PAGE "))

        with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(max_workers=1) as pool, \
                patch("update_player.fetch", side_effect=lambda base, name, *args: files[name]), \
                patch("builtins.print", side_effect=progress):
            args = (Path(tmp) / ".bunker-player-jp", Path(tmp) / "player.exe", "1.2.3", hashlib.sha256(manifest).hexdigest())
            with self.assertRaisesRegex(ValueError, "does not match"):
                rebuild(*args, expected_exe="a" * 64, compile_locally=True)
            build = pool.submit(rebuild, *args, expected_exe=digest, compile_locally=True, cancel=cancel,
                                launcher_origin="http://127.0.0.1:43210")
            try:
                page = urls.get(timeout=5)
                with urllib.request.urlopen(page + "build.mjs", timeout=5) as response:
                    self.assertIn(b"compileLocally:true", response.read())
                with self.assertRaises(urllib.error.HTTPError) as caught:
                    urllib.request.urlopen(page + "windows/runtime/runtime.part001", timeout=5)
                self.assertEqual(caught.exception.code, 404)
                request = urllib.request.Request(page + "result", data=result, headers={"Origin": "http://" + urlsplit(page).netloc})
                with urllib.request.urlopen(request, timeout=5) as response:
                    self.assertEqual(response.status, 200)
                self.assertEqual(build.result(timeout=5), digest)
                self.assertEqual(args[1].read_bytes(), result)
            finally:
                cancel.set()

    def test_existing_webview_builds_without_edge(self):
        result = b"portable update"
        digest = hashlib.sha256(result).hexdigest()
        kit = json.dumps(dict(bunkerVersion="1.2.3", preparedRuntimeFormat=1, files={})).encode()
        manifest = json.dumps(dict(sourceExeSHA256=digest, kitSHA256=hashlib.sha256(kit).hexdigest(), parts=[])).encode()
        files = {"windows/runtime/runtime.json": manifest, "windows/kit.json": kit, "bundles/notices.json": b'{"parts":[]}'}
        origin = "http://127.0.0.1:43210"
        pages = queue.Queue()

        def progress(line, **kwargs):
            if line.startswith("UPDATE_PAGE "):
                pages.put(line.removeprefix("UPDATE_PAGE "))

        cancel = Event()
        with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(max_workers=1) as pool, \
                patch("update_player.edge_path", side_effect=AssertionError("looked for Edge")), \
                patch("update_player.fetch", side_effect=lambda base, name, *args: files[name]), \
                patch("builtins.print", side_effect=progress):
            output = Path(tmp) / "player.exe"
            build = pool.submit(rebuild, Path(tmp), output, "1.2.3", hashlib.sha256(manifest).hexdigest(),
                                cancel=cancel, expected_exe=digest, launcher_origin=origin)
            try:
                page = pages.get(timeout=5)
                with urllib.request.urlopen(page, timeout=5) as response:
                    self.assertIn("frame-ancestors " + origin, response.headers["Content-Security-Policy"])
                    self.assertIn(b"start.js", response.read())
                with urllib.request.urlopen(page + "build.mjs", timeout=5) as response:
                    self.assertIn(b"compileWindows", response.read())
                request = urllib.request.Request(page + "result", data=result,
                                                 headers={"Origin": "http://" + urlsplit(page).netloc})
                with urllib.request.urlopen(request, timeout=5) as response:
                    self.assertEqual(response.status, 200)
                self.assertEqual(build.result(timeout=5), digest)
                self.assertEqual(output.read_bytes(), result)
            finally:
                cancel.set()


class DownloadTest(unittest.TestCase):
    """What the proxy does with the release's large files."""

    def setUp(self):
        from update_player import DownloadUnavailable
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root, self.pages, self.fetched, self.said = Path(folder.name), queue.Queue(), [], []
        self.parts = {"windows/player.part001": b"player", "windows/runtime/runtime.part001": b"runtime"}
        self.pack = b"notices"
        sha = lambda data: hashlib.sha256(data).hexdigest()
        kit = json.dumps(dict(bunkerVersion="1.2.3", preparedRuntimeFormat=1, files={"player.part001": sha(b"player")})).encode()
        manifest = json.dumps(dict(sourceExeSHA256="a" * 64, kitSHA256=sha(kit), parts=[dict(size=7, sha256=sha(b"runtime"))])).encode()
        self.digest = sha(manifest)
        self.files = {"windows/runtime/runtime.json": manifest, "windows/kit.json": kit, "bundles/notices.zip.001": self.pack,
                      "bundles/notices.json": json.dumps(dict(parts=["notices.zip.001"], size=len(self.pack), sha256=sha(self.pack))).encode(),
                      **self.parts}
        self.fails = {}

        def fetch(base, name, limit, digest=None, progress=None, partial=None):
            self.fetched.append(name)
            if name in self.fails:
                raise DownloadUnavailable("no " + name, self.fails[name])
            if progress:
                progress(len(self.files[name]), len(self.files[name]), True)
            if partial:
                partial.write_bytes(self.files[name])
            return self.files[name]

        def show(line, **kwargs):
            self.said.append(line)
            if line.startswith("UPDATE_PAGE "):
                self.pages.put(line.removeprefix("UPDATE_PAGE "))

        for change in (patch("update_player.fetch", fetch), patch("builtins.print", show),
                       patch("update_player.remote_size", lambda base, name: len(self.files[name]))):
            change.start()
            self.addCleanup(change.stop)

    def run_update(self, *names):
        """What the worker page reads, and how the update ends after that."""
        cancel, got = Event(), {}
        with ThreadPoolExecutor(max_workers=1) as pool:
            build = pool.submit(rebuild, self.root, self.root / "player.exe", "1.2.3", self.digest, cancel=cancel,
                                launcher_origin="http://127.0.0.1:43210")
            try:
                page = self.pages.get(timeout=5)
                for name in names:
                    try:
                        got[name] = urllib.request.urlopen(page + name, timeout=5).read()
                    except (OSError, ValueError, http.client.HTTPException):
                        got[name] = None
            finally:
                if None not in got.values():
                    cancel.set()
            return got, build.exception(timeout=5)

    def test_an_update_continues_with_what_an_earlier_one_downloaded(self):
        names = [*self.parts, "bundles/notices.zip.001"]
        got, _ = self.run_update(*names)
        self.assertEqual(got, {name: self.files[name] for name in names})
        self.assertIn("Building the new version…", self.said)
        percents = [line for line in self.said if line.startswith("Downloading the update · ")]
        self.assertTrue(percents and all(line.endswith(" MB") for line in percents), self.said)
        (self.root / "data/update-download/older").write_bytes(b"another release")
        self.fetched.clear()
        got, _ = self.run_update(*names)
        self.assertEqual(got, {name: self.files[name] for name in names})
        self.assertEqual(sorted(self.fetched), ["bundles/notices.json", "windows/kit.json", "windows/runtime/runtime.json"])
        self.assertIn("Checking the download…", self.said)
        self.assertFalse((self.root / "data/update-download/older").exists())

    def test_installed_notices_are_used_again(self):
        (self.root / "game").mkdir()
        (self.root / "game/notices.zip").write_bytes(self.pack)
        got, _ = self.run_update("bundles/notices.json", "bundles/notices.zip")
        self.assertEqual(json.loads(got["bundles/notices.json"])["parts"], ["notices.zip"])
        self.assertEqual(got["bundles/notices.zip"], self.pack)
        self.assertNotIn("bundles/notices.zip.001", self.fetched)

    def test_only_a_runtime_the_site_lacks_leads_to_the_compiler(self):
        from update_player import DownloadUnavailable, RuntimeUnavailable
        runtime, player = "windows/runtime/runtime.part001", "windows/player.part001"
        for name, status, expected in ((runtime, 404, RuntimeUnavailable), (runtime, None, DownloadUnavailable),
                                       (player, 404, DownloadUnavailable)):
            with self.subTest(name=name, status=status):
                self.fails = {name: status}
                _, error = self.run_update(name)
                self.assertIs(type(error), expected)

    def test_says_how_much_space_is_missing(self):
        from shutil import disk_usage
        with patch("update_player.shutil.disk_usage", lambda path: disk_usage(path)._replace(free=5)):
            with self.assertRaisesRegex(RuntimeError, "GB of free space on .*Free some space and try again"):
                rebuild(self.root, self.root / "player.exe", "1.2.3", self.digest, launcher_origin="http://127.0.0.1:43210")


@unittest.skipUnless(sys.platform == "win32", "requires Windows job objects")
class BrowserJobTest(unittest.TestCase):
    def test_edge_handoff_and_cleanup(self):
        import _winapi

        with tempfile.TemporaryDirectory() as folder:
            ready = Path(folder) / "child.pid"
            # The browser stub exits immediately while its replacement keeps building.
            child = ("import os, sys, time; from pathlib import Path; "
                     "Path(sys.argv[1]).write_text(str(os.getpid())); time.sleep(60)")
            parent_pid = Path(folder) / "stub.pid"
            stub = ("import os, subprocess, sys; from pathlib import Path; "
                    "Path(sys.argv[1]).write_text(str(os.getpid())); "
                    "subprocess.Popen([sys.executable, '-c', *sys.argv[2:]])")
            with browser_job([sys.executable, "-c", stub, str(parent_pid), child, str(ready)]) as active:
                deadline = time.monotonic() + 10
                while not ready.exists() or not ready.stat().st_size:
                    self.assertLess(time.monotonic(), deadline, "replacement browser did not start")
                    time.sleep(.05)
                try:
                    parent = _winapi.OpenProcess(0x100000, False, int(parent_pid.read_text()))
                except OSError as error:
                    if error.winerror != 87:  # The exited PID no longer exists.
                        raise
                else:
                    self.addCleanup(_winapi.CloseHandle, parent)
                    self.assertEqual(_winapi.WaitForSingleObject(parent, 5000), _winapi.WAIT_OBJECT_0)
                self.assertTrue(active())
                handle = _winapi.OpenProcess(0x100000, False, int(ready.read_text()))
                self.addCleanup(_winapi.CloseHandle, handle)
            self.assertEqual(_winapi.WaitForSingleObject(handle, 5000), _winapi.WAIT_OBJECT_0)

    def test_process_tree_exited_before_result(self):
        with browser_job([sys.executable, "-c", "pass"]) as active:
            deadline = time.monotonic() + 10
            while active():
                self.assertLess(time.monotonic(), deadline, "exited browser still reported active")
                time.sleep(.05)


class FetchTest(unittest.TestCase):
    """A dropped connection must be retried, not reported as a tampered file."""
    body = os.urandom(256 * 1024)

    def serve(self, plan):
        import http.server
        import socketserver
        served = []

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_GET(self):
                kind = plan[min(len(served), len(plan) - 1)]
                asked = self.headers.get("Range")
                served.append(kind if asked is None else (kind, asked))
                if isinstance(kind, int):
                    self.send_error(kind)
                    return
                if asked and kind.startswith("range"):
                    start = int(asked.removeprefix("bytes=").removesuffix("-"))
                    rest = FetchTest.body[start:]
                    self.send_response(206)
                    self.send_header("Content-Range", f"bytes {start}-{len(FetchTest.body) - 1}/{len(FetchTest.body)}")
                    self.send_header("Content-Length", str(len(rest)))
                    self.end_headers()
                    self.wfile.write({"range-cut": rest[:5000], "range-stop": b""}.get(kind, rest))
                    self.close_connection = True
                    return
                self.send_response(200)
                self.send_header("Content-Length", str(len(FetchTest.body)))
                self.end_headers()
                if kind == "cut":
                    self.wfile.write(FetchTest.body[:1000])
                    self.close_connection = True
                elif kind == "corrupt":
                    self.wfile.write(b"x" + FetchTest.body[1:])
                else:
                    self.wfile.write(FetchTest.body)

        server = socketserver.ThreadingTCPServer(("127.0.0.1", 0), Handler)
        server.daemon_threads = True
        import threading
        threading.Thread(target=server.serve_forever, daemon=True).start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        return f"http://127.0.0.1:{server.server_address[1]}/", served

    def fetch(self, plan):
        from update_player import fetch
        base, served = self.serve(plan)
        with patch("update_player.time.sleep"):
            return fetch(base, "part", 1024**2, hashlib.sha256(self.body).hexdigest()), served

    def test_retries_a_cut_off_download(self):
        data, served = self.fetch(["cut", "cut", "ok"])
        self.assertEqual(data, self.body)
        self.assertEqual(served, ["cut", ("cut", "bytes=1000-"), ("ok", "bytes=1000-")])

    def test_continues_where_the_connection_dropped(self):
        data, served = self.fetch(["cut", "range-cut", "range"])
        self.assertEqual(data, self.body)
        self.assertEqual(served, ["cut", ("range-cut", "bytes=1000-"), ("range", "bytes=6000-")])

    def test_a_later_update_continues_a_kept_download(self):
        from update_player import DownloadUnavailable, explain, fetch
        digest = hashlib.sha256(self.body).hexdigest()
        with tempfile.TemporaryDirectory() as tmp, patch("update_player.time.sleep"):
            partial = Path(tmp) / "kept.part"
            base, _ = self.serve(["cut", "range-cut", "range-stop"])
            with self.assertRaises(DownloadUnavailable) as dropped:
                fetch(base, "part", 1024**2, digest, partial=partial)
            self.assertIn("continues where it stopped", explain(dropped.exception))
            self.assertEqual(partial.read_bytes(), self.body[:6000])
            base, served = self.serve(["range"])
            self.assertEqual(fetch(base, "part", 1024**2, digest, partial=partial), self.body)
            self.assertEqual(served, [("range", "bytes=6000-")])
            # A whole file is not asked for again, and a damaged one is replaced.
            base, served = self.serve(["ok"])
            self.assertEqual(fetch(base, "part", 1024**2, digest, partial=partial), self.body)
            self.assertEqual(served, [])
            partial.write_bytes(b"damaged")
            base, served = self.serve(["range", "ok"])
            self.assertEqual(fetch(base, "part", 1024**2, digest, partial=partial), self.body)
            self.assertEqual(served, [("range", "bytes=7-"), "ok"])

    def test_a_missing_file_is_not_asked_for_again(self):
        from update_player import DownloadUnavailable, explain
        with self.assertRaises(DownloadUnavailable) as missing:
            self.fetch([404])
        self.assertEqual(missing.exception.status, 404)
        self.assertIn("aren’t available right now (HTTP 404)", explain(missing.exception))
        data, served = self.fetch([503, "ok"])
        self.assertEqual((data, served), (self.body, [503, "ok"]))

    def test_progress_only_confirms_a_verified_response(self):
        from update_player import fetch
        base, served = self.serve(["cut", "corrupt", "ok"])
        events = []
        with patch("update_player.time.sleep"):
            data = fetch(base, "part", len(self.body), hashlib.sha256(self.body).hexdigest(),
                         lambda *event: events.append(event))
        self.assertEqual(data, self.body)
        self.assertEqual(served, ["cut", ("corrupt", "bytes=1000-"), "ok"])
        self.assertIn((1000, len(data), False), events)
        self.assertEqual(sum(verified for _, _, verified in events), 1)
        self.assertEqual(events[-1], (len(data), len(data), True))

    def test_reports_a_connection_that_keeps_dropping(self):
        with self.assertRaisesRegex(ValueError, r"was cut off \(1000 of 262144 bytes\)"):
            self.fetch(["cut"])

    def test_still_rejects_a_complete_file_with_the_wrong_checksum(self):
        with self.assertRaisesRegex(ValueError, "^Release file failed verification: part$"):
            self.fetch(["corrupt"])


if __name__ == "__main__":
    unittest.main()
