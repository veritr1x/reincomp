/* nier_probe.c -- bring-up aid (emulator builds): one-shot probes on C# methods. Each line of
 * probes.txt in the game folder is "<rva hex> <name>" (as in symbols.txt); the first time such
 * a method runs, "[probe] <name>" is logged with the frame number, and the method is put back
 * as it was. Answers "how far did the game get" without a debugger. A line that starts with '!'
 * probes a function whose first argument is a managed exception (il2cpp's Exception::Raise):
 * its class and message are logged, and the probe is armed again on the next frame. */
#ifdef NIER_EMU
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "nier_probe.h"
#include "so_util.h"
#include "util.h"

#define PROBE_MAX   700
#define PROBE_WORDS 5      /* ldr x16, lit; adr x17, entry; br x16; lit (8 bytes) */

extern void nier_probe_stub(void);
extern int g_nier_frame;

static struct { uintptr_t entry; uint32_t orig[PROBE_WORDS], code[PROBE_WORDS]; char name[96]; int armed, again, hits; } g_probes[PROBE_MAX];
static int g_nprobes;
static Mutex g_probe_lock;
static uintptr_t g_il2cpp_lo, g_il2cpp_hi;
/* "?<rva>" lines: globals of libil2cpp that hold a class pointer; each exception report names
 * those classes, to tell which singleton a null check was about. */
static uintptr_t g_class_refs[8];
static int g_nclass_refs;

/* "Namespace.Class: message" of a managed exception object (Il2CppException: klass, monitor,
 * className, message; Il2CppClass: image, gc_desc, name, namespaze; Il2CppString: header,
 * length, UTF-16 chars). ASCII only; other characters print as '?'. */
static void describe_exception(uintptr_t ex, char *buf, size_t n) {
  buf[0] = 0;
  if (ex < 0x10000) return;
  const uintptr_t klass = *(const uintptr_t *)ex;
  const char *name = klass ? *(const char *const *)(klass + 0x10) : NULL;
  const char *ns   = klass ? *(const char *const *)(klass + 0x18) : NULL;
  size_t o = (size_t)snprintf(buf, n, "%s.%s: ", ns ? ns : "?", name ? name : "?");
  const uintptr_t msg = *(const uintptr_t *)(ex + 0x18);
  if (msg > 0x10000 && o < n) {
    const int32_t len = *(const int32_t *)(msg + 0x10);
    const uint16_t *ch = (const uint16_t *)(msg + 0x14);
    for (int32_t i = 0; i < len && i < 200 && o + 1 < n; i++) buf[o++] = (ch[i] >= 32 && ch[i] < 127) ? (char)ch[i] : '?';
    buf[o] = 0;
  }
}

void nier_probe_hit(uintptr_t entry, uintptr_t x0, uintptr_t fp);
void nier_probe_hit(uintptr_t entry, uintptr_t x0, uintptr_t fp) {
  mutexLock(&g_probe_lock);
  for (int i = 0; i < g_nprobes; i++) {
    if (g_probes[i].entry != entry) continue;
    if (g_probes[i].armed) {     /* a second thread may arrive while the first restores */
      g_probes[i].armed = 0;
      so_patch_code((void *)entry, g_probes[i].orig, sizeof g_probes[i].orig);
      if (g_probes[i].again) {   /* an exception probe: says what was thrown, a limited number of times */
        char what[320];
        describe_exception(x0, what, sizeof what);
        if (++g_probes[i].hits <= 60) {
          char bt[400]; size_t o = 0; bt[0] = 0;      /* callers, as offsets in libil2cpp */
          for (int d = 0; d < 14 && fp > 0x10000 && !(fp & 7) && o + 12 < sizeof bt; d++) {
            const uintptr_t lr = ((const uintptr_t *)fp)[1], next = ((const uintptr_t *)fp)[0];
            if (lr >= g_il2cpp_lo && lr < g_il2cpp_hi) o += (size_t)snprintf(bt + o, sizeof bt - o, " %lx", (unsigned long)(lr - g_il2cpp_lo));
            else o += (size_t)snprintf(bt + o, sizeof bt - o, " -");
            if (next <= fp) break;
            fp = next;
          }
          debugPrintf("[probe] frame %d: %s %s | from%s\n", g_nier_frame, g_probes[i].name, what, bt);
          for (int r = 0; r < g_nclass_refs && g_probes[i].hits > 2; r++) {
            /* the global points at the class variable, which holds the class once it is loaded */
            const uintptr_t var = *(const uintptr_t *)(g_il2cpp_lo + g_class_refs[r]);
            const uintptr_t klass = var > 0x10000 ? *(const uintptr_t *)var : 0;
            const char *name = klass > 0x10000 ? *(const char *const *)(klass + 0x10) : NULL;
            const char *ns   = klass > 0x10000 ? *(const char *const *)(klass + 0x18) : NULL;
            debugPrintf("[probe]   class at %lx: %s.%s\n", (unsigned long)g_class_refs[r], ns ? ns : "?", name ? name : "(not loaded)");
          }
        }
      } else {
        debugPrintf("[probe] frame %d: %s\n", g_nier_frame, g_probes[i].name);
      }
    }
    break;
  }
  mutexUnlock(&g_probe_lock);
}

/* Once a frame: probes marked '!' in probes.txt are armed again after a hit. */
void nier_probes_frame(void) {
  if (!g_nprobes) return;
  mutexLock(&g_probe_lock);
  for (int i = 0; i < g_nprobes; i++)
    if (g_probes[i].again && !g_probes[i].armed && g_probes[i].hits < 60 &&
        so_patch_code((void *)g_probes[i].entry, g_probes[i].code, sizeof g_probes[i].code) == 0)
      g_probes[i].armed = 1;
  mutexUnlock(&g_probe_lock);
}

void nier_probes_install(uintptr_t il2cpp_base, size_t il2cpp_size) {
  FILE *f = fopen("sdmc:/switch/nier_nx/probes.txt", "rb");
  if (!f) return;
  g_il2cpp_lo = il2cpp_base; g_il2cpp_hi = il2cpp_base + il2cpp_size;
  char line[256];
  while (g_nprobes < PROBE_MAX && fgets(line, sizeof line, f)) {
    unsigned long rva = 0; char name[96] = "";
    if (line[0] == '?') {
      unsigned long ref = 0;
      if (sscanf(line + 1, "%lx", &ref) == 1 && ref + 8 <= il2cpp_size && !(ref & 7) && g_nclass_refs < 8) g_class_refs[g_nclass_refs++] = ref;
      continue;
    }
    const int again = line[0] == '!';       /* "!<rva> <name>": x0 is an exception, re-armed each frame */
    if (sscanf(line + again, "%lx %95s", &rva, name) < 1 || !rva || rva + PROBE_WORDS * 4 > il2cpp_size || (rva & 3)) continue;
    const uintptr_t entry = il2cpp_base + rva;
    int dup = 0;
    for (int i = 0; i < g_nprobes; i++) if (g_probes[i].entry == entry) dup = 1;
    if (dup) continue;
    memcpy(g_probes[g_nprobes].orig, (const void *)entry, sizeof g_probes[0].orig);
    snprintf(g_probes[g_nprobes].name, sizeof g_probes[0].name, "%s", name);
    g_probes[g_nprobes].entry = entry;
    g_probes[g_nprobes].armed = 1;
    uint32_t code[PROBE_WORDS];
    const uint64_t target = (uint64_t)(uintptr_t)&nier_probe_stub;
    code[0] = 0x58000070u;   /* ldr x16, #12 */
    code[1] = 0x10fffff1u;   /* adr x17, #-4  (the entry) */
    code[2] = 0xd61f0200u;   /* br  x16 */
    memcpy(&code[3], &target, sizeof target);
    memcpy(g_probes[g_nprobes].code, code, sizeof code);
    g_probes[g_nprobes].again = again;
    if (so_patch_code((void *)entry, code, sizeof code) == 0) g_nprobes++;
  }
  fclose(f);
  debugPrintf("[probe] %d probe(s) armed\n", g_nprobes);
}
#else
typedef int nier_probe_unused;
#endif
