/* Checked reader for the index built by build_shader_index.py. All disk
 * fields are little endian. The NRO contains ranges, never shader text. */
#ifndef NX_PROGRAM_INDEX_H
#define NX_PROGRAM_INDEX_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define NX_PLAN_LIMIT (2u << 20)
#define NX_PROGRAM_LIMIT 32768u
#define NX_PROGRAM_BYTES (2u << 20)
#define NX_SHADER_TEXT_LIMIT (256u << 10)

typedef struct {
  const uint8_t *cursor;
  size_t left;
  uint32_t programs, groups;
} NxProgramIndex;

typedef struct {
  uint16_t request, count;
  uint32_t size, expanded, crc, tier;
} NxProgramBlock;

typedef struct {
  uint32_t first, length, fragment, fragment_length, attributes;
} NxProgramRange;

_Static_assert(sizeof(NxProgramBlock) == 20 && sizeof(NxProgramRange) == 20, "index layout");

static inline int nx_index_open(NxProgramIndex *it, const void *data, size_t size) {
  if (!data || size < 16 || size > NX_PLAN_LIMIT || memcmp(data, "NXGLES01", 8)) return 0;
  const uint8_t *bytes = data;
  memcpy(&it->programs, bytes + 8, 4);
  memcpy(&it->groups, bytes + 12, 4);
  it->cursor = bytes + 16;
  it->left = size - 16;
  return it->programs && it->programs <= NX_PROGRAM_LIMIT && it->groups && it->groups <= it->programs;
}

static inline int nx_index_next(NxProgramIndex *it, NxProgramBlock *block, const uint8_t **request,
                                const uint8_t **ranges) {
  if (!it->groups || it->left < sizeof *block) return 0;
  memcpy(block, it->cursor, sizeof *block);
  size_t step = sizeof *block + block->request + (size_t)block->count * sizeof(NxProgramRange);
  if (!block->request || block->request > 1024 || !block->count || block->count > it->programs ||
      !block->size || block->size > (2u << 20) || block->expanded > (32u << 20) ||
      block->tier > 4 || step > it->left) return 0;
  *request = it->cursor + sizeof *block;
  *ranges = *request + block->request;
  it->cursor += step;
  it->left -= step;
  it->programs -= block->count;
  it->groups--;
  return it->groups || (!it->left && !it->programs);
}

static inline int nx_program_range(const uint8_t *raw, const NxProgramBlock *block, NxProgramRange *range) {
  uint32_t bytes = block->expanded ? block->expanded : block->size;
  memcpy(range, raw, sizeof *range);
  if (range->first >= bytes || !range->length || range->length > NX_SHADER_TEXT_LIMIT ||
      range->length > bytes - range->first || range->attributes >= 512) return 0;
  if (!block->expanded)
    return !range->fragment && !range->fragment_length && !range->attributes;
  return range->fragment >= range->first + range->length && range->fragment < bytes &&
         range->fragment_length && range->fragment_length <= NX_SHADER_TEXT_LIMIT &&
         range->fragment_length <= bytes - range->fragment;
}

#endif
