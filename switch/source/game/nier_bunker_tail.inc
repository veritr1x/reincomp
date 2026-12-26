
/* ---- appended by the Switch loader's Makefile (source/game/nier_bunker_tail.inc) ----
 * The Android launcher's calls (DisplayPatch.java) as one C function: where the settings
 * files live, then the patches. Returns "" or what went wrong. */
const char *bunker_nx_apply(const char *folder, int fps, int size, int effects_off);
const char *bunker_nx_apply(const char *folder, int fps, int size, int effects_off) {
    static char message[160], display_path[1024];
    snprintf(title_marker, sizeof title_marker, "%s/title.now", folder);
    bunker_select_directory(folder);
    snprintf(battle_mods_path, sizeof battle_mods_path, "%s/battle_mods.conf", folder);
    snprintf(display_path, sizeof display_path, "%s/display.conf", folder);
    return apply(fps, size, 0, 0, effects_off, 0, 0, display_path, message, sizeof message);
}
