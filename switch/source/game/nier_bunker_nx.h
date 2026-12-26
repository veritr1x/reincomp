/* nier_bunker_nx.h -- Bunker's game patches in the Switch loader (nier_bunker_nx.c). */
#ifndef NIER_BUNKER_NX_H
#define NIER_BUNKER_NX_H
/* Applies Bunker's patches to the loaded game library. Call once libil2cpp is mapped and
 * before the engine starts. Logs what did not apply. */
void nier_bunker_patches_apply(void);
#endif
