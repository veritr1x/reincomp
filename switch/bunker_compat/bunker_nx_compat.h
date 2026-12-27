/* Included ahead of every Bunker source built into the Switch loader (Makefile).
 *
 * Bunker saves a settings or live file by writing a temporary one and renaming it over the
 * old one. On the SD card's file system a rename onto an existing file fails, so rename()
 * in Bunker's code is one that removes the target first (nier_bunker_nx.c). */
#ifndef BUNKER_NX_COMPAT_H
#define BUNKER_NX_COMPAT_H
#include <stddef.h>
#include <stdio.h>
int bunker_nx_rename(const char *from, const char *to);
int bunker_nx_page(void *klass, void *summons, void *quests, void **result);
int bunker_nx_indicators(void *type, void **result);
#define rename bunker_nx_rename
#endif
