/* nier_overrides.c -- C# entry points of NieR Re[in]carnation 3.7.1 (global) that the port
 * answers itself, patched in libil2cpp before any managed code runs.
 *
 * The APK's Java SDKs (Adjust, ironSource, Play Billing, Play Integrity, device probes) do
 * not exist here, and their C# wrappers either throw or wait for a callback that never comes;
 * Unity IAP's start-up, for one, is awaited before the title screen. The list and the
 * answers are the Windows host's (host/absent_sdk_overrides.h, host/server_profile.h): the
 * table is generated from them by tools/gen_nier_overrides.py, with each function's first
 * instruction, so nothing is patched in a library these addresses do not belong to. */
#include <stdint.h>
#include <stddef.h>

#include "nier_overrides.h"
#include "so_util.h"
#include "util.h"

enum { NIER_OV_RET0, NIER_OV_RET1, NIER_OV_RETX1, NIER_OV_RET00, NIER_OV_RET };

#define A64_RET        0xd65f03c0u
#define A64_MOV_X0_0   0xd2800000u
#define A64_MOV_X1_0   0xd2800001u
#define A64_MOV_W0_1   0x52800020u
#define A64_MOV_X0_X1  0xaa0103e0u

static const struct { uint32_t rva, first; int kind; const char *name; } NIER_OVERRIDES[] = {
#include "nier_overrides_table.h"
};

int nier_install_overrides(uintptr_t il2cpp_base, int *total) {
  const int n = (int)(sizeof NIER_OVERRIDES / sizeof NIER_OVERRIDES[0]);
  if (total) *total = n;
  for (int i = 0; i < n; i++)      /* all or nothing: a different build gets no patch at all */
    if (*(const uint32_t *)(il2cpp_base + NIER_OVERRIDES[i].rva) != NIER_OVERRIDES[i].first) {
      debugPrintf("[patch] game overrides: %s is not at +0x%x in this libil2cpp; none applied\n",
                  NIER_OVERRIDES[i].name, NIER_OVERRIDES[i].rva);
      return 0;
    }
  int done = 0;
  for (int i = 0; i < n; i++) {
    uint32_t code[3]; size_t words = 0;
    switch (NIER_OVERRIDES[i].kind) {
      case NIER_OV_RET0:  code[words++] = A64_MOV_X0_0; break;
      case NIER_OV_RET1:  code[words++] = A64_MOV_W0_1; break;
      case NIER_OV_RETX1: code[words++] = A64_MOV_X0_X1; break;
      case NIER_OV_RET00: code[words++] = A64_MOV_X0_0; code[words++] = A64_MOV_X1_0; break;
      default: break;
    }
    code[words++] = A64_RET;
    if (so_patch_code((void *)(il2cpp_base + NIER_OVERRIDES[i].rva), code, words * sizeof code[0]) == 0) done++;
    else debugPrintf("[patch] game override failed: %s\n", NIER_OVERRIDES[i].name);
  }
  return done;
}
