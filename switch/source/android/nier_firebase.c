/* nier_firebase.c -- in-process stand-in for the Firebase native libraries of NieR
 * Re[in]carnation (libFirebaseCppApp-9_6_0 / Analytics / Crashlytics / Messaging).
 *
 * The game's first scene initialises Firebase through P/Invoke; il2cpp resolves each entry
 * with dlsym. The real libraries need Google Play Services through Java and are not loaded,
 * so the lookups land here (shim_dl.c). The answers follow what the calls return in the
 * reincomp Windows player, where the official desktop SDK runs: a non-null handle for
 * objects, the default app name for the name getters, log level 2, and 0 / no-op otherwise.
 * Strings go back through the callback the managed SWIG layer registers for that purpose.
 * Nothing is reported, logged or sent anywhere.
 *
 * The approach (not the code) follows firebase_stub.c of hitmango_nx by ChanseyIsTheBest.
 * MIT (see LICENSE). */
#include <stdint.h>
#include <string.h>

#include "util.h"
#include "nier_firebase.h"

#define FB_DEFAULT_APP "__FIRAPP_DEFAULT"

typedef void *(*fb_string_cb)(const char *);
static fb_string_cb g_string_cb;                     /* makes a managed string from UTF-8 */
static uint8_t g_obj[4096] __attribute__((aligned(16)));   /* every "object" handle */

static long  fb_zero(void)   { return 0; }
static void *fb_handle(void) { return g_obj; }
static long  fb_loglevel(void) { return 2; }         /* kLogLevelInfo, as on the desktop SDK */
static void  fb_reg_string(fb_string_cb cb) { if (cb) g_string_cb = cb; }
static void *fb_default_name(void) { return g_string_cb ? g_string_cb(FB_DEFAULT_APP) : NULL; }
static void *fb_empty_string(void) { return g_string_cb ? g_string_cb("") : NULL; }

static int has(const char *s, const char *part) { return strstr(s, part) != NULL; }

void *nier_firebase_lookup(const char *sym) {
  if (!sym) return NULL;
  const int reg = !strncmp(sym, "SWIGRegister", 12);
  if (!reg && strncmp(sym, "Firebase_", 9)) return NULL;
  void *fn; const char *kind;
  if (reg && has(sym, "StringCallback"))                 { fn = fb_reg_string;   kind = "string callback"; }
  else if (reg)                                          { fn = fb_zero;         kind = "no-op"; }
  else if (has(sym, "DefaultName_get") || has(sym, "NameInternal_get"))
                                                         { fn = fb_default_name; kind = "default app name"; }
  else if (has(sym, "GetLogLevelInternal"))              { fn = fb_loglevel;     kind = "log level 2"; }
  else if (has(sym, "CreateInternal") || has(sym, "GetInstance") || has(sym, "_new_") ||
           has(sym, "DefaultInstance") || has(sym, "Async") || has(sym, "_options"))
                                                         { fn = fb_handle;       kind = "handle"; }
  else if (has(sym, "_get") && has(sym, "String"))       { fn = fb_empty_string; kind = "empty string"; }
  else                                                   { fn = fb_zero;         kind = "0"; }
  debugPrintf("[firebase] %s -> %s\n", sym, kind);
  return fn;
}
