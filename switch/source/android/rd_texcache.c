/* rd_texcache.c -- see rd_texcache.h. MIT (see LICENSE). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "config.h"
#include "rd_texcache.h"
#include "util.h"

#define DATA_PATH  RD_GAME_HOME "/texcache-v1.bin"
#define INDEX_PATH RD_GAME_HOME "/texcache-v1.idx"

/* One picture, as it is in the index file. */
typedef struct {
  uint64_t key, offset;
  uint32_t size, fmt, w, h;
} entry;

static int g_state;                 /* 0 not opened yet, 1 ready, -1 off or failed */
static FILE *g_data, *g_index;
static uint64_t g_data_end;         /* length of the data file */
static entry *g_table;              /* open addressing; size == 0 marks a free slot */
static size_t g_cap, g_count;
static uint32_t g_hits, g_stored;

uint64_t rd_texcache_hash(const void *data, size_t n) {
  const uint8_t *p = data;
  uint64_t h = 0x9E3779B97F4A7C15ull ^ (uint64_t)n;
  for (; n >= 8; n -= 8, p += 8) {
    uint64_t v;
    memcpy(&v, p, 8);
    h = (h ^ v) * 0xFF51AFD7ED558CCDull;
    h ^= h >> 32;
  }
  uint64_t tail = 0;
  memcpy(&tail, p, n);
  h = (h ^ tail) * 0xC4CEB9FE1A85EC53ull;
  return h ^ (h >> 33);
}

static entry *slot(const entry *e) {
  size_t i = (size_t)(e->key * 0x9E3779B97F4A7C15ull >> 20) & (g_cap - 1);
  for (;; i = (i + 1) & (g_cap - 1)) {
    entry *s = &g_table[i];
    if (!s->size) return s;
    if (s->key == e->key && s->fmt == e->fmt && s->w == e->w && s->h == e->h) return s;
  }
}

/* Adds e to the table (a later entry for the same picture replaces the earlier one). */
static int insert(const entry *e) {
  if ((g_count + 1) * 2 > g_cap) {
    const size_t old_cap = g_cap;
    entry *old = g_table;
    g_cap = old_cap ? old_cap * 2 : 4096;
    g_table = calloc(g_cap, sizeof *g_table);
    if (!g_table) { g_table = old; g_cap = old_cap; return 0; }
    for (size_t i = 0; i < old_cap; i++)
      if (old[i].size) *slot(&old[i]) = old[i];
    free(old);
  }
  entry *s = slot(e);
  if (!s->size) g_count++;
  *s = *e;
  return 1;
}

static int ready(void) {
  if (g_state) return g_state > 0;
  g_state = -1;
  if (!config.texture_cache) return 0;
  g_data = fopen(DATA_PATH, "a+b");
  g_index = fopen(INDEX_PATH, "rb");
  if (!g_index) g_index = fopen(INDEX_PATH, "wb");     /* first run: an empty index */
  if (!g_data || !g_index) {
    debugPrintf("[texcache] off: cannot open %s\n", g_data ? INDEX_PATH : DATA_PATH);
    return 0;
  }
  fseek(g_data, 0, SEEK_END);
  g_data_end = (uint64_t)ftello(g_data);
  /* The index is written after the data, so a record that points past the end of the data
   * file (a run that stopped in between) is the only kind of damage; it is skipped. */
  entry e;
  size_t dropped = 0;
  while (fread(&e, sizeof e, 1, g_index) == 1) {
    if (!e.size || e.offset + e.size > g_data_end) { dropped++; continue; }
    if (!insert(&e)) break;
  }
  /* From here the index is only appended to. Its own stream, so that no record waits behind
   * an earlier read. */
  fclose(g_index);
  g_index = fopen(INDEX_PATH, "ab");
  if (!g_index) { debugPrintf("[texcache] off: cannot append to %s\n", INDEX_PATH); return 0; }
  debugPrintf("[texcache] %u pictures, %u MB on the card (%u records skipped)\n", (unsigned)g_count,
              (unsigned)(g_data_end >> 20), (unsigned)dropped);
  g_state = 1;
  return 1;
}

int rd_texcache_get(uint64_t key, uint32_t fmt, int w, int h, uint8_t *dst, size_t bytes) {
  if (!ready() || !g_cap) return 0;
  const entry want = { .key = key, .fmt = fmt, .w = (uint32_t)w, .h = (uint32_t)h };
  const entry *s = slot(&want);
  if (!s->size || s->size != bytes) return 0;
  if (fseeko(g_data, (off_t)s->offset, SEEK_SET) || fread(dst, 1, bytes, g_data) != bytes) return 0;
  g_hits++;
  return 1;
}

void rd_texcache_put(uint64_t key, uint32_t fmt, int w, int h, const uint8_t *data, size_t bytes) {
  if (!ready() || !bytes || bytes > UINT32_MAX || g_data_end + bytes > RD_TEXCACHE_MAX_BYTES) return;
  const entry e = { .key = key, .offset = g_data_end, .size = (uint32_t)bytes, .fmt = fmt,
                    .w = (uint32_t)w, .h = (uint32_t)h };
  /* "a+": every write goes to the end; the seek only separates it from an earlier read. */
  if (fseeko(g_data, 0, SEEK_END) || fwrite(data, 1, bytes, g_data) != bytes || fflush(g_data)) {
    debugPrintf("[texcache] write failed: no more pictures are stored this run\n");
    g_state = -1;
    return;
  }
  g_data_end += bytes;
  if (fwrite(&e, sizeof e, 1, g_index) != 1 || fflush(g_index)) { g_state = -1; return; }
  fsync(fileno(g_index));   /* the record reaches the card now, not when the game exits */
  if (insert(&e)) g_stored++;
}

void rd_texcache_stats(uint32_t *hits, uint32_t *stored) {
  *hits = g_hits;
  *stored = g_stored;
}
