/* nier_bunker_nx.h -- Bunker's game patches in the Switch loader (nier_bunker_nx.c). */
#ifndef NIER_BUNKER_NX_H
#define NIER_BUNKER_NX_H
#include "rd_game.h"
/* Snapshot the settings once. Returns the required window height before EGL starts. */
int nier_bunker_read_display(void);
/* Apply after libil2cpp is mapped and before the engine starts. */
void nier_bunker_patches_apply(void);
void nier_bunker_init_followers(void);
void nier_bunker_init_formatters(void);
int bunker_nx_page(void *klass, void *summons, void *quests, void **result);
int bunker_nx_indicators(void *type, void **result);
int bunker_nx_controls(const char *name, void *type, void **result);

/* Where Bunker's settings files live (battle_mods.conf, free_cam.conf, ...). */
#ifdef NIER_STANDALONE
#define NIER_BUNKER_FOLDER RD_GAME_HOME "/data"
#else
#define NIER_BUNKER_FOLDER RD_GAME_HOME "/bunker"
#endif

/* Open the web Overview on the game thread, intercept its input, and draw
 * just before EGL swaps. These are no-ops in a build without Bunker. */
#include <stdint.h>
void nier_bunker_open(void);
int  nier_bunker_input(uint64_t held, float dx, float dy, float scroll);
void nier_bunker_draw(void);
#endif
