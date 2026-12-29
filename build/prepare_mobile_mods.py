"""Validate shared Bunker support for both mobile packages."""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys

from native_release import (NATIVE, PAGES, add_mod_pages, controller_patch, prepare_archive_3d, prepare_content,
                            prepare_display, prepare_native_movement, require_shared, verify_bunker)


def stage_mobile_movement(bunker):
    """Android and iOS build the same movement code from Bunker's native/input folder."""
    prepare_native_movement(bunker / "app", bunker / "translations/bunker/en.json")
    cpp = bunker / "native/input"
    bridge = cpp / "pad-native-game.h"
    source = bridge.read_text(encoding="utf-8")
    if "using desktop_move::configure;" not in source:
        controller_patch(cpp, "mobile-movement.patch")
    if (NATIVE / "desktop-move.h").read_bytes() != (cpp / "desktop-move.h").read_bytes():
        shutil.copyfile(NATIVE / "desktop-move.h", cpp / "desktop-move.h")


def stage_mobile_archive(bunker):
    """Update both phone builds at their source and flag generated files that need a refresh."""
    app = bunker / "app"
    overlays = bunker / "overlays"
    prepare_archive_3d(app)
    require_shared(app, "archive/static/programme.js")
    for original, generated, paths in (
            (overlays / "python/web", app / PAGES, ("static/js/content.js", "templates/patcher.html",
             "templates/_panels.html", "static/css/run-timeline.css", "static/js/run-timeline.js")),
            (overlays / "server/mobile/unityasset", bunker / "server/mobile/unityasset",
             ("model.go", "animation.go", "actor_sources.go", "humanoid.go"))):
        for path in paths:
            if not (generated / path).is_file() or (generated / path).read_bytes() != (original / path).read_bytes():
                return True
    return False


def stage_mobile_favorites(bunker):
    """Use the same Unity button on both phones and Android's existing per-tab pins."""
    ui = bunker / "native/ui"
    if not (ui / "summon_favorite.h").is_file():
        controller_patch(ui, "summon-favorite.patch")
    java = bunker / "android/app/src/main/java/org/veritr1x/bunker"
    if "static int favorite(" not in (java / "GameFilter.java").read_text(encoding="utf-8"):
        controller_patch(java, "summon-favorite-android.patch")


def stage_mobile_notifications(bunker):
    """Backport the switch to the pinned phone sources before Bunker generates the pages."""
    controller = bunker / "native/input/controller_actions.c"
    if "hide_sale_notifications" not in controller.read_text(encoding="utf-8"):
        controller_patch(controller.parent, "sale-notifications.patch")
    if "hideSaleNotifications" not in (bunker / "app/android_mods.py").read_text(encoding="utf-8"):
        # The desktop patch targets a packaged app. Editing generated mobile files directly
        # would cause Bunker's next prepare.py to reject them as local changes.
        controller_patch(bunker, "sale-notifications-ui.patch", {
            "android_mods.py": "app/android_mods.py",
            "bunker_en.json": "translations/bunker/en.json",
            "lunar_base/web/templates/mods.html": "overlays/python/web/templates/mods.html",
        })
    outputs = (bunker / "app" / PAGES / "templates/mods.html", bunker / "app/bunker_en.json")
    return any(not page.is_file() or "hide_sale_notifications" not in page.read_text(encoding="utf-8")
               for page in outputs)


def prepare(bunker):
    verify_bunker(bunker)
    app = bunker / "app"
    require_shared(bunker, "native/external-program.h", "native/host/fields/game_vm.h", "native/input/mobile-pad.h",
                   "native/ui/in_game_filter.h", "app/external_mods/bundles.py")
    refresh = stage_mobile_notifications(bunker)
    prepare_display(app, bunker / "translations/bunker/en.json")
    refresh = refresh or "pods.display.option.fps_45" not in (app / "bunker_en.json").read_text(encoding="utf-8")
    stage_mobile_favorites(bunker)
    if stage_mobile_archive(bunker) or refresh:
        subprocess.run([sys.executable, "-X", "utf8", "scripts/prepare.py"], cwd=bunker, check=True)
    stage_mobile_movement(bunker)
    prepare_content(app)
    add_mod_pages(app)
    require_shared(bunker / "server", "mobile/multiplayer.go", "mobile/add_players.go")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bunker", type=Path, help="prepared Bunker source directory to validate")
    prepare(parser.parse_args().bunker.resolve())
