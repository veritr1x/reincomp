"""Bunker serves its real pages. Only their static dependencies may be cached."""
import base64
import io
import json
from pathlib import Path
import socket
import sys
import tempfile
import unittest
from unittest.mock import MagicMock, patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import bunker_view as view
from pods.launcher import HOME, Launcher, Preferences


class ScreencastTests(unittest.TestCase):
    def test_select_in_page(self):
        try:
            from playwright.sync_api import Error, sync_playwright
        except ImportError:
            self.skipTest("Playwright is optional for console builds")
        with sync_playwright() as driver:
            try:
                browser = driver.chromium.launch(args=["--mute-audio"])
            except Error as error:
                if "Executable doesn't exist" in str(error):
                    self.skipTest("Chromium is not installed")
                raise
            try:
                page = browser.new_page()
                page.add_init_script(view.STREAM_PICKERS)
                page.route("**/*", lambda request: request.fulfill(content_type="text/html", body="""
                    <html data-design="test"><style>
                    :root[data-design] body select:not([multiple]):not([size]) {
                        appearance: none !important;
                    }
                    </style><form>
                      <select name="resolution" onchange="this.form.dataset.saved = this.value">
                       <option value="540">540p</option><option value="640">640p</option>
                      </select>
                      <select multiple></select><select size="4"></select>
                    </form></html>
                """))
                page.goto("http://127.0.0.1/display")
                self.assertEqual(page.locator("select").evaluate_all(
                    "els => els.map(e => getComputedStyle(e).appearance)"),
                    ["base-select", "auto", "auto"])
                page.locator("[name=resolution]").click()
                option = page.locator("option[value='640']")
                self.assertTrue(option.is_visible())
                option.click(timeout=2000)
                self.assertEqual(page.locator("form").get_attribute("data-saved"), "640")
            finally:
                browser.close()


class LauncherTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.path = Path(self.tmp.name) / "launcher.json"
        self.page = b'<script src="original"></script>'
        self.snapshot = MagicMock(return_value=b"<button><img>Story</button>")
        self.launcher = Launcher(self.page, self.snapshot, lambda: 37, lambda: 42, Preferences(self.path))

    def test_overview_and_options(self):
        self.assertEqual(self.launcher.dispatch(HOME)[2], self.page)
        self.assertEqual(self.launcher.dispatch(HOME + "overview")[2], self.snapshot.return_value)
        self.snapshot.return_value = b"<button><img>New save</button>"
        self.assertEqual(self.launcher.dispatch(HOME + "overview")[2], self.snapshot.return_value)
        state = json.loads(self.launcher.dispatch(HOME + "state")[2])
        self.assertEqual((state["overview"], state["saveBytes"]), ("37", 42))
        self.assertTrue(state["running"] and state["deployed"])
        self.assertEqual(self.launcher.dispatch("/mods")[0], 404)

    def test_local_preferences(self):
        path = HOME + "preferences"
        self.assertEqual(self.launcher.dispatch(path, "POST", b'{"theme":"dark","newDesign":false}')[0], 200)
        again = Launcher(self.page, self.snapshot, lambda: 7, lambda: 0, Preferences(self.path))
        for data in [b'{"theme":"unknown"}', b'{"newDesign":0}', b'{"serverHost":"other"}', b'[]', b'x']:
            self.assertEqual(again.dispatch(path, "POST", data)[0], 400)
        settings = json.loads(again.dispatch(path)[2])
        self.assertEqual(settings["theme"], "dark")
        self.assertIs(settings["newDesign"], False)
        self.assertEqual(settings["serverHost"], "")
        self.assertEqual(json.loads(self.path.read_bytes()), Preferences.SAVED | {"theme": "dark", "newDesign": False})

    def test_loopback_session(self):
        session = {"url": "http://127.0.0.1:31555", "token": "a1" * 24, "archive": 44887}
        self.path.write_text(json.dumps(session))
        main, token, archive = view.resident_session(self.path)
        self.assertEqual((main, token, archive), (31555, session["token"], 44887))
        for patch_ in [{"url": "http://host:31555"}, {"url": "http://127.0.0.1:31555/path"},
                       {"token": ""}, {"archive": main}, {"archive": True}, {"archive": 66000}]:
            self.path.write_text(json.dumps(session | patch_))
            with self.assertRaises(ValueError):
                view.resident_session(self.path)
        self.assertTrue(view.route_allowed(f"http://127.0.0.1:{archive}/costumes", main, archive))
        self.assertFalse(view.route_allowed(f"http://127.0.0.1:{main + 1}/costumes", main, archive))

    @patch.object(view.http.client, "HTTPConnection")
    def test_only_static_files_are_cached(self, conn):
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w") as z:
            z.writestr("css/forms.css", b"form{}")
            z.writestr("js/display.js", b"save()")
            z.writestr("index.html", b"old")
            z.writestr("../index.js", b"bad")
        response = conn.return_value.getresponse.return_value
        response.status = 200
        prefix = "/ui/" + "ab" * 8
        response.getheader.return_value = prefix
        response.read.return_value = buf.getvalue()
        cached = view.preload_web(31111, "token")
        self.assertEqual({k: v[1] for k, v in cached.items()},
                         {prefix + "/static/css/forms.css": b"form{}", prefix + "/static/js/display.js": b"save()"})
        response.status = 403
        self.assertEqual(view.preload_web(31111, "token"), {})
        response.status = 200
        response.read.return_value = b"truncated"
        self.assertEqual(view.preload_web(31111, "token"), {})

    def test_original_page_requests_use_resident_server(self):
        browser = MagicMock()
        with patch.object(view.WebView, "open_home"):
            app = view.WebView(browser, 31111, None, "cd" * 24, 42222)
        for path in [view.OVERVIEW, HOME + "overview", "/", "/display", "/mods", "/users/42"]:
            route = MagicMock()
            route.request.url = app.origin + path
            app.route(route)
            route.continue_.assert_called_once()
            route.fulfill.assert_not_called()
        route = MagicMock()
        route.request.url = app.origin + view.TO_GAME
        app.route(route)
        self.assertTrue(app.closing)
        route.continue_.assert_not_called()

    def test_pipelined_frames_acknowledge_all_images_and_keep_taps(self):
        browser = MagicMock()
        page = browser.new_context.return_value.new_page.return_value
        page.screenshot.return_value = b"initial"
        with patch.object(view.WebView, "open_home"):
            app = view.WebView(browser, 31111, None, "cd" * 24, 42222)

        def image(session_id, content):
            app.frame({"data": base64.b64encode(content), "sessionId": session_id})

        acks = []

        def send(method, args):
            if method == "Page.startScreencast":
                image(10, b"old")
                image(11, b"latest")
            elif method == "Page.screencastFrameAck":
                acks.append(args["sessionId"])
                if args["sessionId"] == 11:
                    # A callback during an acknowledgement belongs to the next batch.
                    image(12, b"latest")

        app.cdp.send.side_effect = send
        # The guest can request the next frame before decoding the previous
        # one. Intervening input-only packets must never receive a reply.
        guest, host = socket.socketpair()
        with guest, host:
            guest.settimeout(2)
            host.settimeout(2)
            flags = [0, 1 | view.INPUT_ONLY, view.INPUT_ONLY, 0, 0, 0x8000]
            guest.sendall(b"".join(view.INPUT.pack(120, 40, 0, f) for f in flags))
            app.run(host)
            host.shutdown(socket.SHUT_WR)
            for expected in (b"initial", b"latest", b""):
                size, = view.SIZE.unpack(view.read_exact(guest, view.SIZE.size))
                self.assertEqual(size, len(expected))
                self.assertEqual(view.read_exact(guest, size), expected)
            self.assertEqual(guest.recv(1), b"")

        self.assertEqual(acks, [10, 11, 12])
        page.mouse.down.assert_called_once_with()
        page.mouse.up.assert_called_once_with()
        page.wait_for_timeout.assert_not_called()
