"""Host-only regression tests. Run with python -m unittest discover -s switch/tools/tests."""

import contextlib
import io
import socket
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import MagicMock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import bunker_view as view
import frame_times


class PresentationTests(unittest.TestCase):
    def setUp(self):
        self.lines = [
            "noise\n", "[present] n=77 swaps=1 ms=1.3\n",
            "[present] n=121 swaps=120 ms=2000 fps=60 p50=16 p95=17 p99=19 max=20 over20=0\n",
            "prefix [present] n=241 swaps=120 ms=3000 fps=40 p50=21 p95=31 p99=40 max=44 over20=91\n",
            "[present] n=361 swaps=120 ms=nan p50=1 p95=2 p99=3 max=4 over20=0\n",
        ]

    def test_weighted_rate_and_hitches(self):
        stats = frame_times.summarize(list(frame_times.windows(self.lines)))
        self.assertEqual((stats["start"], stats["end"], stats["swaps"]), (1, 241, 240))
        self.assertEqual((stats["fps"], stats["min_window_fps"]), (48, 40))
        self.assertEqual((stats["max_window_p95"], stats["max_ms"], stats["over20"]), (31, 44, 91))

    def test_window_gaps_and_restarts_are_errors(self):
        rows = list(frame_times.windows(self.lines))
        for broken in ([], rows[::-1], rows * 2, [rows[0], dict(rows[1], n=361)]):
            with self.assertRaises(ValueError):
                frame_times.summarize(broken)


class BrowserTests(unittest.TestCase):
    def test_limits(self):
        self.assertTrue(view.route_allowed("http://127.0.0.1:38090/controller", 38090))
        self.assertTrue(view.route_allowed("http://127.0.0.1:38091/", 38090))
        for url in ("http://127.0.0.1:38003/", "https://127.0.0.1:38090/", "file:///profile",
                    "http://127.0.0.1:38090@example.org/", "http://[", "http://127.0.0.1:x/"):
            self.assertFalse(view.route_allowed(url, 38090))

    def test_partial_packet(self):
        sock = MagicMock()
        sock.recv.side_effect = [b"NX", b"U", b"I", b""]
        self.assertEqual(view.read_exact(sock, 4), b"NXUI")
        with self.assertRaises(EOFError):
            view.read_exact(sock, 1)

    @patch.object(view.subprocess, "check_output")
    def test_launcher_snapshot_changes_with_save(self, run):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            helper = root / "archive-media"
            data = view.Overview(helper, root, root, root)
            run.return_value = b"bunker-home bunker-status"
            self.assertEqual(data.render(), data.render())
            self.assertEqual(run.call_count, 1)
            self.assertEqual(run.call_args.args[0], [str(helper), "launcher-home", *([directory] * 3)])
            (root / "game.db-wal").write_bytes(b"updated")
            run.return_value += b" 2"
            self.assertEqual(data.render(), run.return_value)
            self.assertEqual(run.call_count, 2)

    def test_view_handshake_home_keyboard_and_duplicate_frame(self):
        browser = MagicMock()
        context = browser.new_context.return_value
        page = context.new_page.return_value
        page.screenshot.return_value = b"image"
        origin = "http://127.0.0.1:38090"
        peer, client = socket.socketpair()
        with peer, client, patch.object(view.time, "sleep"), contextlib.redirect_stdout(io.StringIO()):
            for sock in (peer, client):
                sock.settimeout(2)
            text = "星".encode()
            client.sendall(view.INPUT.pack(31, 42, 100, 1 | 64) + struct.pack("!H", len(text)) + text
                           + view.INPUT.pack(32, 43, 0, 32) + view.INPUT.pack(0, 0, 0, 0x8000))
            view.session(peer, browser, 38090, MagicMock())
            self.assertEqual(view.read_exact(client, 13), view.SIZE.pack(5) + b"image" + view.SIZE.pack(0))
        self.assertEqual([call.args[0] for call in page.goto.call_args_list], [origin + view.OVERVIEW] * 2)
        page.mouse.down.assert_called_once()
        page.mouse.up.assert_called_once()
        page.mouse.wheel.assert_called_once_with(0, 100)
        page.keyboard.insert_text.assert_called_once_with("星")
        context.close.assert_called_once()

    def test_input_can_arrive_during_a_frame(self):
        browser = MagicMock()
        context = browser.new_context.return_value
        page = context.new_page.return_value
        page.screenshot.return_value = b"image"
        peer, client = socket.socketpair()
        with peer, client:
            for sock in (peer, client):
                sock.settimeout(1)
            client.sendall(view.INPUT.pack(50, 50, 0, view.INPUT_ONLY | 1)
                           + view.INPUT.pack(50, 50, 0, view.INPUT_ONLY)
                           + view.INPUT.pack(50, 50, 0, 0)
                           + view.INPUT.pack(0, 0, 0, 0x8000))
            view.session(peer, browser, 38090, MagicMock())
            self.assertEqual(view.read_exact(client, 9), view.SIZE.pack(5) + b"image")
        page.mouse.down.assert_called_once()
        page.mouse.up.assert_called_once()

    def test_older_frames_are_dropped_but_acknowledged(self):
        view_page = view.WebView(MagicMock(), 38090, MagicMock())
        view_page.frame({"sessionId": 1, "data": "YQ=="})
        view_page.frame({"sessionId": 2, "data": "Yg=="})
        self.assertEqual(view_page.image, b"b")
        self.assertEqual(view_page.acks, [1, 2])
        view_page.cdp.send.assert_not_called()

    def test_bad_events_close_the_browser_context(self):
        for packet in (view.INPUT.pack(1280, 20, 0, 0), view.INPUT.pack(1, 1, -1441, 0),
                       view.INPUT.pack(20, 30, 0, 64) + struct.pack("!H", 513)):
            browser = MagicMock()
            peer, client = socket.socketpair()
            with peer, client, contextlib.redirect_stdout(io.StringIO()):
                peer.settimeout(1)
                client.sendall(packet)
                with self.assertRaises(ValueError):
                    view.session(peer, browser, 38090, MagicMock())
            browser.new_context.return_value.close.assert_called_once()


if __name__ == "__main__":
    unittest.main()
