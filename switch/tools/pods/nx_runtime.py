"""Run Pod Programs on the Switch, with only an authenticated loopback listener."""
from __future__ import annotations

import asyncio
import json
import os
import secrets
import selectors
import socket
import threading
from pathlib import Path
from urllib.parse import urlsplit

import android_runtime
from fastapi.responses import RedirectResponse, Response
from launcher import HOME, IN_GAME, TO_GAME, Launcher, Preferences, render_launcher
from nx_update import Updates
from starlette.requests import Request
from uvicorn import Config, Server


class WebSelector(selectors.PollSelector):
    """Ryujinx waits about 50 ms even for poll(0). Run queued callbacks first.

    In particular, a single ASGI request can enqueue dozens of callbacks.
    A finite budget prevents a busy script from starving the next request.
    Keep waits bounded because the self-pipe shares the BSD service.
    """

    pending = 0

    def select(self, timeout=None):
        if timeout == 0 and self.pending < 64:
            self.pending += 1
            return []
        self.pending = 0
        return super().select(0.025 if timeout is None else min(timeout, 0.025))


def listener():
    sock = socket.socket()
    sock.bind(("127.0.0.1", 0))
    sock.listen(32)
    sock.setblocking(False)
    return sock, "http://127.0.0.1:" + str(sock.getsockname()[1])


def server(app):
    # The console socket stack can leave a reused idle connection waiting
    # until h11's five second keep-alive timer. Loopback handshakes are cheap.
    return Server(Config(app, timeout_keep_alive=0, headers=[("Connection", "close")], loop="asyncio", http="h11", ws="none", lifespan="off",
                         access_log=False, log_config=None, proxy_headers=False, server_header=False))


def install_launcher(app, launcher, archive=None, quit_game=None):
    async def dispatch(request: Request):
        path = request.url.path
        if path == HOME + "exit" and request.method == "POST" and request.query_params.get("confirm") == "game":
            if quit_game is not None:
                quit_game()
                return Response(status_code=204)
        if path.startswith(HOME + "open/"):
            target = path.removeprefix(HOME + "open")
            if target.startswith("//") or "\\" in target or ".." in target or urlsplit(target).netloc:
                return Response(status_code=400)
            return RedirectResponse(target, status_code=303)
        body = await request.body()
        if path in (HOME + "update", HOME + "install-update"):
            # These wait for the network. Keep the other pages responsive.
            code, mime, data = await asyncio.to_thread(launcher.dispatch, path, request.method, body)
        else:
            code, mime, data = launcher.dispatch(path, request.method, body)
        return Response(data, status_code=code, headers={"Content-Type": mime, "Cache-Control": "no-store"})

    async def home(request):
        return RedirectResponse(IN_GAME, status_code=303)

    async def close(request):
        return Response(status_code=204)

    async def open_archive(request):
        if archive is None:
            return Response(status_code=503)
        return RedirectResponse(archive(request.url.path.removeprefix("/bunker/archive")), status_code=303)

    app.add_route(HOME + "{path:path}", dispatch, methods=["GET", "POST"])
    app.add_route("/bunker/close", home, methods=["GET"])
    app.add_route("/bunker/desktop-overview", home, methods=["GET"])
    app.add_route(TO_GAME, close, methods=["GET"])
    app.add_route("/bunker/archive", open_archive, methods=["GET"])
    app.add_route("/bunker/archive/{path:path}", open_archive, methods=["GET"])


def loop():
    return asyncio.SelectorEventLoop(WebSelector())

class Native:
    """Translate SD paths into the server's confined virtual filesystem."""

    def __init__(self, bridge):
        self.bridge = bridge
        root, assets, self.emulator = bridge.paths()
        self.root, self.revision = Path(root), Path(assets)
        os.environ["HOME"] = root
        self.data = self.root / "data"
        self.game = self.root / "game"
        self.snapshot_path = self.data / "pods-read.db"
        self.generation = None
        self.home_cache = None
        self.snapshot_lock = threading.Lock()

    def path(self, value):
        path = Path(value)
        if ".." in path.parts:
            raise ValueError("Invalid path")
        for root, prefix in ((self.revision, "/game/assets/revisions/0"), (self.root, "/")):
            if path.is_relative_to(root):
                return str(Path(prefix) / path.relative_to(root))
        raise ValueError("Path outside the game folder")

    def call(self, op, **args):
        return self.bridge.call(json.dumps(dict(op=op, **args)).encode())

    def edit(self, data, assets, payload):
        request = json.loads(payload)
        request["backup_dir"] = self.path(self.data / "backups")
        return self.call("edit", payload=json.dumps(request))

    def convert(self, op, **params):
        return self.call(op, **{key: self.path(val) if key != "size" else int(val) for key, val in params.items()})

    def converters(self):
        return {
            "decode": lambda bundle, target, size: self.convert("texture", bundle=bundle, target=target, size=size),
            "sound": lambda bundle, target: self.convert("audio", bundle=bundle, target=target),
            "model": lambda actor, target: self.convert("model", actor=actor, target=target),
            "motion": lambda clip, actor, target: self.convert("motion", clip=clip, actor=actor, target=target),
            "scenario": lambda folder, target: self.convert("scenario", folder=folder, target=target),
        }

    def snapshot(self):
        with self.snapshot_lock:
            generation = self.bridge.revision()
            if self.generation != generation:
                self.call("snapshot")
                self.generation = generation

    def pause(self):
        try:
            self.call("pause")
        except RuntimeError as exc:
            return str(exc)
        self.config.GAME_DB_PATH = self.data / "game.db"
        return ""

    def resume(self, title=True):
        self.config.GAME_DB_PATH = self.snapshot_path
        self.generation = None
        try:
            self.call("resume", title=bool(title))
            self.snapshot()
        except RuntimeError as exc:
            return str(exc)
        return ""

    def configure(self):
        from archive import regions

        regions.set_revision_root(self.game, self.revision)
        android_runtime.game_live = lambda: True
        android_runtime.close_game = lambda: "This operation requires closing the game."
        android_runtime.pause_game = self.pause
        android_runtime.resume_game = self.resume
        android_runtime.TEXTURE = self.converters()["decode"]
        android_runtime.WORLD_MAP = lambda bundle, target: self.convert("worldmap", bundle=bundle, target=target)
        android_runtime.PACKS = lambda request: json.loads(self.call("packs", payload=json.dumps(request)))
        def report(message):
            self.bridge.phase(2 if message == android_runtime.t("pods.runtime.preparing_names") else 1)

        self.config = android_runtime.configure(self.data, self.game, self.data, self.edit, report)
        from lunar_base.web.services import backup_service
        from nx_save import install_restore

        install_restore(self.config, backup_service, android_runtime.database_uri, android_runtime.t)
        self.config.REVISIONS_DIR = self.revision.parent
        # Use the same read-only archive as the Go server for campaign art.
        self.config.NOTICE_PACK = Path("romfs:/notices.zip")
        self.config.GAME_DB_PATH = self.snapshot_path
        # Bunker's upstream desktop bytecode cache is on a writable disk.
        # Only the app packaged in this NRO may supply executable code.
        import bunker_text
        bunker_text.keep_compiled(Path("romfs:/app/pods-templates"), read_only=True)
        # One app process owns these directories. The same catalog and item
        # names as on mobile are built once, then keyed by master/list hashes.
        android_runtime.prepare_data(single_process=True)
        self.bridge.phase(0)
        # Lunar Base imports these from the tools directory that configure()
        # adds to sys.path. Frozen modules instead have their package names.
        import sys
        from tools import dump_masterdata, extract_names
        sys.modules.setdefault("extract_names", extract_names)
        sys.modules.setdefault("dump_masterdata", dump_masterdata)
        import android_display
        android_display.PLATFORM = "switch"
        android_display.DEFAULTS = android_display.defaults(android_display.PLATFORM)
        android_display.DEFAULTS["fps"] = "60" if self.bridge.high_fps() else "30"

    def size(self):
        return (self.data / "game.db").stat().st_size

    def log(self):
        # Never display account, API, browser session or identity material.
        # The Switch's service log shares a file with the game.
        try:
            with (self.root / "debug.log").open("rb") as stream:
                stream.seek(max(0, stream.seek(0, 2) - 262144))
                data = stream.read(262144)
        except OSError:
            return b""
        return b"\n".join(line[:512] for line in data.splitlines()
                          if line.startswith((b"[package] ", b"[bunker] ", b"[update] ", b"[maxwell] ")))

    def home(self):
        # The whole document, including original images, links and scripts.
        # Never use a document across a new save, game edit or theme change.
        revision = self.bridge.revision()
        if self.home_cache is None or self.home_cache[0] != revision:
            self.home_cache = revision, self.call("home").encode()
        return self.home_cache[1]


class Entry:
    """The web applet cannot inject headers. Exchange a one-use entry URL
    for Bunker's normal local cookies before handing off to the original app.
    """

    def __init__(self, app, origin, token, bridge):
        self.app, self.host, self.token, self.bridge = app, urlsplit(origin).netloc, token, bridge

    async def __call__(self, scope, receive, send):
        path = scope.get("path", "")
        if scope.get("type") != "http" or not path.startswith("/bunker/entry/"):
            return await self.app(scope, receive, send)
        request = Request(scope)
        key = path.removeprefix("/bunker/entry/")
        if (scope["method"] != "GET" or request.headers.get("host") != self.host or
                len(key) != 48 or not key.isascii() or not self.bridge.admit(key)):
            return await Response(status_code=403)(scope, receive, send)
        response = RedirectResponse(IN_GAME, status_code=303,
                                    headers={"Cache-Control": "no-store", "Referrer-Policy": "no-referrer"})
        for name in ("lunar_tools", "lunar_archive"):
            response.set_cookie(name, self.token, httponly=True, samesite="strict")
        return await response(scope, receive, send)


def application(native, origin, archive, token, updates):
    import android_archive
    from external_mods import pages

    app = android_runtime.create_app(token, origin)
    app.state.desktop_pods = True
    app.state.desktop_controller = "switch"
    pages.install(app, native.data, "android")
    rom = Path("romfs:/")
    version = (rom / "bunker.txt").read_text().strip().removeprefix("Bunker ")
    page = render_launcher(rom, version, (rom / "player.txt").read_text().strip())
    launcher = Launcher(page, native.home, native.bridge.revision, native.size, updates.preferences,
                        native.root / "archive/archive.db", native.log, updates)
    app.state.game_guard.register_safe_paths(HOME + "preferences", HOME + "exit", HOME + "install-update")
    install_launcher(app, launcher, lambda path: archive + "/" + path.lstrip("/"), native.bridge.quit_game)

    @app.middleware("http")
    async def update_snapshot(request, call_next):
        path = request.url.path
        owns = secrets.compare_digest(request.cookies.get("lunar_tools", "").encode(), token.encode())
        if owns and (path == "/" or path.startswith("/users/")):
            await asyncio.to_thread(native.snapshot)
        response = await call_next(request)
        if owns and request.method not in ("GET", "HEAD") and response.status_code < 400:
            native.home_cache = None
        return response

    if native.emulator:
        @app.get("/bunker/web.zip")
        async def web_assets():
            return Response((rom / "web.zip").read_bytes(), media_type="application/zip",
                            headers={"X-Static-Prefix": app.state.static_prefix})

    archive_app = android_archive.create_app(native.game, native.root / "archive", token, archive, native.converters())
    archive_app.state.summon_list = native.data / "summon-list.json"
    return Entry(app, origin, token, native.bridge), archive_app


async def serve(native, updates):
    sock, origin = listener()
    second, archive = listener()
    token = secrets.token_hex(24)
    pods, index = application(native, origin, archive, token, updates)
    web, media = server(pods), server(index)
    session = native.root / "bunker-site.json"

    async def supervise():
        from read_ahead import wait_for_services, warm_archive

        # Overview and the first save snapshot both use the Go service.
        # Advertising the site earlier can leave repeated page requests
        # waiting for its command queue throughout a cold start.
        if not await wait_for_services(native.bridge, web, media):
            web.should_exit = media.should_exit = True
            return
        port = sock.getsockname()[1]
        other = second.getsockname()[1]
        if native.emulator:
            session.unlink(missing_ok=True)
            tmp = session.with_suffix(".tmp")
            revision = native.bridge.revision()
            tmp.write_text(json.dumps(dict(url=origin, archive=other, token=token, revision=revision)), encoding="ascii")
            tmp.replace(session)
        native.bridge.ready(port, other)
        updates.services.set()
        # Reuse Bunker's normal startup read-ahead for templates, language
        # packs and content while the game is still at the splash screen.
        import bunker_warm

        running = asyncio.get_running_loop()

        def archive_home():
            # Use the existing ASGI app and loop, without routing a request from
            # the Switch to its own BSD socket. This callback runs in bunker-warm.
            if not native.bridge.stopping():
                job = warm_archive(native.root / "archive/archive.db", index, other, token)
                asyncio.run_coroutine_threadsafe(job, running).result(timeout=45)

        bunker_warm.also(archive_home)
        bunker_warm.start(native.config)
        # Prepare the read-only DB during boot. On a first installation Go
        # may still be creating the save. The first editor retries if needed.
        try:
            await asyncio.to_thread(native.snapshot)
        except RuntimeError:
            pass
        while not native.bridge.stopping():
            await asyncio.sleep(0.5)
            if native.emulator and revision != native.bridge.revision():
                revision = native.bridge.revision()
                tmp.write_text(json.dumps(dict(url=origin, archive=other, token=token, revision=revision)), encoding="ascii")
                tmp.replace(session)
        web.should_exit = media.should_exit = True

    try:
        await asyncio.gather(web.serve(sockets=[sock]), media.serve(sockets=[second]), supervise())
    finally:
        if native.emulator:
            session.unlink(missing_ok=True)
        sock.close()
        second.close()


def main():
    import _nxpods

    native = Native(_nxpods)
    # Check for a new release while the game data loads.
    updates = Updates(_nxpods, Path("romfs:/"), Preferences(native.data / "launcher.json"), log=_nxpods.log)
    updates.start()
    try:
        native.configure()
        with asyncio.Runner(loop_factory=loop) as runner:
            runner.run(serve(native, updates))
    finally:
        updates.close()
