/* Bounded, append-only cache for the game's pre-relocation Maxwell shaders.
 * A record remains immutable for as long as Mesa might be reading it. */
#ifndef NX_SHADER_MAP_H
#define NX_SHADER_MAP_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <zlib.h>

#define NX_SHADER_LIMIT (16u * 1024u * 1024u)
#define NX_SHADER_RECORD_LIMIT (160u * 1024u)
#define NX_SHADER_SLOTS 8192u
#define NX_SHADER_ID_BYTES 64u

typedef struct {
  uint32_t size, checksum;
  uint8_t key[20];
} NxShaderEntry;

typedef struct {
  uint8_t *bytes;
  uint32_t used, count;
  uint32_t slot[NX_SHADER_SLOTS];
} NxShaderMap;

static inline uint32_t nx_shader_crc(const NxShaderEntry *entry) {
  return (uint32_t)crc32(0, entry->key, sizeof(entry->key) + entry->size);
}

/* Slots hold aligned byte offsets. Offset zero belongs to the version header. */
static inline uint32_t nx_shader_slot(const NxShaderMap *map, const uint8_t key[20]) {
  uint32_t index;
  memcpy(&index, key, sizeof(index));
  index &= NX_SHADER_SLOTS - 1;
  while (map->slot[index]) {
    const NxShaderEntry *entry = (const NxShaderEntry *)(map->bytes + map->slot[index]);
    if (!memcmp(key, entry->key, sizeof(entry->key))) break;
    index = (index + 1) & (NX_SHADER_SLOTS - 1);
  }
  return index;
}

static inline int nx_shader_record_valid(size_t size) {
  return size && !(size & 3) && size <= NX_SHADER_RECORD_LIMIT;
}

/* Keep a valid prefix after a power loss or a short SD write. A driver ID
 * change invalidates all entries, even when the token stream is unchanged. */
static inline void nx_shader_index(NxShaderMap *map, size_t length, const char *id) {
  memset(map->slot, 0, sizeof(map->slot));
  map->count = 0;
  map->used = NX_SHADER_ID_BYTES;
  if (length < NX_SHADER_ID_BYTES || length > NX_SHADER_LIMIT ||
      memcmp(map->bytes, id, NX_SHADER_ID_BYTES)) {
    memcpy(map->bytes, id, NX_SHADER_ID_BYTES);
    return;
  }
  while (length - map->used >= sizeof(NxShaderEntry) && map->count < NX_SHADER_SLOTS / 2) {
    const NxShaderEntry *entry = (const NxShaderEntry *)(map->bytes + map->used);
    if (!nx_shader_record_valid(entry->size) ||
        entry->size > length - map->used - sizeof(*entry) ||
        entry->checksum != nx_shader_crc(entry)) break;
    uint32_t slot = nx_shader_slot(map, entry->key);
    if (map->slot[slot]) break;
    map->slot[slot] = map->used;
    map->count++;
    map->used += sizeof(*entry) + entry->size;
  }
}

static inline int nx_shader_add(NxShaderMap *map, const uint8_t key[20],
                                const void *data, size_t size) {
  if (map->count >= NX_SHADER_SLOTS / 2 || !nx_shader_record_valid(size) ||
      sizeof(NxShaderEntry) + size > NX_SHADER_LIMIT - map->used) return 0;
  uint32_t slot = nx_shader_slot(map, key);
  if (map->slot[slot]) return 0;
  NxShaderEntry *entry = (NxShaderEntry *)(map->bytes + map->used);
  entry->size = (uint32_t)size;
  memcpy(entry->key, key, sizeof(entry->key));
  memcpy(entry + 1, data, size);
  entry->checksum = nx_shader_crc(entry);
  map->slot[slot] = map->used;
  map->count++;
  map->used += sizeof(*entry) + (uint32_t)size;
  return 1;
}

#endif
