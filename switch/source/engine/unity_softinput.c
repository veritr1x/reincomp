/* unity_softinput.c -- the on-screen keyboard. See unity_softinput.h.
 *
 * What the Java side does and this file repeats (UnityPlayer.reportSoftInputStr): a cancelled
 * keyboard reports nativeSoftInputCanceled, a confirmed one nativeSetInputString(text), and
 * both end with nativeSoftInputClosed. nativeSetKeyboardIsVisible brackets the time it is up.
 *
 * The Switch keyboard is modal, Android's is not: there the finger that tapped a text field
 * lifts while the keyboard is already up, and the field takes that click as "keyboard is
 * open, nothing to do". So the engine is told the keyboard is visible at once, and the modal
 * keyboard is shown only after the screen has been untouched for SOFTINPUT_QUIET_FRAMES --
 * otherwise the field sees the click after the keyboard closed and opens it again.
 *
 * Emulator builds: a file "text" in the game folder answers the request instead of the
 * keyboard (its first line is the text; the file is removed), so a test needs nobody typing.
 * MIT (see LICENSE). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "jni_fake.h"
#include "rd_game.h"
#include "unity_softinput.h"
#include "unity_input_hook.h"
#include "util.h"

#define SOFTINPUT_TEXT_MAX   2048     /* bytes of UTF-8 */
#define SOFTINPUT_NO_LIMIT   500      /* characters, when the game sets no limit */
#define SOFTINPUT_QUIET_FRAMES 3      /* untouched frames before the keyboard comes up */


typedef void (*fn_env_obj)(void *, void *);
typedef void (*fn_env_obj_str)(void *, void *, void *);
typedef void (*fn_env_obj_bool)(void *, void *, int);

static Mutex g_lock;
static int g_announced, g_quiet;    /* main loop only: visible reported; untouched frames */
static struct { int pending, secure, limit; char initial[SOFTINPUT_TEXT_MAX], placeholder[256]; } g_request;

void unity_softinput_show(const char *initial, int secure, const char *placeholder, int limit) {
  mutexLock(&g_lock);
  g_request.pending = 1; g_request.secure = secure; g_request.limit = limit;
  snprintf(g_request.initial, sizeof g_request.initial, "%s", initial ? initial : "");
  snprintf(g_request.placeholder, sizeof g_request.placeholder, "%s", placeholder ? placeholder : "");
  mutexUnlock(&g_lock);
  debugPrintf("[keyboard] requested (limit %d)\n", limit);
}

void unity_softinput_hide(void) {
  mutexLock(&g_lock);
  g_request.pending = 0;
  mutexUnlock(&g_lock);
}

#ifdef NIER_EMU
/* 1 with `out` set if the test file answered the request. */
static int text_from_test_file(char *out, size_t cap) {
  FILE *f = fopen(RD_GAME_HOME "/text", "rb");
  if (!f) return 0;
  const size_t n = fread(out, 1, cap - 1, f);
  fclose(f); remove(RD_GAME_HOME "/text");
  out[n] = 0;
  out[strcspn(out, "\r\n")] = 0;
  debugPrintf("[keyboard] answered by the test file\n");
  return 1;
}
#endif

/* The Switch software keyboard. 1 with `out` set if the player confirmed, 0 if cancelled or
 * the keyboard could not be shown. */
int nx_keyboard_text(char *out, size_t cap, const char *initial, const char *guide, int limit, int secure) {
  if (!out || cap < 2) return 0;
#ifdef NIER_EMU
  if (text_from_test_file(out, cap)) return 1;
#endif
  SwkbdConfig kbd;
  Result rc = swkbdCreate(&kbd, 0);
  if (R_FAILED(rc)) { debugPrintf("[keyboard] not available (rc=0x%x)\n", (unsigned)rc); return 0; }
  if (secure) swkbdConfigMakePresetPassword(&kbd);
  else swkbdConfigMakePresetDefault(&kbd);
  swkbdConfigSetInitialText(&kbd, initial);
  if (guide[0]) swkbdConfigSetGuideText(&kbd, guide);
  swkbdConfigSetStringLenMax(&kbd, (u32)(limit > 0 ? limit : SOFTINPUT_NO_LIMIT));
  out[0] = 0;
  rc = swkbdShow(&kbd, out, cap);
  swkbdClose(&kbd);
  if (R_FAILED(rc)) { debugPrintf("[keyboard] closed without text (rc=0x%x)\n", (unsigned)rc); return 0; }
  return 1;
}

void unity_softinput_frame(void *env, void *player) {
  const fn_env_obj_bool visible = (fn_env_obj_bool)jni_lookup_unity_native("nativeSetKeyboardIsVisible");
  if (!g_request.pending) {
    if (g_announced) { g_announced = 0; if (visible) visible(env, player, 0); }   /* hidden before shown */
    return;
  }
  if (!g_announced) { g_announced = 1; g_quiet = 0; if (visible) visible(env, player, 1); }
  g_quiet = nx_hook_touch_count() ? 0 : g_quiet + 1;
  if (g_quiet < SOFTINPUT_QUIET_FRAMES) return;
  mutexLock(&g_lock);
  const int pending = g_request.pending;
  g_request.pending = 0;
  mutexUnlock(&g_lock);
  g_announced = 0;
  if (!pending) { if (visible) visible(env, player, 0); return; }

  const fn_env_obj_str set_text = (fn_env_obj_str)jni_lookup_unity_native("nativeSetInputString");
  const fn_env_obj canceled = (fn_env_obj)jni_lookup_unity_native("nativeSoftInputCanceled");
  const fn_env_obj closed = (fn_env_obj)jni_lookup_unity_native("nativeSoftInputClosed");
  if (!set_text || !closed) { debugPrintf("[keyboard] the engine has no text callbacks\n"); return; }

  static char text[SOFTINPUT_TEXT_MAX];
  int ok = nx_keyboard_text(text, sizeof text, g_request.initial, g_request.placeholder,
                            g_request.limit, g_request.secure);
  if (ok) set_text(env, player, jni_make_string(text));
  else if (canceled) canceled(env, player);
  closed(env, player);
  if (visible) visible(env, player, 0);
  debugPrintf("[keyboard] %s\n", ok ? "text delivered" : "cancelled");
}
