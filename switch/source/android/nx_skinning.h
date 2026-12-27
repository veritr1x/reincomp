/* Compatibility for switch-mesa 20.1.0-rc3 and Ryujinx 1.4.0.
 *
 * The Android player uses a compute kernel to skin meshes on ES 3.1+.
 * Nouveau emits generic LD/ST and a PRET/RET bounds check. The emulator
 * handles the equivalent LDG/STG and predicated EXIT. A Maxwell bundle has
 * one control word followed by up to three instructions. Never rewrite the
 * control word or change an instruction's position.
 *
 * Layouts: Mesa nv50_ir_emit_gm107.cpp, nve4_compute.h and nve4_compute.c.
 * Host tests exercise this code without Mesa, libnx or game data. */
#ifndef NX_SKINNING_H
#define NX_SKINNING_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static inline uint64_t nx_gm_op(const uint32_t *code, size_t i) {
  uint64_t op;
  memcpy(&op, code + 2 * i, sizeof op);
  return op;
}

static inline void nx_gm_write(uint32_t *code, size_t i, uint64_t op) {
  memcpy(code + 2 * i, &op, sizeof op);
}

/* Preserve registers, guard predicate, cache policy and lane width. The
 * extra address-space predicate must be PT. Extended (64-bit) addressing
 * and a signed displacement representable in 24 bits are required. */
static inline uint64_t nx_gm_global(uint64_t op) {
  const unsigned kind = op >> 61;
  const unsigned size = (op >> 53) & 7;
  const unsigned cache = (op >> 56) & 3;
  const int32_t imm = (int32_t)(op >> 20);
  if ((kind != 4 && kind != 5) || ((op >> 58) & 7) != 7 || !(op & (1ULL << 52)) || size == 7 ||
      imm < -0x800000 || imm > 0x7fffff)
    return 0;
  const uint64_t opcode = kind == 4 ? 0xeed0200000000000ULL : 0xeed8200000000000ULL;
  return opcode | ((uint64_t)size << 48) | ((uint64_t)cache << 46) | (op & 0xfffffffffffULL);
}

/* Mesa supplies storage descriptors through c[7] at byte offset 0x2a0.
 * Ryujinx only reads the actual descriptor size from c[0]. For other
 * slots it assumes up to 1 MiB, which can encompass unrelated allocations.
 * Use the c[0] alias below for ISETP and IADD descriptor references. */
static inline int nx_gm_descriptor(uint64_t op) {
  const unsigned kind = op >> 52;
  const unsigned offset = (op >> 20) & 0x3fff;
  return (kind == 0x4b6 || kind == 0x4c1) && ((op >> 34) & 31) == 7 && offset >= 0x2a0 / 4 &&
         offset < 0x2e0 / 4;
}

static inline int nx_gm_skinning(uint32_t *code, size_t bytes) {
  if (!code || bytes < 80 || bytes > 0x10000 || (bytes & 7)) return 0;
  const size_t count = bytes / 8;
  const uint64_t pret = nx_gm_op(code, 1);
  const size_t target = 16 + ((pret >> 20) & 0xffffff);
  if ((pret & 0xfffff000000fffffULL) != 0xe270000000000000ULL ||
      nx_gm_op(code, 2) != 0xf0c8000002570000ULL || nx_gm_op(code, 3) != 0xf0c8000002170001ULL ||
      nx_gm_op(code, 7) != 0xe32000000000000fULL || nx_gm_op(code, count - 1) != 0xe30000000007000fULL ||
      (target != bytes - 8 && !(target == bytes - 16 && !(target & 31))))
    return 0;

  /* Validate before changing anything. Expect input and output buffers
   * and no other call or return on this straight-line entry point. */
  int load = 0, store = 0, descriptor = 0;
  for (size_t i = 2; i < count; ++i) {
    if (!(i & 3)) continue;
    uint64_t op = nx_gm_op(code, i);
    unsigned kind = op >> 52;
    if (kind == 0xe27 || kind == 0xe26 || kind == 0xe22 || (kind == 0xe32 && i != 7)) return 0;
    if (op >> 61 == 4 || op >> 61 == 5) {
      if (!nx_gm_global(op)) return 0;
      if (op >> 61 == 4)
        load = 1;
      else
        store = 1;
    }
    if (nx_gm_descriptor(op)) descriptor = 1;
  }
  if (!load || !store || !descriptor) return 0;

  nx_gm_write(code, 1, 0x50b0000000070000ULL); /* NOP */
  nx_gm_write(code, 7, 0xe30000000000000fULL); /* @P0 EXIT */
  for (size_t i = 2; i < count; ++i) {
    if (!(i & 3)) continue;
    uint64_t op = nx_gm_op(code, i);
    if (op >> 61 == 4 || op >> 61 == 5)
      nx_gm_write(code, i, nx_gm_global(op));
    else if (nx_gm_descriptor(op))
      nx_gm_write(code, i, op & ~(7ULL << 34));
  }
  return 1;
}

/* nve4_cp_launch_desc. Add an alias of the auxiliary buffer, leaving its
 * original slot and the user's uniforms untouched. Only on the Maxwell
 * layout and only when slot zero is unused. */
static inline int nx_gm_bind_aux(uint32_t *d) {
  if (d[7] != 0xbc000000 || (d[11] & 0x3fffffff) != 0x04014000 || (d[20] & 0xff) != 0x82 ||
      (d[44] >> 15) != 2048)
    return 0;
  d[29] = d[43];
  d[30] = d[44];
  d[20] |= 1;
  return 1;
}

#endif
