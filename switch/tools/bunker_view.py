"""Render Bunker's Overview, Pod Programs and Archive for the Switch loader.

Use --resident for the emulator NRO, or run beside scripts/serve.py during
desktop development. Both modes use Python with Playwright and Chromium.
Only authenticated clients can drive this dedicated browser. It has no user
profile, downloads, or general address bar.
"""

from __future__ import annotations

import argparse
import base64
import hmac
import http.client
import io
import ipaddress
import json
import re
import secrets
import select
import socket
import struct
import subprocess
import sys
import time
import zipfile
import zlib
from dataclasses import dataclass, field
from pathlib import Path
from urllib.parse import urlsplit

from pods.launcher import HOME, IN_GAME, TO_GAME, Launcher, render_launcher


INPUT = struct.Struct("!HHhH")
SIZE = struct.Struct("!I")
WIDTH, HEIGHT = 1280, 720
MAX_IMAGE = 2 * 1024 * 1024
MAGIC = b"NXUI2 "
LEGACY_MAGIC = b"NXUI1 "
INPUT_ONLY = 0x100
END = 0xFFFFFFFF
OVERVIEW = IN_GAME

# A system select popup lives outside Chromium's page screencast. Ask the
# browser to paint its native picker in the page's top layer. Keep the real
# form elements, Bunker's arrow and all existing event handlers intact.
STREAM_PICKERS = """
if (CSS.supports("appearance: base-select")) {
    const sheet = new CSSStyleSheet();
    sheet.replaceSync(`
        @layer screencast {
            select:not([multiple]):is(:not([size]),[size="0"],[size="1"]),
            select:not([multiple]):is(:not([size]),[size="0"],[size="1"])::picker(select) {
                appearance: base-select !important;
            }
        }
        :root[data-design] select::picker-icon { display: none }
        :root[data-design] select::picker(select) {
            background: var(--sheet);
            border: 1px solid var(--line);
        }
        :root[data-design] select:open option { min-height: 36px; padding-inline: 10px }
        :root[data-design] select:open option:enabled:is(:focus, :hover) {
            background: var(--ink);
            color: var(--sheet);
        }
    `);
    document.adoptedStyleSheets.push(sheet);
}
"""


@dataclass
class Overview:
    """Use the desktop launcher's renderer, including live save data and art."""

    helper: Path
    data: Path
    assets: Path
    tools: Path
    _revision: tuple | None = field(init=False, repr=False, default=None)
    _page: bytes = field(init=False, repr=False, default=b"")

    def launcher(self):
        # The host and the NRO use the same player template. Derive the
        # catalogue location from the installation selected by the caller.
        native = Path(__file__).resolve().parents[2] / "player/native"
        pods = self.helper.parent.parent / "pods"
        version = (pods / "VERSION").read_text(encoding="utf-8").splitlines()[0].removeprefix("Bunker ")
        sys.path.insert(0, str(pods / "app"))
        try:
            page = render_launcher(native, version, "")
        finally:
            sys.path.pop(0)
        return Launcher(page, self.render, lambda: hash(self.revision()),
                        lambda: (self.data / "game.db").stat().st_size if (self.data / "game.db").is_file() else 0)

    def revision(self) -> tuple:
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
        return tuple(revision)

    def stale(self) -> bool:
        return self._revision != self.revision()

    def render(self) -> bytes:
        revision = self.revision()
        if self._revision != revision:
            page = subprocess.check_output(
                [str(self.helper), "launcher-home", str(self.data), str(self.assets), str(self.tools)],
                timeout=10, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            )
            if b"bunker-home" not in page or b"bunker-status" not in page:
                raise ValueError("This archive-media build does not support Bunker Overview")
            self._page = page
            self._revision = revision
        return self._page


def read_exact(peer: socket.socket, n: int) -> bytes:
    data = bytearray()
    while len(data) < n:
        chunk = peer.recv(n - len(data))
        if not chunk:
            raise EOFError
        data.extend(chunk)
    return bytes(data)


def route_allowed(url: str, port: int, archive_port: int | None = None) -> bool:
    """Use the two local app listeners. Only desktop development uses adjacent ports."""
    try:
        parts = urlsplit(url)
        return (
            parts.scheme == "http"
            and parts.hostname == "127.0.0.1"
            and parts.port in (port, archive_port if archive_port is not None else port + 1)
            and not parts.username
            and not parts.password
        )
    except ValueError:
        return False


def preload_web(port: int, token: str) -> dict[str, tuple[str, bytes]]:
    """Read the NRO's own static files in one request. No page, saved game
    or form response belongs in this cache. Never extract files to disk.
    """
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=8)
    types = {".css": "text/css; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".woff2": "font/woff2"}
    try:
        conn.request("GET", "/bunker/web.zip", headers={"Cookie": "lunar_tools=" + token})
        response = conn.getresponse()
        prefix = response.getheader("X-Static-Prefix", "")
        if response.status != 200 or not re.fullmatch(r"/ui/[0-9a-f]{16}", prefix):
            return {}
        data = response.read(4 * 1024 * 1024 + 1)
        if len(data) > 4 * 1024 * 1024:
            return {}
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            if sum(item.file_size for item in archive.infolist()) > 8 * 1024 * 1024:
                return {}
            entries = {}
            for item in archive.infolist():
                parts = item.filename.split("/")
                mime = types.get(Path(item.filename).suffix)
                if mime and all(re.fullmatch(r"[A-Za-z0-9_-][A-Za-z0-9_.-]*", name) for name in parts):
                    entries[prefix + "/static/" + item.filename] = mime, archive.read(item)
            return entries
    except (OSError, ValueError, RuntimeError, http.client.HTTPException, zipfile.BadZipFile, zlib.error):
        return {}
    finally:
        conn.close()


class WebView:
    """Prepare Overview while the player is in the game, off the input path."""

    def __init__(self, browser, port: int, overview: Overview | None, token: str | None = None,
                 archive_port: int | None = None, cache: dict | None = None):
        self.port = port
        self.overview = overview
        self.cache = cache or {}
        self.archive_port = archive_port if archive_port is not None else port + 1
        self.origin = f"http://127.0.0.1:{port}"
        self.home = self.origin + OVERVIEW
        self.launcher = overview.launcher() if overview is not None else None
        self.closing = self.return_home = False
        self.context = browser.new_context(
            viewport={"width": WIDTH, "height": HEIGHT},
            accept_downloads=False,
            service_workers="block",
        )
        try:
            if token:
                self.context.add_cookies([dict(name=name, value=token, url=self.origin + "/", httpOnly=True, sameSite="Strict")
                                          for name in ("lunar_tools", "lunar_archive")])
            self.context.route("**/*", self.route)
            self.page = self.context.new_page()
            self.page.set_default_timeout(6000)
            self.page.add_init_script(STREAM_PICKERS)
            self.page.add_init_script("""document.addEventListener("click", event => {
                const link = event.target.closest?.("a[target=_blank]");
                if (link) link.target = "_self";
            }, true);""")
            self.cdp = self.context.new_cdp_session(self.page)
            self.cdp.on("Page.screencastFrame", self.frame)
            self.image = None
            self.acks: list[int] = []
            self.refresh()
        except BaseException:
            self.context.close()
            raise

    def route(self, request):
        url = request.request.url
        if not route_allowed(url, self.port, self.archive_port):
            request.abort()
            return
        path = urlsplit(url).path
        if path in self.cache and request.request.method == "GET" and urlsplit(url).port == self.port:
            content_type, data = self.cache[path]
            request.fulfill(status=200, content_type=content_type, body=data)
        elif self.launcher and path.startswith(HOME):
            if path.startswith(HOME + "open/"):
                dest = path.removeprefix(HOME + "open")
                request.fulfill(status=303, headers={"Location": self.origin + dest}, body=b"")
                return
            code, content_type, data = self.launcher.dispatch(path, request.request.method, request.request.post_data_buffer or b"")
            request.fulfill(status=code, content_type=content_type, body=data)
        elif path == TO_GAME:
            self.closing = True
            request.fulfill(status=204)
        elif path == "/bunker/close":
            # Close in a program returns to Overview. Return to Game closes the view.
            self.return_home = True
            request.fulfill(status=204)
        else:
            request.continue_()

    def open_home(self):
        self.page.goto(self.home, wait_until="domcontentloaded", timeout=11000)
        self.page.wait_for_function("""() => {
            const frame = document.querySelector("iframe#overview");
            if (frame && !frame.hidden && frame.srcdoc) return true;
            return typeof settings !== "undefined" && settings && settings.newDesign === false &&
                !document.documentElement.classList.contains("starting");
        }""", timeout=16000)

    def refresh(self):
        self.open_home()
        # Keep the first frame ready without running a screencast when hidden.
        self.image = self.page.screenshot(type="jpeg", quality=87, timeout=5000, animations="disabled")

    def frame(self, event):
        # A late viewer needs only the newest composite, never a queue of old frames.
        self.image = base64.b64decode(event["data"])
        # Avoid making a nested synchronous request from a CDP callback.
        # Closing the page while a callback is suspended strands its reply.
        self.acks.append(event["sessionId"])

    def ack_frames(self):
        pending, self.acks = self.acks, []
        for session_id in pending:
            self.cdp.send("Page.screencastFrameAck", {"sessionId": session_id})

    def run(self, peer: socket.socket):
        page = self.page
        previous = None
        pressed = False
        position = None
        first = True
        while True:
            # Keep dispatching Chromium's route callbacks while the NRO is
            # consuming a frame. Otherwise a large Archive transfer can
            # stall both the input socket and its own pending web requests.
            deadline = time.monotonic() + 45
            while not select.select([peer], [], [], 0.001)[0]:
                if time.monotonic() >= deadline:
                    raise TimeoutError("Browser peer stalled")
                if self.acks:
                    self.ack_frames()
                else:
                    page.wait_for_timeout(3)
            x, y, wheel, flags = INPUT.unpack(read_exact(peer, INPUT.size))
            if flags & 0x8000:
                return
            if x >= WIDTH or y >= HEIGHT or abs(wheel) > 1440 or flags & ~(127 | INPUT_ONLY):
                raise ValueError("Invalid controller packet")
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
            if flags & 32 or self.return_home:
                self.return_home = False
                self.open_home()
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
            if flags & INPUT_ONLY:
                continue
            # Dispatch compositor events even with a stationary pointer. Returning a
            # zero-length reply lets the handheld send a new input immediately.
            if not first and self.image is None and not self.closing:
                page.wait_for_timeout(4)
            if self.closing:
                peer.sendall(SIZE.pack(END))
                return
            image, self.image = self.image, None
            if image and len(image) > MAX_IMAGE:
                raise ValueError("View exceeds the loader's frame limit")
            if not image or image == previous:
                peer.sendall(SIZE.pack(0))
            else:
                peer.sendall(SIZE.pack(len(image)) + image)
                previous = image
            if first:
                first = False
                self.cdp.send("Page.startScreencast", {
                    "format": "jpeg", "quality": 85, "maxWidth": WIDTH, "maxHeight": HEIGHT,
                    "everyNthFrame": 1,
                })
            else:
                # Acknowledgements can overlap the client's JPEG decode.
                self.ack_frames()


def session(peer: socket.socket, browser, port: int, overview: Overview | None, prepared: WebView | None = None) -> None:
    """One fresh context per opening. Never restore an unsaved form on reopen."""
    view = prepared or WebView(browser, port, overview)
    try:
        view.run(peer)
    finally:
        view.context.close()


def resident_session(path: Path) -> tuple[int, str, int]:
    """Only use ephemeral loopback listeners created by this NRO."""
    if path.stat().st_size > 1024:
        raise ValueError("Invalid web session")
    session = json.loads(path.read_bytes())
    if not isinstance(session, dict):
        raise ValueError("Invalid web session")
    port, token, archive = session.get("url"), session.get("token"), session.get("archive")
    if not isinstance(port, str) or not re.fullmatch(r"http://127\.0\.0\.1:[0-9]{1,5}", port):
        raise ValueError("Invalid web origin")
    number = urlsplit(port).port
    if (not number or type(archive) is not int or not 0 < archive <= 65535 or number == archive or
            not isinstance(token, str) or not re.fullmatch(r"[0-9a-f]{48}", token)):
        raise ValueError("Invalid web session")
    return number, token, archive


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sd", type=Path, required=True, help="the SD card's Switch game folder")
    parser.add_argument("--resident", action="store_true", help="display the standalone NRO's own web app on Ryujinx")
    parser.add_argument("--stop", type=Path, help="exit cleanly when this file appears")
    parser.add_argument("--archive-media", type=Path, help="the desktop player's archive-media helper")
    parser.add_argument("--data", type=Path, help="the same save folder as serve.py --data")
    parser.add_argument("--assets", type=Path, help="the same game assets as serve.py --assets")
    parser.add_argument("--tools", type=Path, help="the same folder as serve.py --tools")
    parser.add_argument("--pods", type=int, default=38090, help="Pod Programs port on this computer")
    parser.add_argument("--port", type=int, default=38092, help="TCP port for this view")
    parser.add_argument("--bind", default="127.0.0.1", help="loopback, or a specific trusted LAN IPv4 address")
    args = parser.parse_args()
    host = ipaddress.IPv4Address(args.bind)
    if not host.is_private or host.is_unspecified or host.is_link_local or host.is_reserved:
        parser.error("--bind must name loopback or a private LAN interface")
    if not args.sd.is_dir() or not 0 <= args.port <= 65535 or not 1 <= args.pods <= 65534:
        parser.error("Check the SD folder and port numbers")
    overview = None
    stop = lambda: args.stop and args.stop.exists()
    site = args.sd / "bunker-site.json"
    token = archive = None
    if args.resident:
        if str(host) != "127.0.0.1":
            parser.error("The emulator browser must stay on loopback")
        while not stop():
            try:
                args.pods, token, archive = resident_session(site)
                break
            except (OSError, ValueError):
                time.sleep(0.2)
        else:
            return
    else:
        if (not args.archive_media or not args.archive_media.is_file() or not args.data or not args.data.is_dir()
                or not args.assets or not args.assets.is_dir()):
            parser.error("Check the archive-media helper, server data and assets")
        overview = Overview(args.archive_media.resolve(), args.data, args.assets, args.tools or args.data.parent / "pod-programs")
        overview.render()  # verify the helper before advertising a working endpoint
    from playwright.sync_api import Error, sync_playwright

    config = args.sd / "bunker-view.txt"
    secret = secrets.token_hex(16)
    with socket.socket() as listener, sync_playwright() as driver:
        listener.bind((str(host), args.port))
        args.port = listener.getsockname()[1]
        listener.listen(1)
        # Headless Chromium defaults to software WebGL, which competes
        # with the emulator when Archive draws a model. Use the driver's
        # normal GPU selection and retain its built-in fallback.
        browser = driver.chromium.launch(headless=True, args=["--mute-audio", "--enable-gpu"])
        listener.settimeout(0.6)
        prepared = None
        settings = f"{host} {args.port} {secret}\n"
        temp = config.with_suffix(".tmp")
        marker = cache = cache_token = None
        try:
            while not stop():
                try:
                    if args.resident:
                        changed = site.stat().st_mtime_ns
                        if marker != changed:
                            args.pods, token, archive = resident_session(site)
                            marker = changed
                            if token != cache_token:
                                cache = preload_web(args.pods, token)
                                cache_token = token
                                print(f"Loaded {len(cache)} packaged web assets", flush=True)
                            if prepared is not None:
                                prepared.context.close()
                                prepared = None
                    if prepared is None:
                        prepared = WebView(browser, args.pods, overview, token, archive, cache)
                        if args.resident:
                            # Stop the launcher's polling timer during gameplay.
                            prepared.cdp.send("Page.setWebLifecycleState", {"state": "frozen"})
                        if not config.is_file() or config.read_text(encoding="ascii") != settings:
                            temp.write_text(settings, encoding="ascii")
                            temp.replace(config)
                            print(f"Switch view ready on {host} port {args.port}", flush=True)
                    elif overview and overview.stale():
                        prepared.refresh()
                except (Error, OSError, ValueError, subprocess.SubprocessError) as exc:
                    print(f"Overview not ready ({type(exc).__name__})", flush=True)
                    if prepared is not None:
                        prepared.context.close()
                        prepared = None
                    time.sleep(0.5)
                    continue
                try:
                    peer, _ = listener.accept()
                except TimeoutError:
                    continue
                with peer:
                    try:
                        peer.settimeout(3)
                        peer.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                        prefix = read_exact(peer, len(MAGIC))
                        if prefix not in (MAGIC, LEGACY_MAGIC):
                            continue
                        if not hmac.compare_digest(read_exact(peer, len(secret)), secret.encode("ascii")):
                            continue
                        peer.settimeout(45)
                        if args.resident:
                            prepared.cdp.send("Page.setWebLifecycleState", {"state": "active"})
                        active, prepared = prepared, None
                        session(peer, browser, args.pods, overview, active)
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
