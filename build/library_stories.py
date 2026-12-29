"""Stage the Library switch for players built with the pinned Bunker pages."""
from pathlib import Path

MOD_PAGE = "lunar_base/web/templates/mods.html"
SWITCH = '    "unlockAllStories": "unlock_all_stories",\n'
LABELS = '''  "pods.mods.mod.unlock_all_stories": "Unlock All Stories",
  "pods.mods.mod.unlock_all_stories_info": "Read main, character, event and extra stories in the Library, including Hidden Stories. This leaves quests, rewards and mission progress unchanged. Restart the game after changing this setting.",
'''
CONTROL = '''    {% if group == "world" %}
    <label class="choice"><input type="checkbox" name="unlockAllStories"{% if "unlock_all_stories" in startup %} checked{% endif %}><span><strong>{{ t("pods.mods.mod.unlock_all_stories") }}</strong>{{ info(t("pods.mods.mod.unlock_all_stories_info")) }}</span></label>
    {% endif %}
'''
EDITS = {
    "android_mods.py": ('    "hideRoulette": "hide_roulette",', SWITCH),
    "bunker_en.json": ('  "pods.mods.mod.free_hidden_stories":', LABELS),
    MOD_PAGE: ('    {% for key, kind, title, what in mods %}', CONTROL),
}


def library_page(name, source):
    """Use the same input for the Switch's compiled templates and web files."""
    if name not in EDITS or b'unlock_all_stories' in source:
        return source
    anchor, addition = (part.encode() for part in EDITS[name])
    if source.count(anchor) != 1:
        raise ValueError(f"Check the Library switch location in {name}")
    if b'\r\n' in source:
        addition = addition.replace(b'\n', b'\r\n')
    return source.replace(anchor, addition + anchor)


def prepare_library_pages(app: Path, mobile=False):
    for name in EDITS:
        path = app / name
        if mobile and name == MOD_PAGE:
            path = app.parent / 'overlays/python/web/templates/mods.html'
        if mobile and name == "bunker_en.json":
            path = app.parent / 'translations/bunker/en.json'
        source = path.read_bytes()
        updated = library_page(name, source)
        if updated != source:
            path.write_bytes(updated)
