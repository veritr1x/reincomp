/* Included in nvc0_program.c, immediately before nvc0_program_translate.
 * This runs after the GL program binary loader. That cache supplies TGSI.
 * This one keeps the Maxwell result before upload-time relocation. */
#include "nx_maxwell.h"
#include "tgsi/tgsi_parse.h"
#include "util/mesa-sha1.h"

extern const void *nx_shader_get(const uint8_t key[20], size_t *size);
extern void nx_shader_put(const uint8_t key[20], const void *data, size_t size);

struct nx_maxwell_record {
   struct nx_maxwell_patches count;
   uint32_t code_size, smem_size;
   uint32_t hdr[20], flags[2];
   uint32_t clip_mode, tess_mode;
   uint8_t tls, gprs, barriers, clip, cull, ucps, edge, vertex_id;
   uint8_t draw_parameters, relative, early_z, colors, interpolation[2];
   uint8_t sample_mask, reads_framebuffer, coverage, reserved[3];
};

static bool
nx_maxwell_key(const struct nvc0_program *prog, uint16_t chipset, uint8_t key[20])
{
   if (chipset < 0x110 || chipset >= 0x140 ||
       (prog->type != PIPE_SHADER_VERTEX && prog->type != PIPE_SHADER_FRAGMENT) ||
       prog->pipe.type != PIPE_SHADER_IR_TGSI || !prog->pipe.tokens ||
       prog->pipe.stream_output.num_outputs || prog->code || prog->mem)
      return false;
   unsigned length = tgsi_num_tokens(prog->pipe.tokens);
   if (!length || length > 256 * 1024)
      return false;
   const uint32_t inputs[] = {
      chipset, prog->type, prog->vp.num_ucps, prog->cp.smem_size, length,
   };
   struct mesa_sha1 sha;
   _mesa_sha1_init(&sha);
   _mesa_sha1_update(&sha, inputs, sizeof(inputs));
   _mesa_sha1_update(&sha, prog->pipe.tokens, length * sizeof(*prog->pipe.tokens));
   _mesa_sha1_final(&sha, key);
   return true;
}

static bool
nx_maxwell_load(struct nvc0_program *prog, const uint8_t key[20])
{
   size_t size;
   const struct nx_maxwell_record *p = nx_shader_get(key, &size);
   if (!p || size < sizeof(*p) ||
       p->code_size < 8 || p->code_size % 8 || p->code_size > NX_MAXWELL_MAX_CODE ||
       p->count.fixes > NX_MAXWELL_MAX_PATCHES ||
       p->count.relocs > NX_MAXWELL_MAX_PATCHES - p->count.fixes ||
       size != sizeof(*p) + p->code_size +
               (p->count.fixes + p->count.relocs) * sizeof(struct nx_maxwell_patch))
      return false;
   const struct nx_maxwell_patch *patch = (const struct nx_maxwell_patch *)(p + 1);
   uint32_t *code = MALLOC(p->code_size);
   if (!code)
      return false;
   if (!nx_maxwell_unpack(&p->count, patch, p->code_size, &prog->fixups, &prog->relocs)) {
      FREE(code);
      return false;
   }
   memcpy(code, patch + p->count.fixes + p->count.relocs, p->code_size);
   prog->code = code;
   prog->code_size = p->code_size;
   prog->cp.smem_size = p->smem_size;
   memcpy(prog->hdr, p->hdr, sizeof(p->hdr));
   memcpy(prog->flags, p->flags, sizeof(p->flags));
   prog->need_tls = p->tls;
   prog->num_gprs = p->gprs;
   prog->num_barriers = p->barriers;
   prog->vp.clip_mode = p->clip_mode;
   prog->vp.clip_enable = p->clip;
   prog->vp.cull_enable = p->cull;
   prog->vp.num_ucps = p->ucps;
   prog->vp.edgeflag = p->edge;
   prog->vp.need_vertex_id = p->vertex_id;
   prog->vp.need_draw_parameters = p->draw_parameters;
   prog->vp.layer_viewport_relative = p->relative;
   prog->tp.tess_mode = p->tess_mode;
   prog->fp.early_z = p->early_z;
   prog->fp.colors = p->colors;
   memcpy(prog->fp.color_interp, p->interpolation, sizeof(p->interpolation));
   prog->fp.sample_mask_in = p->sample_mask;
   prog->fp.reads_framebuffer = p->reads_framebuffer;
   prog->fp.post_depth_coverage = p->coverage;
   return true;
}

static void
nx_maxwell_store(const struct nvc0_program *prog, const uint8_t key[20])
{
   struct nx_maxwell_patches count;
   if (!prog->code || prog->code_size < 8 || prog->code_size % 8 ||
       prog->code_size > NX_MAXWELL_MAX_CODE || prog->tfb || prog->cp.syms ||
       !nx_maxwell_measure(prog->fixups, prog->relocs, &count))
      return;
   size_t size = sizeof(struct nx_maxwell_record) + prog->code_size +
                 (count.fixes + count.relocs) * sizeof(struct nx_maxwell_patch);
   struct nx_maxwell_record *p = CALLOC(1, size);
   if (!p)
      return;
   struct nx_maxwell_patch *patch = (struct nx_maxwell_patch *)(p + 1);
   if (!nx_maxwell_pack(prog->fixups, prog->relocs, patch)) {
      FREE(p);
      return;
   }
   p->count = count;
   p->code_size = prog->code_size;
   p->smem_size = prog->cp.smem_size;
   memcpy(p->hdr, prog->hdr, sizeof(p->hdr));
   memcpy(p->flags, prog->flags, sizeof(p->flags));
   p->tls = prog->need_tls;
   p->gprs = prog->num_gprs;
   p->barriers = prog->num_barriers;
   p->clip_mode = prog->vp.clip_mode;
   p->clip = prog->vp.clip_enable;
   p->cull = prog->vp.cull_enable;
   p->ucps = prog->vp.num_ucps;
   p->edge = prog->vp.edgeflag;
   p->vertex_id = prog->vp.need_vertex_id;
   p->draw_parameters = prog->vp.need_draw_parameters;
   p->relative = prog->vp.layer_viewport_relative;
   p->tess_mode = prog->tp.tess_mode;
   p->early_z = prog->fp.early_z;
   p->colors = prog->fp.colors;
   memcpy(p->interpolation, prog->fp.color_interp, sizeof(p->interpolation));
   p->sample_mask = prog->fp.sample_mask_in;
   p->reads_framebuffer = prog->fp.reads_framebuffer;
   p->coverage = prog->fp.post_depth_coverage;
   memcpy(patch + count.fixes + count.relocs, prog->code, prog->code_size);
   nx_shader_put(key, p, size);
   FREE(p);
}
