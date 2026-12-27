/* nier_bunker_nx.h -- Bunker's game patches in the Switch loader (nier_bunker_nx.c). */
#ifndef NIER_BUNKER_NX_H
#define NIER_BUNKER_NX_H
/* Applies Bunker's patches to the loaded game library. Call once libil2cpp is mapped and
 * before the engine starts. Logs what did not apply. */
void nier_bunker_patches_apply(void);
void nier_bunker_init_followers(void);
int bunker_nx_page(void *klass, void *summons, void *quests, void **result);
int bunker_nx_indicators(void *type, void **result);
int bunker_nx_controls(const char *name, void *type, void **result);

/* Where Bunker's settings files live (battle_mods.conf, free_cam.conf, ...). */
#define NIER_BUNKER_FOLDER "sdmc:/switch/nier_nx/bunker"

/* The panel the game's Bunker button opens (nier_bunker_panel.c). Without Bunker's patches
 * built in these do nothing.
 *  open: from the button, on the engine's thread.
 *  pad:  once per input poll with the buttons held; 1 while the panel is open, and the
 *        game is then to get no buttons or sticks.
 *  draw: before the swap, with the engine's GL context current. */
#include <stdint.h>
void nier_bunker_panel_open(void);
int  nier_bunker_panel_pad(uint64_t held, float dx, float dy, float scroll);
void nier_bunker_panel_draw(void);
#endif
