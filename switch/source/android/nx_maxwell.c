/* Switch Mesa compatibility for the emulator's GPU skinning path.
 *
 * The sole ABI dependency is devkitPro switch-mesa 20.1.0-5. Keep these
 * wrappers out of hardware builds. See nx_skinning.h for the translation.
 */
#ifdef NIER_MESA_SKINNING
#include "nx_skinning.h"
#include "nx_gm_builtin.h"
#include "util.h"

extern void nv50_ir_get_target_library(uint32_t chipset, const uint32_t **code, uint32_t *size);
struct nv50_ir_prog_info;
extern int __real_nv50_ir_generate_code(struct nv50_ir_prog_info *info);
int __wrap_nv50_ir_generate_code(struct nv50_ir_prog_info *info);

/* Prefix of nv50_ir_prog_info through bin.relocData on AArch64. Use memcpy
 * so the driver's private C struct doesn't have to be aliased. */
typedef struct {
  uint16_t target;
  uint8_t type;
  uint8_t reserved[21];
  uint32_t *code;
  uint32_t size;
  uint32_t instructions;
  uint8_t source_rep, padding[7];
  const void *source;
  void *relocs;
} ShaderPrefix;

_Static_assert(offsetof(ShaderPrefix, code) == 24 && offsetof(ShaderPrefix, size) == 32 &&
               offsetof(ShaderPrefix, relocs) == 56,
               "unexpected Mesa ABI");

int __wrap_nv50_ir_generate_code(struct nv50_ir_prog_info *info) {
  int rc = __real_nv50_ir_generate_code(info);
  if (rc || !info) return rc;
  ShaderPrefix hdr;
  memcpy(&hdr, info, sizeof(hdr));
  if (hdr.target == 0x120 && hdr.type == 1 && hdr.relocs) {
    const uint32_t *lib = NULL;
    uint32_t bytes = 0;
    nv50_ir_get_target_library(hdr.target, &lib, &bytes);
    if (nx_gm_link_div_u32(&hdr.code, &hdr.size, hdr.relocs, lib, bytes)) {
      memcpy(info, &hdr, sizeof(hdr));
      debugPrintf("[gfx] linked Maxwell unsigned division helper\n");
    }
  }
  if (hdr.target == 0x120 && hdr.type == 5 && nx_gm_skinning(hdr.code, hdr.size)) {
    static int reported;
    if (!__atomic_exchange_n(&reported, 1, __ATOMIC_RELAXED))
      debugPrintf("[gfx] Maxwell compute skinning active\n");
  }
  return rc;
}

/* Observe the launch descriptor where Mesa allocates it. The allocation
 * is padded for 256-byte GPU alignment. Patch it before queuing LAUNCH,
 * never after the GPU might have read it. Scope the pointer to the one
 * synchronous nve4_launch_grid call, including failed launches. */
struct pipe_context;
struct pipe_grid_info;
struct nouveau_context;
struct nouveau_bo;
struct nouveau_pushbuf;
void __real_nve4_launch_grid(struct pipe_context *, const struct pipe_grid_info *);
void __wrap_nve4_launch_grid(struct pipe_context *, const struct pipe_grid_info *);
void *__real_nouveau_scratch_get(struct nouveau_context *, unsigned, uint64_t *, struct nouveau_bo **);
void *__wrap_nouveau_scratch_get(struct nouveau_context *, unsigned, uint64_t *, struct nouveau_bo **);
int __real_nouveau_pushbuf_space(struct nouveau_pushbuf *, uint32_t, uint32_t, uint32_t);
int __wrap_nouveau_pushbuf_space(struct nouveau_pushbuf *, uint32_t, uint32_t, uint32_t);
static _Thread_local int computing;
static _Thread_local uint32_t *descriptor;

void __wrap_nve4_launch_grid(struct pipe_context *pipe, const struct pipe_grid_info *info) {
  computing = 1;
  __real_nve4_launch_grid(pipe, info);
  computing = 0;
  descriptor = NULL;
}

void *__wrap_nouveau_scratch_get(struct nouveau_context *nv, unsigned size, uint64_t *addr,
                                 struct nouveau_bo **bo) {
  void *scratch = __real_nouveau_scratch_get(nv, size, addr, bo);
  if (computing && scratch && size == 512 && !descriptor)
    descriptor = (uint32_t *)((uint8_t *)scratch + ((-*addr) & 255));
  return scratch;
}

int __wrap_nouveau_pushbuf_space(struct nouveau_pushbuf *push, uint32_t size, uint32_t relocs,
                                 uint32_t pushes) {
  if (size == 32 && relocs == 1 && !pushes && descriptor) {
    uint32_t *d = descriptor;
    nx_gm_bind_aux(d);
    descriptor = NULL;
  }
  return __real_nouveau_pushbuf_space(push, size, relocs, pushes);
}
#endif
