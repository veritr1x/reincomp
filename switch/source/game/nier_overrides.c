/* nier_overrides.c -- C# entry points of NieR Re[in]carnation 3.7.1 that the port
 * answers itself, patched in libil2cpp before any managed code runs.
 *
 * The APK's Java SDKs (Adjust, ironSource, Play Billing, Play Integrity, device probes) do
 * not exist here, and their C# wrappers either throw or wait for a callback that never comes;
 * Unity IAP's start-up, for one, is awaited before the title screen. The list and the
 * answers are the Windows host's (host/absent_sdk_overrides.h, host/server_profile.h): the
 * table is generated from them by tools/gen_nier_overrides.py, with each function's first
 * instruction, so nothing is patched in a library these addresses do not belong to. */
#include "rd_game.h"
#include "../../../game/guest.h"

/* Share the desktop player's reviewed regional method map. A missing JP
 * entry is a compile-time error. Keep the instruction guards in both builds. */
#define GAME_RVA(key) (GAME_PC(key) - 0x80000000u)
#include <stdint.h>
#include <stddef.h>

#include <stdio.h>
#include <string.h>
#include <time.h>
#include "libc_shim.h"
#include "nier_bunker_nx.h"
#include "nier_overrides.h"
#include "so_util.h"
#include "util.h"
#include "../../../player/native/library-stories-arm.h"

static int write_library_word(uint32_t *address, uint32_t word) {
  return so_patch_code(address, &word, sizeof word);
}

enum { NIER_OV_RET0, NIER_OV_RET1, NIER_OV_RETX1, NIER_OV_RET00, NIER_OV_RET };

#define A64_RET        0xd65f03c0u
#define A64_MOV_X0_0   0xd2800000u
#define A64_MOV_X1_0   0xd2800001u
#define A64_MOV_W0_1   0x52800020u
#define A64_MOV_X0_X1  0xaa0103e0u

static const struct { uint32_t rva, first; int kind; const char *name; } NIER_OVERRIDES[] = {
#include "nier_overrides_table.h"
};

/* --- stand-ins with a body, from host/absent_sdk_overrides.h ------------------------------ */

#define RVA_ATTEST_LISTENER_CTOR GAME_RVA(83615c94)   /* SafetyNet.AttestListener..ctor(callback) */
#define RVA_ATTEST               GAME_RVA(83615d1c)   /* SafetyNet.Attest(apiKey, nonce, listener) */
#define RVA_ATTEST_ON_RESULT     GAME_RVA(8361614c)   /* SafetyNet.AttestListener.onResult(result) */
#define RVA_REQUEST_INTEGRITY    GAME_RVA(853f7ea8)   /* IntegrityManager.RequestIntegrityToken(request) */
#define RVA_INIT_METHOD          GAME_RVA(825c6f04)   /* il2cpp: initialise a method's metadata */
#define RVA_OBJECT_NEW           GAME_RVA(825c6fcc)   /* il2cpp: allocate an object of a class */
#define RVA_OPERATION_CTOR       GAME_RVA(8382d9dc)   /* IntegrityAsyncOperation<IntegrityTokenResponse>..ctor */
#define RVA_INTEGRITY_INIT_FLAG  GAME_RVA(879a4e5f)   /* RequestIntegrityToken's "metadata ready" byte */
#define RVA_INTEGRITY_USAGE      GAME_RVA(8726c518)   /* -> its metadata usage index */
#define RVA_OPERATION_CLASS      GAME_RVA(8734eed8)   /* -> the operation's class */
#define RVA_OPERATION_CTOR_INFO  GAME_RVA(87356ae0)   /* -> the constructor's method info */

static uintptr_t g_il2cpp;

/* Play Integrity: Play services are absent, so the request is answered with a real, already
 * finished IntegrityAsyncOperation whose error is API_NOT_AVAILABLE; the sign-in then leaves
 * the token out. Mirrors the original prologue (metadata initialisation, allocation, the
 * generic constructor). Runs as the C# method: this, request, method info. */
static void *request_integrity_token(void *self, void *request, void *method) {
  (void)self; (void)request; (void)method;
  volatile uint8_t *ready = (volatile uint8_t *)(g_il2cpp + RVA_INTEGRITY_INIT_FLAG);
  if (!(*ready & 1)) {
    ((void (*)(uint32_t))(g_il2cpp + RVA_INIT_METHOD))(**(const uint32_t *const *)(g_il2cpp + RVA_INTEGRITY_USAGE));
    *ready = 1;
  }
  uint8_t *operation = ((void *(*)(void *))(g_il2cpp + RVA_OBJECT_NEW))(**(void *const *const *)(g_il2cpp + RVA_OPERATION_CLASS));
  ((void (*)(void *, void *))(g_il2cpp + RVA_OPERATION_CTOR))(operation, **(void *const *const *)(g_il2cpp + RVA_OPERATION_CTOR_INFO));
  const int32_t api_not_available = -1;
  __builtin_memcpy(operation + 0x14, &api_not_available, sizeof api_not_available);   /* Error */
  operation[0x10] = 1;                                                               /* IsDone */
  debugPrintf("[patch] Play Integrity answered with API_NOT_AVAILABLE\n");
  return operation;
}

/* Lilium device attestation (SafetyNet.Lilium, during sign-in) and Play Integrity. The
 * listener is a proxy for a Java interface that does not exist here, so its constructor only
 * stores the callback (field 0x20) and Attest completes at once through the managed listener,
 * handing back the nonce as the report, as the Windows host does. */
/* The four "Purchases" patches of game/patches.json (addresses there are these RVAs plus the
 * host's 0x80000000 load base): there is no store here either. Applied only if every site still
 * holds the instruction of the pinned 3.7.1 global build. */
static int install_purchase_patches(uintptr_t base) {
  static const struct { uint32_t rva, was, now; } sites[] = {
#ifdef NIER_JP
    /* game/jp/patches.json and the local hostname choice in linux-patches.json. */
    { 0x2839ccc, 0x340016e8u, 0xd503201fu },
    { 0x2839cd0, 0xa9430a61u, 0x14000019u },
    { 0x283c04c, 0xb4001af5u, 0xb4001675u },
    { 0x2838858, 0x34000068u, 0xd503201fu },
    { 0x366b5d4, 0x36000180u, 0xd503201fu },
#else
    { 0x2831ca8, 0x340016e8u, 0xd503201fu },   /* store never initialized: stay on the normal path */
    { 0x2831cac, 0xa9430a61u, 0x14000019u },   /* skip the purchasing alert and its dialog */
    { 0x2834028, 0xb4001af5u, 0xb4001675u },   /* no store controller: the cancelled-return path */
    { 0x2830834, 0x34000068u, 0xd503201fu },   /* store initialization answers at once (no 8 s wait) */
#endif
  };
  for (unsigned i = 0; i < sizeof sites / sizeof *sites; i++)
    if (*(const uint32_t *)(base + sites[i].rva) != sites[i].was) return 0;
  for (unsigned i = 0; i < sizeof sites / sizeof *sites; i++)
    if (so_patch_code((void *)(base + sites[i].rva), &sites[i].now, sizeof sites[i].now) != 0) return 0;
  return 1;
}

/* Two speed patches of the Linux player (player/linux/linux-patches.json; addresses
 * there are these RVAs plus the host's 0x80000000 load base). Each is applied only if its
 * site still holds the code of the pinned 3.7.1 global build, on its own.
 *  - Field navigation: FollowPathController.StartFollowPath skips the block that boxes the
 *    path's numbers and formats every point as text for a string nobody reads.
 *  - Liveness walk: when the engine works out which assets are still used
 *    (UnloadUnusedAssets), each object's reference bitmap is walked by its set bits (CLZ)
 *    instead of testing all 62; same order, the visitor call at its original address.
 * A file named no-speed-patches in the game folder leaves both out, and the cache dates
 * below, to compare. */
#ifdef NIER_JP
static const uint32_t FOLLOW_WAS[] = { 0x90020dc9u };
#define UPDATE_DATE_CALL 0x9407816eu
#else
static const uint32_t FOLLOW_WAS[] = { 0xf0021089u };
#define UPDATE_DATE_CALL 0x94071facu
#endif
static const uint32_t FOLLOW_NOW[] = { 0x1400004fu };
static const uint32_t LIVENESS_WAS[] = {
  0x320017f6u, 0x927ff908u, 0xf9400515u, 0x320003f7u, 0x9ad622e8u, 0xea15011fu, 0x54000080u,
  0xf9400280u, 0xaa1303e1u, 0x940000a5u, 0xd10006d6u, 0xf10006dfu, 0x91002294u, 0x54fffee1u,
};
static const uint32_t LIVENESS_NOW[] = {
  0xd2f00017u, 0x927ff908u, 0xf9400515u, 0x927ef6b5u, 0xb4000135u, 0xdac012b6u, 0xd503201fu,
  0xf8767a80u, 0xaa1303e1u, 0x940000a5u, 0x9ad626e8u, 0x8a2802b5u, 0xb5ffff35u, 0xeb1f03ffu,
};
_Static_assert(sizeof LIVENESS_WAS == sizeof LIVENESS_NOW, "the liveness patch keeps its length");

static void install_cache_dates(uintptr_t base);
static void install_speed_patches(uintptr_t base) {
  static const struct { uint32_t rva; const uint32_t *was, *now; size_t bytes; const char *name; } sites[] = {
    { GAME_RVA(830cfe74), FOLLOW_WAS, FOLLOW_NOW, sizeof FOLLOW_WAS, "field navigation" },
    { GAME_RVA(8257d730), LIVENESS_WAS, LIVENESS_NOW, sizeof LIVENESS_WAS, "liveness walk" },
  };
  FILE *off = fopen(RD_GAME_HOME "/no-speed-patches", "rb");
  if (off) { fclose(off); debugPrintf("[patch] speed patches left out (no-speed-patches)\n"); return; }
  install_cache_dates(base);
  for (unsigned i = 0; i < sizeof sites / sizeof *sites; i++) {
    void *at = (void *)(base + sites[i].rva);
    if (memcmp(at, sites[i].was, sites[i].bytes) != 0)
      debugPrintf("[patch] %s: not the pinned code at +0x%x; left as it is\n", sites[i].name, sites[i].rva);
    else if (so_patch_code(at, sites[i].now, sites[i].bytes) != 0)
      debugPrintf("[patch] %s: could not be written\n", sites[i].name);
    else debugPrintf("[patch] %s: applied\n", sites[i].name);
  }
}

/* Cache dates, after the Windows player (player/native/cache-dates.h). Octo keeps the
 * date of last use of each downloaded file in an eight-byte .meta beside it, and reads or
 * rewrites thousands of them while the game starts: about 12,000 opens to read and 2,900 to
 * write in one start with 13,000 files, most of them inside two frames. Here every file
 * counts as used now: no date is read, and only a file with no .meta yet gets one. The dates
 * decide what goes first when the cache is full; that becomes what this session has not
 * used, since Octo moves a used file to the end of its list.
 *  - Storage.UpdateMeta(path, force) and Storage.UpdateDate(path) only set the date (+0x18).
 *  - The queued Storage.WriteMeta(path), a closure with the storage at +0x10 and the path at
 *    +0x18, writes only where there is no .meta. */
#define RVA_UPDATE_META   GAME_RVA(83d9d9b8)
#define RVA_UPDATE_DATE   GAME_RVA(83d9bf1c)
#define RVA_WRITE_QUEUED  GAME_RVA(83d9e0b4)
#define RVA_WRITE_META    GAME_RVA(83d9ddb8)
static uintptr_t g_dates_base;

static void cache_date_now(void *storage) {
  /* A DateTime of local kind: 100 ns ticks since year 1, with the top bit set. The game's own
   * DateTime.Now is not called: its class may not be set up yet when the first date is wanted. */
  struct timespec now;
  clock_gettime(CLOCK_REALTIME, &now);
  const uint64_t ticks = ((uint64_t)now.tv_sec + UINT64_C(62135596800)) * UINT64_C(10000000) + (uint64_t)now.tv_nsec / 100;
  *(uint64_t *)((char *)storage + 0x18) = ticks | UINT64_C(1) << 63;
}
/* A C# string has its length at +0x10 and UTF-16 text at +0x14. */
static int cache_meta_written(const void *path) {
  char name[512];
  if (!path) return 0;
  const int32_t length = *(const int32_t *)((const char *)path + 0x10);
  const uint16_t *text = (const uint16_t *)((const char *)path + 0x14);
  if (length <= 0 || (size_t)length >= sizeof name) return 0;
  for (int32_t i = 0; i < length; i++) {
    if (!text[i] || text[i] > 0x7e) return 0;
    name[i] = (char)text[i];
  }
  name[length] = 0;
  return access_impl(name, 0) == 0;
}
static void cache_write_queued(void *closure) {
  void *storage = *(void **)((char *)closure + 0x10), *path = *(void **)((char *)closure + 0x18);
  if (storage && !cache_meta_written(path))
    ((void (*)(void *, void *))(g_dates_base + RVA_WRITE_META))(storage, path);
}
static void install_cache_dates(uintptr_t base) {
  static const struct { uint32_t rva, first; void *to; } sites[] = {
    { RVA_UPDATE_META, 0xa9bc5ff8u, (void *)&cache_date_now },
    { RVA_UPDATE_DATE, 0xf81d0ff5u, (void *)&cache_date_now },
    { RVA_WRITE_QUEUED, 0xf9400808u, (void *)&cache_write_queued },
  };
  /* UpdateDate's own call for the date, and the head of WriteMeta, say this is the pinned build. */
  int pinned = *(const uint32_t *)(base + RVA_UPDATE_DATE + 0x60) == UPDATE_DATE_CALL &&
               *(const uint32_t *)(base + RVA_WRITE_META) == 0xf81c0ff7u;
  for (unsigned i = 0; pinned && i < sizeof sites / sizeof *sites; i++)
    pinned = *(const uint32_t *)(base + sites[i].rva) == sites[i].first;
  if (!pinned) { debugPrintf("[patch] cache dates: not the pinned code; left as it is\n"); return; }
  g_dates_base = base;
  int ok = 1;
  for (unsigned i = 0; i < sizeof sites / sizeof *sites; i++) {
    uint32_t jump[4] = { 0x58000050u /* ldr x16, #8 */, 0xd61f0200u /* br x16 */, 0, 0 };
    const uint64_t fn = (uint64_t)(uintptr_t)sites[i].to;
    __builtin_memcpy(&jump[2], &fn, sizeof fn);
    ok &= so_patch_code((void *)(base + sites[i].rva), jump, sizeof jump) == 0;
  }
  debugPrintf("[patch] cache dates: %s\n", ok ? "applied" : "could not be written");
}

static int install_sdk_stand_ins(uintptr_t base) {
  static const struct { uint32_t rva, first; } expect[] = {
    { RVA_ATTEST_LISTENER_CTOR, 0xf81d0ff5u }, { RVA_ATTEST, 0xa9bc5ff8u },
    { RVA_ATTEST_ON_RESULT, 0xf81d0ff5u }, { RVA_REQUEST_INTEGRITY, 0xd10203ffu },
  };
  for (unsigned i = 0; i < sizeof expect / sizeof *expect; i++)
    if (*(const uint32_t *)(base + expect[i].rva) != expect[i].first) return 0;
  g_il2cpp = base;
  const uint32_t ctor[] = { 0xf9001001u /* str x1, [x0, #0x20] */, A64_RET };
  const uint32_t attest[] = {
    0xaa0203e0u,                                                   /* mov x0, x2   (the listener) */
    0xaa1f03e2u,                                                   /* mov x2, xzr  (no method info) */
    0x14000000u | (((RVA_ATTEST_ON_RESULT - (RVA_ATTEST + 8)) / 4) & 0x3ffffffu),   /* b onResult */
  };
  uint32_t integrity[4] = { 0x58000050u /* ldr x16, #8 */, 0xd61f0200u /* br x16 */, 0, 0 };
  const uint64_t fn = (uint64_t)(uintptr_t)&request_integrity_token;
  __builtin_memcpy(&integrity[2], &fn, sizeof fn);
  return so_patch_code((void *)(base + RVA_ATTEST_LISTENER_CTOR), ctor, sizeof ctor) == 0 &&
         so_patch_code((void *)(base + RVA_ATTEST), attest, sizeof attest) == 0 &&
         so_patch_code((void *)(base + RVA_REQUEST_INTEGRITY), integrity, sizeof integrity) == 0;
}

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
  if (!install_sdk_stand_ins(il2cpp_base)) debugPrintf("[patch] attestation stand-ins not applied\n");
  if (!install_purchase_patches(il2cpp_base)) debugPrintf("[patch] purchase patches not applied\n");
  install_speed_patches(il2cpp_base);
  if (library_stories_enabled(NIER_BUNKER_FOLDER "/skip_startup.conf")) {
#ifdef NIER_JP
    const int japanese = 1;
#else
    const int japanese = 0;
#endif
    if (library_stories_apply((uint8_t *)il2cpp_base, japanese, write_library_word))
      debugPrintf("[patch] Unlock All Stories could not be applied\n");
  }
  return done;
}
