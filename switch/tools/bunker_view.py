"""Render Bunker's existing Pod Programs pages for the Switch loader.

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
import time
from pathlib import Path
from urllib.parse import urlsplit


INPUT = struct.Struct("!HHhH")
SIZE = struct.Struct("!I")
WIDTH, HEIGHT = 1280, 720
MAX_IMAGE = 2 * 1024 * 1024
MAGIC = b"NXUI1 "
END = 0xFFFFFFFF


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


def session(peer: socket.socket, browser, port: int) -> None:
    home = f"http://127.0.0.1:{port}/"
    context = browser.new_context(
        viewport={"width": WIDTH, "height": HEIGHT},
        reduced_motion="reduce",
        accept_downloads=False,
        service_workers="block",
    )
    try:
        closing = False

        def route(request):
            nonlocal closing
            url = request.request.url
            if not route_allowed(url, port):
                request.abort()
            elif urlsplit(url).path == "/bunker/close":
                # Other Bunker clients catch this navigation in their webview.
                closing = True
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
        page.goto(home, wait_until="domcontentloaded")
        print("Opened", page.title(), flush=True)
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
            if flags & 32:
                page.goto(home, wait_until="domcontentloaded")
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
                peer.sendall(SIZE.pack(END))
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
    parser.add_argument("--pods", type=int, default=38090, help="Pod Programs port on this computer")
    parser.add_argument("--port", type=int, default=38092, help="TCP port for this view")
    parser.add_argument("--bind", default="127.0.0.1", help="loopback, or a specific trusted LAN IPv4 address")
    args = parser.parse_args()
    host = ipaddress.IPv4Address(args.bind)
    if not host.is_private or host.is_unspecified or host.is_link_local or host.is_reserved:
        parser.error("--bind must name loopback or a private LAN interface")
    if not args.sd.is_dir() or not 1 <= args.port <= 65535 or not 1 <= args.pods <= 65534:
        parser.error("Check the SD folder and port numbers")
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
                        session(peer, browser, args.pods)
                    except (EOFError, ConnectionResetError, ConnectionAbortedError, BrokenPipeError):
                        pass
                    except (Error, OSError, ValueError) as exc:
                        print(f"View ended ({type(exc).__name__})", flush=True)
        except KeyboardInterrupt:
            pass
        finally:
            browser.close()
            if config.exists() and config.read_text(encoding="ascii") == settings:
                config.unlink()


if __name__ == "__main__":
    main()
