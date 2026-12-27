/* Included in the GM107 emitter. Fixup callbacks are selected locally.
 * Unknown relocation types and other targets use the original compiler. */
#include "nx_maxwell.h"
#include <new>

namespace nv50_ir {

extern "C" int
nx_maxwell_measure(const void *f, const void *r, nx_maxwell_patches *count)
{
   count->fixes = f ? static_cast<const FixupInfo *>(f)->count : 0;
   count->relocs = r ? static_cast<const RelocInfo *>(r)->count : 0;
   return count->fixes <= NX_MAXWELL_MAX_PATCHES &&
          count->relocs <= NX_MAXWELL_MAX_PATCHES - count->fixes;
}

extern "C" int
nx_maxwell_pack(const void *f, const void *r, nx_maxwell_patch *out)
{
   const FixupInfo *fix = static_cast<const FixupInfo *>(f);
   const RelocInfo *rel = static_cast<const RelocInfo *>(r);
   for (unsigned i = 0; fix && i < fix->count; ++i) {
      const FixupEntry &p = fix->entry[i];
      if (p.apply != interpApply && p.apply != selpFlip)
         return 0;
      out->kind = p.apply == interpApply ? 1 : 2;
      out->value = p.ipa | (uint32_t(p.reg) << 8);
      out++->offset = p.loc;
   }
   for (unsigned i = 0; rel && i < rel->count; ++i) {
      const RelocEntry &p = rel->entry[i];
      if (p.type != RelocEntry::TYPE_BUILTIN)
         return 0;
      if (p.mask == 0xfff00000 && p.bitPos == 20)
         out->kind = 3;
      else if (p.mask == 0x000fffff && p.bitPos == -12)
         out->kind = 4;
      else
         return 0;
      out->value = p.data;
      out++->offset = p.offset;
   }
   return 1;
}

extern "C" int
nx_maxwell_unpack(const nx_maxwell_patches *count, const nx_maxwell_patch *in,
                  uint32_t bytes, void **f, void **r)
{
   if (bytes < 8 || bytes > NX_MAXWELL_MAX_CODE || bytes % 8 ||
       count->fixes > NX_MAXWELL_MAX_PATCHES ||
       count->relocs > NX_MAXWELL_MAX_PATCHES - count->fixes)
      return 0;
   for (unsigned i = 0; i < count->fixes; ++i) {
      const nx_maxwell_patch &p = in[i];
      if ((p.kind != 1 && p.kind != 2) || (p.value & ~0xff0fu) ||
          p.offset > (bytes / 4 - 2))
         return 0;
   }
   for (unsigned i = 0; i < count->relocs; ++i) {
      const nx_maxwell_patch &p = in[count->fixes + i];
      if ((p.kind != 3 && p.kind != 4) || p.offset % 4 || p.offset >= bytes)
         return 0;
   }

   FixupInfo *fix = NULL;
   RelocInfo *rel = NULL;
   if (count->fixes) {
      fix = static_cast<FixupInfo *>(CALLOC(1, sizeof(*fix) + sizeof(FixupEntry) * count->fixes));
      if (!fix)
         return 0;
      fix->count = count->fixes;
      for (unsigned i = 0; i < fix->count; ++i, ++in) {
         new (&fix->entry[i]) FixupEntry(in->kind == 1 ? interpApply : selpFlip,
                                         in->value & 15, in->value >> 8, in->offset);
      }
   }
   if (count->relocs) {
      rel = static_cast<RelocInfo *>(CALLOC(1, sizeof(*rel) + sizeof(RelocEntry) * count->relocs));
      if (!rel) {
         FREE(fix);
         return 0;
      }
      rel->count = count->relocs;
      for (unsigned i = 0; i < rel->count; ++i, ++in) {
         RelocEntry &p = rel->entry[i];
         p.type = RelocEntry::TYPE_BUILTIN;
         p.mask = in->kind == 3 ? 0xfff00000 : 0x000fffff;
         p.bitPos = in->kind == 3 ? 20 : -12;
         p.data = in->value;
         p.offset = in->offset;
      }
   }
   *f = fix;
   *r = rel;
   return 1;
}

} // namespace nv50_ir
