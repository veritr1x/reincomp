/* Only install these fast paths on the exact inspected Unity code. Each
 * site is independent. The guest continues to own the hierarchy storage,
 * the callbacks and synchronization. */
#ifdef NIER_EMU
#include <zlib.h>
#include "rd_a64.h"
#include "rd_modimage.h"
#include "rd_transform_changes.h"
#include "rd_unity_build.h"
#include "so_util.h"

extern so_module unity_mod;
int rd_install_transform_changes(uintptr_t ub);
int rd_install_transform_visit(uintptr_t ub);

int rd_install_transform_changes(uintptr_t ub) {
  rd_image image;
  if (rd_image_from_module(&unity_mod, &image) || image.vaddr ||
      image.nwords * 4 != RD_UNITY_TEXT_SIZE || unity_mod.load_size <= 0x123db38)
    return 0;
  const uintptr_t addr = ub + RD_UNITY_VALUE(0x366b90, 0x369c54);
  if (crc32(0, (const void *)addr, 0x178) != 0x69c24893) return 0;
  uint32_t jump[RD_A64_ABS_JUMP_WORDS];
  rd_a64_abs_jump(jump, (uintptr_t)collect_changes);
  return !so_patch_code((void *)addr, jump, sizeof jump);
}

int rd_install_transform_visit(uintptr_t ub) {
  rd_image image;
  if (rd_image_from_module(&unity_mod, &image) || image.vaddr ||
      image.nwords * 4 != RD_UNITY_TEXT_SIZE || unity_mod.load_size <= 0x123db38)
    return 0;
  uint8_t *fn = (uint8_t *)(ub + RD_UNITY_VALUE(0x365b10, 0x368bd4));
  if (crc32(0, fn, 0x160) != RD_UNITY_VALUE(0x25de87e9, 0x5d295c81)) return 0;
  /* Keep the original subtree selection, root synchronization and epilogue.
   * Pass tree (x20), index, length and mask to the loop, followed by mode,
   * type table, type marker and second change bit. x30 was saved on entry.
   * Call via the literal at word 12, then resume after the old loop. */
  uint32_t code[14] = {
      0xaa1403e0, 0x2a1703e1, 0x2a1803e2, 0xaa1603e3, /* x0..x3 */
      0x2a1503e4, 0xaa1c03e5, 0xaa1d03e6, 0x912d5347, /* x4..x7 */
      0x58000090, 0xd63f0200, 0x14000012, 0xd503201f  /* ldr, blr, b, nop */
  };
  uintptr_t target = (uintptr_t)visit_changes;
  memcpy(code + 12, &target, sizeof target);
  unity_visit = (VisitChanged)(fn + 0x2ac);
  return !so_patch_code(fn + 0xac, code, sizeof code);
}
#endif
