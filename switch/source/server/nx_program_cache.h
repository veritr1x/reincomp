/* Only the boot thread updates the directory. At run time the directory
 * stays immutable and callers serialize file access. New entries publish
 * their bounded payload before the checked directory record. */
#ifndef NX_PROGRAM_CACHE_H
#define NX_PROGRAM_CACHE_H

#include "nx_program_index.h"
#include <stdio.h>
#include <stdlib.h>
#include <zlib.h>

#define NX_BINARY_SLOTS (NX_PROGRAM_LIMIT * 2)
#define NX_CACHE_MAX (1024u << 20)
#define NX_REJECTED UINT32_MAX

typedef struct {
  char magic[12], driver[68];
  uint8_t index[32];
  uint32_t count;
} NxCacheVersion;

typedef struct {
  uint8_t key[32];
  uint32_t format, offset, length, crc, check;
} NxProgramRecord;

typedef struct {
  FILE *file;
  NxProgramRecord *records;
  uint32_t *slots;
  uint32_t count, bytes, ready, refused;
} NxProgramCache;

_Static_assert(sizeof(NxCacheVersion) == 116 && sizeof(NxProgramRecord) == 52, "program cache layout");
_Static_assert((NX_BINARY_SLOTS & (NX_BINARY_SLOTS - 1)) == 0, "program cache slots");

static uint32_t nx_program_crc(const void *p, size_t n) { return crc32(0, p, n); }

static inline void nx_cache_close(NxProgramCache *c) {
  if (c->file) fclose(c->file);
  free(c->records);
  free(c->slots);
  memset(c, 0, sizeof *c);
}

static uint32_t *nx_cache_slot(const NxProgramCache *c, const uint8_t key[32]) {
  uint32_t at;
  memcpy(&at, key, sizeof at);
  for (;;) {
    uint32_t *slot = c->slots + (at++ & (NX_BINARY_SLOTS - 1));
    if (!*slot || !memcmp(c->records[*slot - 1].key, key, 32)) return slot;
  }
}

static int nx_cache_valid(const NxProgramCache *c, const NxProgramRecord *r) {
  if (!r->length || r->check != nx_program_crc(r, offsetof(NxProgramRecord, check))) return 0;
  if (r->length == NX_REJECTED) return 1;
  return r->length <= NX_PROGRAM_BYTES && r->offset >= sizeof(NxCacheVersion) + c->count * sizeof(NxProgramRecord) &&
         r->offset <= c->bytes && r->length <= c->bytes - r->offset;
}

static void nx_cache_index(NxProgramCache *c, uint32_t i) {
  if (c->records[i].length == NX_REJECTED) {
    c->refused++;
  } else {
    *nx_cache_slot(c, c->records[i].key) = i + 1;
    c->ready++;
  }
}

static int nx_cache_open(NxProgramCache *c, const char *path, const NxCacheVersion *identity) {
  NxCacheVersion version = *identity;
  uint32_t count = version.count;
  if (!count || count > NX_PROGRAM_LIMIT) return 0;
  c->records = calloc(count, sizeof(NxProgramRecord));
  c->slots = calloc(NX_BINARY_SLOTS, sizeof(uint32_t));
  if (!c->records || !c->slots) return 0;
  c->count = count;
  c->file = fopen(path, "r+b");
  if (c->file) {
    NxCacheVersion old;
    if (fread(&old, 1, sizeof old, c->file) == sizeof old && !memcmp(&old, &version, sizeof old) &&
        fread(c->records, sizeof(NxProgramRecord), count, c->file) == count && !fseek(c->file, 0, SEEK_END)) {
      long size = ftell(c->file);
      if (size >= 0 && (unsigned long)size <= NX_CACHE_MAX) {
        c->bytes = (uint32_t)size;
        for (uint32_t i = 0; i < count; i++) {
          if (nx_cache_valid(c, c->records + i)) nx_cache_index(c, i);
          else c->records[i].length = 0;
        }
        return 1;
      }
    }
    fclose(c->file);
    memset(c->records, 0, (size_t)count * sizeof(NxProgramRecord));
  }
  c->file = fopen(path, "w+b");
  c->bytes = sizeof version + count * sizeof(NxProgramRecord);
  return c->file && fwrite(&version, 1, sizeof version, c->file) == sizeof version &&
         fwrite(c->records, sizeof(NxProgramRecord), count, c->file) == count && !fflush(c->file);
}

/* Append the new payload before publishing its bounded directory entry.
 * A partial entry, truncated tail or changed driver is never a cache hit. */
static int nx_cache_save(NxProgramCache *c, uint32_t ordinal, NxProgramRecord *r, const void *binary) {
  if (ordinal >= c->count || c->records[ordinal].length) return 0;
  if (r->length != NX_REJECTED) {
    r->offset = c->bytes;
    if (!binary || !r->length || r->length > NX_PROGRAM_BYTES || r->length > NX_CACHE_MAX - c->bytes) return 0;
    r->crc = nx_program_crc(binary, r->length);
    if (fseek(c->file, r->offset, SEEK_SET) ||
        fwrite(binary, 1, r->length, c->file) != r->length) return 0;
    c->bytes += r->length;
  }
  r->check = nx_program_crc(r, offsetof(NxProgramRecord, check));
  if (fseek(c->file, sizeof(NxCacheVersion) + ordinal * sizeof(NxProgramRecord), SEEK_SET) ||
      fwrite(r, 1, sizeof *r, c->file) != sizeof *r || fflush(c->file)) return 0;
  c->records[ordinal] = *r;
  nx_cache_index(c, ordinal);
  return 1;
}

static int nx_cache_read(const NxProgramCache *c, const NxProgramRecord *r, void *out) {
  return r->length != NX_REJECTED && nx_cache_valid(c, r) && !fseek(c->file, r->offset, SEEK_SET) &&
         fread(out, 1, r->length, c->file) == r->length && nx_program_crc(out, r->length) == r->crc;
}

/* Mark the failed binary for recompilation on the next launch. */
static void nx_cache_invalidate(NxProgramCache *c, uint32_t ordinal) {
  if (ordinal >= c->count) return;
  uint32_t zero = 0;
  long at = sizeof(NxCacheVersion) + ordinal * sizeof(NxProgramRecord) + offsetof(NxProgramRecord, length);
  if (!fseek(c->file, at, SEEK_SET)) {
    fwrite(&zero, 1, sizeof zero, c->file);
    fflush(c->file);
  }
}
#endif
