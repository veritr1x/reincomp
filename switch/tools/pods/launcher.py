"""Host the same in-game launcher as the desktop player.

The overview is always the HTML document produced by mobile.LauncherHome.
The surrounding page, including System, Options, theme and navigation, comes
from player/native/resource-setup.html. Only host state is supplied here.
"""
from __future__ import annotations

import json
import threading
from pathlib import Path


HOME = "/bunker/launcher/"
IN_GAME = HOME + "?game=1"
TO_GAME = "/bunker/desktop-toggle"


def render_launcher(native: Path, version: str, player: str) -> bytes:
    import bunker_text
    from jinja2 import Environment, FileSystemLoader, select_autoescape

    templates = Environment(loader=FileSystemLoader(native), autoescape=select_autoescape())
    bunker_text.install(templates)
    template = templates.get_template("resource-setup.html")
    page = template.render(version=version, reincomp=player, linux=False, platform="Nintendo Switch",
                           managed_updates="Replace the NRO to update")
    return page.encode("utf-8")


class Preferences:
    """data/launcher.json, shared by the launcher page and the updater."""

    SAVED = {"theme": "light", "newDesign": True, "updates": True, "autoInstall": False, "skipped": "", "install": ""}
    # The updater records the version to install on the next start itself.
    PAGE = frozenset(SAVED) - {"install"}

    def __init__(self, path=None):
        self.path, self.lock = path, threading.Lock()
        self.values = dict(self.SAVED)
        if path is not None:
            try:
                saved = json.loads(path.read_bytes())
                self.values = self.merged({k: v for k, v in saved.items() if k in self.SAVED})
            except (ValueError, OSError, AttributeError):
                pass

    def __getitem__(self, name):
        return self.values[name]

    def merged(self, values):
        if not isinstance(values, dict) or values.keys() - self.SAVED.keys():
            raise ValueError("The server and files are set by the running game.")
        for name, value in values.items():
            if type(value) is not type(self.SAVED[name]) or (isinstance(value, str) and len(value) > 32):
                raise ValueError(f"Invalid {name} preference")
        if values.get("theme", "light") not in ("dark", "light", "system"):
            raise ValueError("Invalid theme")
        return self.values | values

    def change(self, values):
        with self.lock:
            result = self.merged(values)
            if self.path is not None:
                temp = self.path.with_suffix(".tmp")
                temp.write_text(json.dumps(result), encoding="utf-8")
                temp.replace(self.path)
            self.values = result


class Launcher:
    def __init__(self, page, snapshot, revision, size, preferences=None, archive=None, log=None, updates=None):
        self.page = page
        self.snapshot = snapshot
        self.revision = revision
        self.size = size
        self.preferences = preferences or Preferences()
        self.archive = archive
        self.log = log
        # None in an emulator build, which has no published player to update to.
        self.updates = updates if updates is not None and updates.enabled else None

    def settings(self):
        values = {name: self.preferences[name] for name in Preferences.PAGE}
        values |= {"serverHost": "", "assetPort": 40080, "managed": self.updates is None}
        return values if self.updates else values | {"updates": False, "autoInstall": False}

    def change(self, values):
        if not isinstance(values, dict) or values.keys() - Preferences.PAGE:
            raise ValueError("The server and files are set by the running game.")
        self.preferences.change(values)

    def dispatch(self, path, method="GET", body=b""):
        if path == HOME + "preferences" and method == "POST":
            try:
                self.change(json.loads(body))
            except (ValueError, OSError) as err:
                return 400, "text/plain", str(err).encode()
        elif path == HOME + "install-update" and method == "POST" and self.updates:
            try:
                self.updates.install_next()
            except (ValueError, OSError) as err:
                return 409, "text/plain", str(err).encode()
            return 204, "text/plain", b""
        elif method != "GET":
            return 409, "text/plain", b"This action is unavailable while the game is running."
        if path == HOME:
            return 200, "text/html; charset=utf-8", self.page
        if path == HOME + "overview":
            return 200, "text/html; charset=utf-8", self.snapshot()
        if path == HOME + "log" and self.log:
            return 200, "text/plain; charset=utf-8", self.log()
        if path == HOME + "update" and self.updates:
            try:
                return 200, "application/json", json.dumps(self.updates.describe()).encode()
            except OSError as err:
                return 503, "text/plain", str(err).encode()
        if path == HOME + "state":
            try:
                archive_size = self.archive.stat().st_size if self.archive else 0
            except OSError:
                archive_size = 0
            state = {
                "ready": True, "busy": False, "services": True, "running": True, "deployed": True,
                "saveBytes": self.size(), "archiveBytes": archive_size, "message": "", "left": "",
                "theme": self.preferences["theme"], "overview": str(self.revision()),
                "portableUpdate": self.updates is not None,
            }
            return 200, "application/json", json.dumps(state).encode()
        if path == HOME + "preferences":
            return 200, "application/json", json.dumps(self.settings()).encode()
        return 404, "text/plain", b"Unknown launcher request"
