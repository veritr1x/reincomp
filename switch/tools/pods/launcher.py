"""Host the same in-game launcher as the desktop player.

The overview is always the HTML document produced by mobile.LauncherHome.
The surrounding page, including System, Options, theme and navigation, comes
from player/native/resource-setup.html. Only host state is supplied here.
"""
from __future__ import annotations

import json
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


class Launcher:
    def __init__(self, page, snapshot, revision, size, preferences=None, archive=None, log=None):
        self.page = page
        self.snapshot = snapshot
        self.revision = revision
        self.size = size
        self.path = preferences
        self.archive = archive
        self.log = log
        self.preferences = {
            "theme": "light", "newDesign": True, "serverHost": "", "assetPort": 40080,
            "updates": False, "managed": True, "autoInstall": False,
        }
        if self.path is not None:
            try:
                self.change(json.loads(self.path.read_bytes()), save=False)
            except (ValueError, OSError):
                pass

    def change(self, values, save=True):
        if not isinstance(values, dict) or values.keys() - {"theme", "newDesign"}:
            raise ValueError("The server and files are set by the running game.")
        if "theme" in values and values["theme"] not in ("dark", "light", "system"):
            raise ValueError("Invalid theme")
        if "newDesign" in values and not isinstance(values["newDesign"], bool):
            raise ValueError("Invalid design preference")
        result = self.preferences | values
        if save and self.path is not None:
            temp = self.path.with_suffix(".tmp")
            temp.write_text(json.dumps({k: result[k] for k in ("theme", "newDesign")}), encoding="utf-8")
            temp.replace(self.path)
        self.preferences = result

    def dispatch(self, path, method="GET", body=b""):
        if path == HOME + "preferences" and method == "POST":
            try:
                self.change(json.loads(body))
            except (ValueError, OSError) as err:
                return 400, "text/plain", str(err).encode()
        elif method != "GET":
            return 409, "text/plain", b"This action is unavailable while the game is running."
        if path == HOME:
            return 200, "text/html; charset=utf-8", self.page
        if path == HOME + "overview":
            return 200, "text/html; charset=utf-8", self.snapshot()
        if path == HOME + "log" and self.log:
            return 200, "text/plain; charset=utf-8", self.log()
        if path == HOME + "state":
            try:
                archive_size = self.archive.stat().st_size if self.archive else 0
            except OSError:
                archive_size = 0
            state = {
                "ready": True, "busy": False, "services": True, "running": True, "deployed": True,
                "saveBytes": self.size(), "archiveBytes": archive_size, "message": "", "left": "",
                "theme": self.preferences["theme"], "overview": str(self.revision()),
            }
            return 200, "application/json", json.dumps(state).encode()
        if path == HOME + "preferences":
            return 200, "application/json", json.dumps(self.preferences).encode()
        return 404, "text/plain", b"Unknown launcher request"
