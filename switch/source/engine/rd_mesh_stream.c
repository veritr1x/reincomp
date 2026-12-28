/* The tower's mesh particles use one of two interleaved vertex layouts.
 * Both feed the same float UV into two streams and leave eight words of
 * custom particle data after the UVs. Fuse the writes only for this
 * exact combination. Keep Unity's position and normal arithmetic order,
 * reciprocal-square-root refinements, and integer color rounding.
 *
 * This code only runs in the emulator build with the verified Unity 2019
 * writer. All other particle streams follow the original render path. */
#ifdef NIER_EMU
#include <zlib.h>
#include "so_util.h"
#include "rd_mesh_vertices.h"
#include "rd_modimage.h"
#include "rd_unity_build.h"
#include "util.h"

extern so_module unity_mod;
extern void nx_stream_bridge(void);
int rd_install_mesh_stream(uintptr_t ub);
uintptr_t nx_stream_fallback, nx_stream_complete;

uintptr_t nx_stream_run(const StreamState *s);

/* Only this mesh-writer loop has this register allocation. Preserve all
 * live registers on a miss and resume at the original loop. The success
 * branch stores the new output pointer and uses Unity's common epilogue. */
__asm__(".text\n.align 4\n.global nx_stream_bridge\n.type nx_stream_bridge, %function\n"
        "nx_stream_bridge:\n"
        "sub sp,sp,#336\n"
        "stp x0,x1,[sp]\n"
        "stp x2,x3,[sp,#16]\n"
        "stp x4,x5,[sp,#32]\n"
        "stp x6,x7,[sp,#48]\n"
        "stp x8,x9,[sp,#64]\n"
        "stp x10,x11,[sp,#80]\n"
        "stp x12,x13,[sp,#96]\n"
        "stp x14,x15,[sp,#112]\n"
        "stp x16,x17,[sp,#128]\n"
        "stp x18,x19,[sp,#144]\n"
        "stp x20,x21,[sp,#160]\n"
        "stp x22,x23,[sp,#176]\n"
        "stp x24,x25,[sp,#192]\n"
        "stp x26,x27,[sp,#208]\n"
        "stp x28,x29,[sp,#224]\n"
        "stp q0,q1,[sp,#240]\n"
        "stp q2,q3,[sp,#272]\n"
        "stp q4,q5,[sp,#304]\n"
        "mov x0,sp\n"
        "bl nx_stream_run\n"
        "cbnz x0,1f\n"
        "ldp q4,q5,[sp,#304]\n"
        "ldp q2,q3,[sp,#272]\n"
        "ldp q0,q1,[sp,#240]\n"
        "ldp x18,x19,[sp,#144]\n"
        "ldp x16,x17,[sp,#128]\n"
        "ldp x14,x15,[sp,#112]\n"
        "ldp x12,x13,[sp,#96]\n"
        "ldp x10,x11,[sp,#80]\n"
        "ldp x8,x9,[sp,#64]\n"
        "ldp x4,x5,[sp,#32]\n"
        "ldp x2,x3,[sp,#16]\n"
        "ldp x0,x1,[sp]\n"
        "add sp,sp,#336\n"
        "mov w6,#0xf800000\n"
        "mov w7,#0x38000000\n"
        "str x15,[sp,#0x40]\n"
        "str x13,[sp,#0x30]\n"
        "adrp x4,nx_stream_fallback\n"
        "ldr x4,[x4,#:lo12:nx_stream_fallback]\n"
        "br x4\n"
        "1:\n"
        "mov x28,x0\n"
        "add sp,sp,#336\n"
        "adrp x4,nx_stream_complete\n"
        "ldr x4,[x4,#:lo12:nx_stream_complete]\n"
        "br x4\n"
        ".size nx_stream_bridge,.-nx_stream_bridge\n");

static inline uintptr_t read_word(const void *p, size_t off) {
  uintptr_t a;
  memcpy(&a, (const uint8_t *)p + off, sizeof a);
  return a;
}

uintptr_t nx_stream_run(const StreamState *s) {
  /* r19 holds the position matrix, q0..2 the normal matrix. r21, r22,
   * r25 and the channel records are streams from the source mesh. Check
   * all strides, pointers, formats and destination offsets before use. */
  const uintptr_t *r = s->r;
  const uint8_t *stack = s->frame;
  const uintptr_t *channels = (const uintptr_t *)(stack + 0xd0);
  const uintptr_t *streams = (const uintptr_t *)read_word(stack, 0xc0);
  uint8_t *scratch = (uint8_t *)read_word(stack, 0x80);
  uint8_t *dst = (uint8_t *)r[28];
  const uintptr_t input = r[22], stride = r[24];
  const void *mesh = (const void *)read_word((void *)read_word(stack, 0xc8), 0x18);
  uint32_t count = mesh_u32(mesh, 0x78);
  if (!count || count > 65535 || !*(uint8_t *)(r[20] + 0x40) || r[0] != 12 || r[18] != 12 || r[14] != 32 ||
      read_word(stack, 0xb8) != 2 || r[21] != input + 12 || r[23] != stride ||
      r[16] != (uintptr_t)channels || channels[0] != input + stride - 8 || channels[0] != channels[2] ||
      channels[1] != stride || channels[3] != stride || stack[0x180] || stack[0x181] || !streams ||
      r[1] != (uintptr_t)(streams + 4) || !streams[4] || !streams[5] ||
      streams[4] + r[26] != (uintptr_t)scratch || streams[5] + r[26] != (uintptr_t)scratch + 8 ||
      streams[11] || read_word(stack, 0x90) != (uintptr_t)scratch + 48 ||
      !((stride == 52 && r[27] == 52 && r[25] == input + 40) || (stride == 48 && r[27] == 0 && r[25])) ||
      ((uintptr_t)dst < input + stride * count && (uintptr_t)dst + 76 * count > input) ||
      ((uintptr_t)dst < (uintptr_t)scratch + 48 && (uintptr_t)dst + 76 * count > (uintptr_t)scratch))
    return 0;
  render_stream(s, dst, count, stride, scratch);
  /* The last UV pair is still visible to the next particle. */
  uint8x8_t uv = vld1_u8((const uint8_t *)(input + stride * count - 8));
  vst1q_u8(scratch, vcombine_u8(uv, uv));
  return (uintptr_t)(dst + 76 * count);
}

int rd_install_mesh_stream(uintptr_t ub) {
  rd_image image;
  if (rd_image_from_module(&unity_mod, &image) || image.vaddr || image.nwords * 4 != RD_UNITY_TEXT_SIZE ||
      unity_mod.load_size <= 0x123db38)
    return 0;
  /* Covers the setup, both UV paths, all writes and the exit. */
  if (crc32(0, (void *)(ub + RD_UNITY_VALUE(0x887f5c, 0x889e68)), 0x3e4) != RD_UNITY_VALUE(0x1b4e7304, 0x46597264) ||
      crc32(0, (void *)(ub + RD_UNITY_VALUE(0x889ae8, 0x88b9f4)), 0x34) != 0x3662e2e1)
    return 0;
  nx_stream_fallback = ub + RD_UNITY_VALUE(0x888070, 0x889f7c);
  nx_stream_complete = ub + RD_UNITY_VALUE(0x888334, 0x88a240);
  /* r4 is scratch at the instruction after the 16-byte patch.
   * ldr x4, literal; br x4; .quad nx_stream_bridge */
  uint64_t jump[2] = {UINT64_C(0xd61f008058000044), (uintptr_t)nx_stream_bridge};
  return !so_patch_code((void *)(ub + RD_UNITY_VALUE(0x88801c, 0x889f28)), jump, 16);
}
#endif
