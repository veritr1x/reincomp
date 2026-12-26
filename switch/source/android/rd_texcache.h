/* rd_texcache.h -- converted textures kept on the SD card (config.txt texture_cache).
 *
 * Converting an ASTC texture to DXT5 (rd_etc2bc_gl.c) costs far more than reading the result
 * back, so each converted picture is stored once and read on every later load. Two files in
 * the game's folder: texcache-v1.bin, the pictures one after another, and texcache-v1.idx,
 * one 32-byte record per picture. A picture is found by a hash of the data the engine
 * uploaded with its format and size, so a changed asset is simply a new entry; nothing goes
 * stale. The data file stops growing at RD_TEXCACHE_MAX_BYTES. Calls come from the one thread
 * that uploads textures. MIT (see LICENSE). */
#ifndef RD_TEXCACHE_H
#define RD_TEXCACHE_H

#include <stddef.h>
#include <stdint.h>

#define RD_TEXCACHE_MAX_BYTES  (2048ull << 20)   /* under FAT32's 4 GB file limit */
#define RD_TEXCACHE_MIN_PIXELS (64 * 64)         /* smaller pictures convert faster than they read */

/* 64-bit hash of n bytes. */
uint64_t rd_texcache_hash(const void *data, size_t n);

/* Reads the picture stored for (key, fmt, w, h) into dst when it has exactly `bytes` bytes.
 * Returns 1 when dst was filled. */
int rd_texcache_get(uint64_t key, uint32_t fmt, int w, int h, uint8_t *dst, size_t bytes);

/* Stores a converted picture. Quietly does nothing when the cache is off, full or broken. */
void rd_texcache_put(uint64_t key, uint32_t fmt, int w, int h, const uint8_t *data, size_t bytes);

/* Pictures read from and written to the cache so far. */
void rd_texcache_stats(uint32_t *hits, uint32_t *stored);

#endif
