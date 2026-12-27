"""Render Bunker's own Pod Programs directory for the offline player."""
from __future__ import annotations

import argparse
import json
from pathlib import Path

from jinja2 import DictLoader, Environment, select_autoescape


def render(bunker: Path) -> str:
    template = bunker / "overlays/python/web/templates/index.html"
    words = json.loads((bunker / "app/bunker_en.json").read_text(encoding="utf-8"))
    # Reuse the upstream grid and link names. Some desktop actions require
    # the local game server to be stopped. Describe what is available now.
    for key, caption in {
        "patcher": "Current event schedule",
        "backups": "Local saves and backups",
        "display": "Frame counter and effects",
        "controller": "Button guide and cursor speed",
        "language": "Regional edition",
        "textures": "Installed game assets",
        "gacha": "Current summons",
        "mods": "Battle settings",
        "gift": "Check your inbox",
        "decks": "Active team and power",
        "users": "Active player and collection",
        "items": "Balances and materials",
        "costumes": "Collection and levels",
        "weapons": "Collection and levels",
        "upgrades": "Companion levels",
        "memoirs": "Collection and levels",
        "story_jump": "Current chapter and quests",
        "missions": "Daily and overall progress",
    }.items():
        words[f"pods.home.{key}_about"] = caption
    env = Environment(
        autoescape=select_autoescape(["html"]),
        loader=DictLoader({
            "base.html": "{% block content %}{% endblock %}",
            "_info.html": "{% macro info(text) %}{% endmacro %}",
            "index.html": template.read_text(encoding="utf-8"),
        }),
    )
    content = env.get_template("index.html").render(
        t=lambda key, **values: words[key].format(**values), request=None, game_db_exists=True,
    )
    grid = content[content.index('<div class="tool-grid"'):content.rindex("</div>") + 6]
    style = Path(__file__).with_name("browser").joinpath("pod.css").read_text(encoding="utf-8")
    return (f'<!doctype html><html lang="en"><head><meta charset="utf-8"><style>{style}</style></head>'
            f'<body><header><a href="/overview">‹ Overview</a><strong>{words["pods.menu.title"]}</strong></header>'
            f'{grid}<footer>Bunker · Nintendo Switch</footer></body></html>')


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("bunker", type=Path)
    ap.add_argument("output", type=Path)
    options = ap.parse_args()
    options.output.write_text(render(options.bunker), encoding="utf-8", newline="\n")
