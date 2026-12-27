/* Link Mesa's GM107 unsigned divider next to a fragment shader. Ryujinx
 * implements relative CAL but ignores JCAL to the separate builtin area.
 * Require the driver's exact relocation pair and a bounded, complete
 * target routine. Leave unrelated calls and shader data untouched. */
#ifndef NX_GM_BUILTIN_H
#define NX_GM_BUILTIN_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  uint32_t data, mask, offset;
  int8_t shift;
  uint8_t padding[3];
  uint32_t type;
} NxRelocEntry;

typedef struct {
  uint32_t code_pos, lib_pos, data_pos, count;
  NxRelocEntry pair[2];
} NxRelocs;

_Static_assert(sizeof(NxRelocEntry) == 20 && offsetof(NxRelocs, pair) == 16, "Mesa relocation ABI");

static inline int nx_gm_link_div_u32(uint32_t **code, uint32_t *size, void *relocations,
                                     const uint32_t *library, uint32_t lib_size) {
  enum { DIV_BYTES = 0x120 };
  NxRelocs rel;
  if (!relocations || !library || lib_size < DIV_BYTES || !*code || *size < 16 || *size > 0x100000 ||
      (*size & 7))
    return 0;
  memcpy(&rel, relocations, offsetof(NxRelocs, pair));
  if (rel.count != 2) return 0;
  memcpy(&rel, relocations, sizeof rel);
  const NxRelocEntry *lo = &rel.pair[0], *hi = &rel.pair[1];
  uint32_t at = lo->offset;
  if (lo->type != 1 || hi->type != 1 || lo->data || hi->data || lo->shift != 20 || hi->shift != -12 ||
      lo->mask != 0xfff00000 || hi->mask != 0xfffff || (at & 7) || !(at & 31) || at > *size - 8 ||
      hi->offset != at + 4)
    return 0;

  uint64_t op, first, ret;
  memcpy(&op, *code + at / 4, 8);
  memcpy(&first, library + 2, 8);
  memcpy(&ret, library + (DIV_BYTES - 16) / 4, 8);
  if (op >> 52 != 0xe22 || (op & (1u << 5)) || first != UINT64_C(0x5c30000000170002) ||
      ret != UINT64_C(0xe32000000007000f))
    return 0;

  const uint32_t start = (*size + 31) & ~31u;
  uint32_t *out = realloc(*code, start + DIV_BYTES);
  if (!out) return 0;
  memset(out + *size / 4, 0, start - *size);
  memcpy(out + start / 4, library, DIV_BYTES);
  op = UINT64_C(0xe260000000000000) | ((uint64_t)(start - at - 8) << 20) | (op & 0xfffff);
  memcpy(out + at / 4, &op, 8);
  /* The two entries have been applied. Mesa still owns the allocation. */
  rel.count = 0;
  memcpy(relocations, &rel, offsetof(NxRelocs, pair));
  *code = out;
  *size = start + DIV_BYTES;
  return 1;
}
#endif
