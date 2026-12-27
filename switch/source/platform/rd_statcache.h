/* rd_statcache.h -- remembers what stat() said about the files of the game's download cache.
 *
 * Octo, the game's downloader, asks whether each file it has is still there, twice while the
 * game starts: about 18,000 stat() calls a pass with 13,000 files. libnx answers stat() by
 * opening the file, so a pass held the main thread for half a minute. Here the answer for a
 * path under RD_GAME_HOME/octo is kept in memory after the first time, and in one index file
 * (octo-stat-v1.idx in the game folder) between runs.
 *
 * It stays right because every change to the SD card passes libnx's fsFs* calls, which the
 * Makefile links through -Wl,--wrap: creating, deleting, renaming or opening a file to write
 * forgets its path, and a file being written is not remembered until it is closed. Only
 * paths that exist are kept. When the index is read, each folder of the cache is listed once
 * and paths whose folder is gone are dropped, so a cache folder cleared on a PC is noticed;
 * deleting the index is always safe.
 *
 * No host test: libnx FS wraps and newlib stat.
 * MIT (see LICENSE). */
#ifndef RD_STATCACHE_H
#define RD_STATCACHE_H

#include <sys/stat.h>

/* stat(), answered from memory for a remembered path of the download cache. */
int rd_statcache_stat(const char *path, struct stat *st);

/* Once a frame: writes the index when it has changed and the changes have settled.
 * With now != 0 it is written if it has changed at all (on the way out). */
void rd_statcache_tick(int now);

/* From the fsFsOpenFile wrap (rd_sdstat.c): a file opened to write is forgotten, and not
 * remembered again until that handle (an FsFile) is closed. */
void rd_statcache_opened(const char *path, unsigned mode, const void *file);

#endif
