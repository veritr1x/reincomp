/* Player-owned on-disk representation shared by the Mesa C and C++ units.
 * No host pointers, C++ objects, allocation metadata or GPU addresses. */
#ifndef NX_MAXWELL_H
#define NX_MAXWELL_H

#include <stdint.h>

#define NX_MAXWELL_MAX_CODE (128u * 1024u)
#define NX_MAXWELL_MAX_PATCHES 2048u

struct nx_maxwell_patch {
   uint32_t kind; /* 1 = interpolation, 2 = select, 3/4 = builtin low/high */
   uint32_t value;
   uint32_t offset;
};

struct nx_maxwell_patches {
   uint32_t fixes, relocs;
};

#ifdef __cplusplus
extern "C" {
#endif
int nx_maxwell_measure(const void *, const void *, struct nx_maxwell_patches *);
int nx_maxwell_pack(const void *, const void *, struct nx_maxwell_patch *);
int nx_maxwell_unpack(const struct nx_maxwell_patches *, const struct nx_maxwell_patch *,
                      uint32_t, void **, void **);
#ifdef __cplusplus
}
#endif
#endif
