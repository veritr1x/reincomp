"""Render Bunker's Overview, Pod Programs and Archive for the Switch loader.

Run beside scripts/serve.py, using Python with Playwright and Chromium installed.
Only authenticated clients can drive this dedicated browser. It has no user
profile, downloads, or general address bar. Use a trusted network for a console.
"""

from __future__ import annotations

import argparse
import hmac
import ipaddress
import secrets
import socket
import struct
import subprocess
import time
from dataclasses import dataclass, field
from pathlib import Path
from urllib.parse import urlsplit


INPUT = struct.Struct("!HHhH")
SIZE = struct.Struct("!I")
WIDTH, HEIGHT = 1280, 720
MAX_IMAGE = 2 * 1024 * 1024
MAGIC = b"NXUI1 "
END = 0xFFFFFFFF
LOCAL = END - 1
OVERVIEW = "/bunker/switch-overview"
SNAPSHOT = "/bunker/switch-snapshot"


@dataclass
class Overview:
    """Use the desktop launcher's renderer, including live save data and art."""

    helper: Path
    data: Path
    assets: Path
    tools: Path
    _revision: tuple | None = field(init=False, repr=False, default=None)
    _page: bytes = field(init=False, repr=False, default=b"")

    def render(self) -> bytes:
        paths = (
            self.data / "game.db", self.data / "game.db-wal", self.data / "calendar.json",
            self.tools / "patcher/active.json", self.assets / "translation/active.json", self.helper,
        )
        revision = []
        for path in paths:
            try:
                info = path.stat()
                revision.append((info.st_mtime_ns, info.st_size))
            except FileNotFoundError:
                revision.append(None)
        if self._revision != tuple(revision):
            page = subprocess.check_output(
                [str(self.helper), "launcher-home", str(self.data), str(self.assets), str(self.tools)],
                timeout=10, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            )
            if b"bunker-home" not in page or b"bunker-status" not in page:
                raise ValueError("This archive-media build does not support Bunker Overview")
            self._page = page
            self._revision = tuple(revision)
        return self._page


def read_exact(peer: socket.socket, n: int) -> bytes:
    data = bytearray()
    while len(data) < n:
        chunk = peer.recv(n - len(data))
        if not chunk:
            raise EOFError
        data.extend(chunk)
    return bytes(data)


def route_allowed(url: str, port: int) -> bool:
    """The web app and Archive are on adjacent loopback ports."""
    try:
        parts = urlsplit(url)
        return (
            parts.scheme == "http"
            and parts.hostname == "127.0.0.1"
            and parts.port in (port, port + 1)
            and not parts.username
            and not parts.password
        )
    except ValueError:
        return False


def session(peer: socket.socket, browser, port: int, overview: Overview) -> None:
    origin = f"http://127.0.0.1:{port}"
    home = origin + OVERVIEW
    shell = Path(__file__).with_name("bunker_overview.html").read_bytes()
    context = browser.new_context(
        viewport={"width": WIDTH, "height": HEIGHT},
        accept_downloads=False,
        service_workers="block",
    )
    try:
        closing = 0
        return_home = False

        def route(request):
            nonlocal closing, return_home
            url = request.request.url
            if not route_allowed(url, port):
                request.abort()
                return
            path = urlsplit(url).path
            if url == home:
                request.fulfill(content_type="text/html; charset=utf-8", body=shell)
            elif url == origin + SNAPSHOT:
                request.fulfill(content_type="text/html; charset=utf-8", body=overview.render())
            elif path in ("/bunker/desktop-toggle", "/bunker/switch-settings"):
                closing = LOCAL if path.endswith("switch-settings") else END
                request.fulfill(status=204)
            elif path == "/bunker/close":
                # Match BunkerView on the desktop. Closing a program takes
                # the player back to Overview. Return to Game closes the view.
                return_home = True
                request.fulfill(status=204)
            else:
                request.continue_()

        context.route("**/*", route)
        page = context.new_page()
        page.set_default_timeout(6000)
        # Keep links in this one view. Bunker also links to its Archive.
        page.add_init_script("""document.addEventListener("click", event => {
            const link = event.target.closest?.("a[target=_blank]");
            if (link) link.target = "_self";
        }, true);""")
        def open_home():
            page.goto(home, wait_until="domcontentloaded", timeout=11000)
            page.wait_for_selector("html[data-ready=true]", state="attached")
            print("Opened Bunker Overview", flush=True)

        open_home()
        previous = None
        pressed = False
        position = None
        while True:
            x, y, wheel, flags = INPUT.unpack(read_exact(peer, INPUT.size))
            if flags & 0x8000:
                return
            if x >= WIDTH or y >= HEIGHT or abs(wheel) > 1440 or flags & ~127:
                raise ValueError("Invalid controller packet")
            started = time.monotonic()
            if (x, y) != position:
                page.mouse.move(x, y)
                position = (x, y)
            if bool(flags & 1) != pressed:
                pressed = not pressed
                if pressed:
                    page.mouse.down()
                else:
                    page.mouse.up()
            if wheel:
                page.mouse.wheel(0, wheel)
            for bit, key in ((2, "Escape"), (4, "Tab"), (8, "Shift+Tab"), (16, "Enter")):
                if flags & bit:
                    page.keyboard.press(key)
            if flags & 32 or return_home:
                return_home = False
                open_home()
            if flags & 64:
                length, = struct.unpack("!H", read_exact(peer, 2))
                if length > 512:
                    raise ValueError("Text exceeds the keyboard limit")
                text = read_exact(peer, length).decode("utf-8")
                field = page.locator("input:focus, textarea:focus, [contenteditable=true]:focus")
                if field.count() and field.is_editable():
                    page.keyboard.press("Control+a")
                    if text:
                        page.keyboard.insert_text(text)
                    else:
                        page.keyboard.press("Backspace")
            if closing:
                peer.sendall(SIZE.pack(closing))
                return
            image = page.screenshot(type="jpeg", quality=87, timeout=5000)
            if len(image) > MAX_IMAGE:
                raise ValueError("View exceeds the loader's frame limit")
            if image == previous:
                peer.sendall(SIZE.pack(0))
            else:
                peer.sendall(SIZE.pack(len(image)) + image)
                previous = image
            # The console draws the pointer locally. Avoid encoding at game frame rate.
            time.sleep(max(0, 1 / 12 - (time.monotonic() - started)))
    finally:
        context.close()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sd", type=Path, required=True, help="the SD card's switch/nier_nx folder")
    parser.add_argument("--archive-media", type=Path, required=True, help="the desktop player's archive-media helper")
    parser.add_argument("--data", type=Path, required=True, help="the same save folder as serve.py --data")
    parser.add_argument("--assets", type=Path, required=True, help="the same game assets as serve.py --assets")
    parser.add_argument("--tools", type=Path, help="the same folder as serve.py --tools")
    parser.add_argument("--pods", type=int, default=38090, help="Pod Programs port on this computer")
    parser.add_argument("--port", type=int, default=38092, help="TCP port for this view")
    parser.add_argument("--bind", default="127.0.0.1", help="loopback, or a specific trusted LAN IPv4 address")
    args = parser.parse_args()
    host = ipaddress.IPv4Address(args.bind)
    if not host.is_private or host.is_unspecified or host.is_link_local or host.is_reserved:
        parser.error("--bind must name loopback or a private LAN interface")
    if not args.sd.is_dir() or not 1 <= args.port <= 65535 or not 1 <= args.pods <= 65534:
        parser.error("Check the SD folder and port numbers")
    if not args.archive_media.is_file() or not args.data.is_dir() or not args.assets.is_dir():
        parser.error("Check the archive-media helper, server data and assets")
    overview = Overview(args.archive_media.resolve(), args.data, args.assets, args.tools or args.data.parent / "pod-programs")
    overview.render()  # verify the helper before advertising a working endpoint
    from playwright.sync_api import Error, sync_playwright

    config = args.sd / "bunker-view.txt"
    secret = secrets.token_hex(16)
    with socket.socket() as listener, sync_playwright() as driver:
        listener.bind((str(host), args.port))
        listener.listen(1)
        browser = driver.chromium.launch(headless=True)
        settings = f"{host} {args.port} {secret}\n"
        temp = config.with_suffix(".tmp")
        temp.write_text(settings, encoding="ascii")
        temp.replace(config)
        print(f"Switch view ready on {host} port {args.port}", flush=True)
        try:
            while True:
                peer, _ = listener.accept()
                with peer:
                    try:
                        peer.settimeout(3)
                        peer.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                        expected = MAGIC + secret.encode("ascii")
                        if not hmac.compare_digest(read_exact(peer, len(expected)), expected):
                            continue
                        peer.settimeout(15)
                        session(peer, browser, args.pods, overview)
                    except (EOFError, ConnectionResetError, ConnectionAbortedError, BrokenPipeError):
                        pass
                    except (Error, OSError, ValueError, subprocess.SubprocessError) as exc:
                        print(f"View ended ({type(exc).__name__})", flush=True)
        except KeyboardInterrupt:
            pass
        finally:
            browser.close()
            if config.exists() and config.read_text(encoding="ascii") == settings:
                config.unlink()


if __name__ == "__main__":
    main()
