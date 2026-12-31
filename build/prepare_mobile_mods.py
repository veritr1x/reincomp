"""Validate shared Bunker support for both mobile packages."""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys

from library_stories import MOD_PAGE, prepare_library_pages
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


def stage_mobile_filters(bunker):
    """Stage the summon heart and the Unity and Android filter buttons."""
    ui = bunker / "native/ui"
    if not (ui / "summon_favorite.h").is_file():
        controller_patch(ui, "summon-favorite.patch")
    if "_targetScaleRectTransform" not in (ui / "filter_unity.h").read_text(encoding="utf-8"):
        controller_patch(ui, "filter-buttons.patch")
    java = bunker / "android/app/src/main/java/org/veritr1x/bunker"
    source = (java / "GameFilter.java").read_text(encoding="utf-8")
    if "static int favorite(" not in source:
        controller_patch(java, "summon-favorite-android.patch")
    if "FilterTouch.attach(v,scale());" not in source:
        controller_patch(java, "filter-buttons-android.patch")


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


def stage_mobile_battle_mods(bunker):
    """Apply the same HUD and settings changes before generating the phone app."""
    battle = bunker / "native/battle"
    if "read_battle_preferences(" not in (battle / "battle_mods.c").read_text(encoding="utf-8"):
        controller_patch(battle, "battle-hud.patch")
    if "def save_battle_mods(" not in (bunker / "app/android_mods.py").read_text(encoding="utf-8"):
        controller_patch(bunker, "battle-mods-ui.patch", {
            "android_mods.py": "app/android_mods.py",
            "bunker_en.json": "translations/bunker/en.json",
            "lunar_base/web/": "overlays/python/web/",
        })
    outputs = (bunker / "app" / PAGES / "templates/mods.html", bunker / "app/bunker_en.json")
    return any(not page.is_file() or "pods.mods.mod.battle_mods" not in page.read_text(encoding="utf-8")
               for page in outputs)


def stage_mobile_library(bunker):
    """Keep the setting in Bunker's source so regenerating the app retains it."""
    app = bunker / "app"
    prepare_library_pages(app, mobile=True)
    native = bunker / "native"
    if "library_stories_apply(" not in (native / "display_patch.c").read_text(encoding="utf-8"):
        controller_patch(bunker, "library-stories-mobile.patch")
    header = "library-stories-arm.h"
    if not (native / header).is_file() or (native / header).read_bytes() != (NATIVE / header).read_bytes():
        shutil.copyfile(NATIVE / header, native / header)
    return any(not page.is_file() or b"unlock_all_stories" not in page.read_bytes()
               for page in (app / MOD_PAGE, app / "bunker_en.json"))


def prepare(bunker):
    verify_bunker(bunker)
    app = bunker / "app"
    require_shared(bunker, "native/external-program.h", "native/host/fields/game_vm.h", "native/input/mobile-pad.h",
                   "native/ui/in_game_filter.h", "app/external_mods/bundles.py")
    refresh = stage_mobile_notifications(bunker)
    refresh = stage_mobile_battle_mods(bunker) or refresh
    refresh = stage_mobile_library(bunker) or refresh
    prepare_display(app, bunker / "translations/bunker/en.json")
    refresh = refresh or "pods.display.option.fps_45" not in (app / "bunker_en.json").read_text(encoding="utf-8")
    stage_mobile_filters(bunker)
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
