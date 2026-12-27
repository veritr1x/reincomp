/* nier_probe.c -- bring-up aid (emulator builds): one-shot probes on C# methods. Each line of
 * probes.txt in the game folder is "<rva hex> <name>" (as in symbols.txt); the first time such
 * a method runs, "[probe] <name>" is logged with the frame number, and the method is put back
 * as it was. Answers "how far did the game get" without a debugger. A line that starts with '!'
 * probes a function whose first argument is a managed exception (il2cpp's Exception::Raise):
 * its class and message are logged, and the probe is armed again on the next frame.
 *
 * A line that starts with '+' counts the resumptions of an async method instead: its address is
 * the two-instruction thunk il2cpp emits for a state machine's MoveNext ("add x0, x0, #16; b
 * MoveNext"), whose branch is pointed, once, at a stub that counts and goes on. The stubs live
 * in a stretch of game code that never runs, named by a "=<rva> <size>" line that comes first.
 * When a file named probe-dump appears in the game folder, each counted method is listed with
 * how often it resumed and the last frame it did -- for a hang, that shows which async step ran
 * last and never again. */
#ifdef NIER_EMU
#include "rd_game.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "nier_probe.h"
#include "config.h"
#include "nier_padnative.h"
#include "rd_il2cpp.h"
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
/* Counted probes: what the stubs write to (hits, last frame) and where each goes on to. */
#define COUNTED_MAX 570
static struct { uint32_t hits, last; uint64_t target; } g_counted[COUNTED_MAX];
static char g_counted_name[COUNTED_MAX][96];
static int g_ncounted;
static uintptr_t g_cave, g_cave_size;
#define CAVE_HEAD 56      /* the shared part: 10 instructions and 2 addresses */

static int32_t branch_to(uintptr_t from, uintptr_t to, uint32_t *word) {
  const int64_t d = (int64_t)to - (int64_t)from;
  if (d < -(1 << 27) || d >= (1 << 27) || (d & 3)) return -1;
  *word = 0x14000000u | ((uint32_t)(d >> 2) & 0x03ffffffu);
  return 0;
}

static void count_resumptions(uintptr_t entry, const char *name) {
  if (!g_cave || g_ncounted >= COUNTED_MAX || CAVE_HEAD + 8u * (unsigned)(g_ncounted + 1) > g_cave_size) return;
  const uint32_t w0 = ((const uint32_t *)entry)[0], w1 = ((const uint32_t *)entry)[1];
  if ((w0 & 0xffc003ffu) != 0x91000000u || (w1 & 0xfc000000u) != 0x14000000u) return;   /* add x0, x0, #n; b */
  if (!g_ncounted) {
    uint32_t head[CAVE_HEAD / 4] = {
      0x58000151u,   /* ldr x17, table        */
      0x8b101231u,   /* add x17, x17, x16, lsl #4 */
      0xb9400230u,   /* ldr w16, [x17]        */
      0x11000610u,   /* add w16, w16, #1      */
      0xb9000230u,   /* str w16, [x17]        */
      0x580000f0u,   /* ldr x16, frame        */
      0xb9400210u,   /* ldr w16, [x16]        */
      0xb9000630u,   /* str w16, [x17, #4]    */
      0xf9400631u,   /* ldr x17, [x17, #8]    */
      0xd61f0220u,   /* br  x17               */
    };
    const uint64_t table = (uint64_t)(uintptr_t)g_counted, frame = (uint64_t)(uintptr_t)&g_nier_frame;
    memcpy(&head[10], &table, 8); memcpy(&head[12], &frame, 8);
    if (so_patch_code((void *)g_cave, head, sizeof head) != 0) { g_cave = 0; return; }
  }
  const int i = g_ncounted;
  const uintptr_t stub = g_cave + CAVE_HEAD + 8u * (unsigned)i;
  const int32_t off = (int32_t)(w1 << 6) >> 6;
  uint32_t code[2], jump;
  code[0] = 0x52800010u | ((uint32_t)i << 5);                    /* mov w16, #i */
  if (branch_to(stub + 4, g_cave, &code[1]) || branch_to(entry + 4, stub, &jump)) return;
  g_counted[i].target = (uint64_t)(entry + 4 + (int64_t)off * 4);
  snprintf(g_counted_name[i], sizeof g_counted_name[i], "%s", name);
  if (so_patch_code((void *)stub, code, sizeof code) != 0) return;
  if (so_patch_code((void *)(entry + 4), &jump, sizeof jump) != 0) return;
  g_ncounted++;
}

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

void nier_probe_hit(uintptr_t entry, uintptr_t x0, uintptr_t fp, uintptr_t lr);
void nier_probe_hit(uintptr_t entry, uintptr_t x0, uintptr_t fp, uintptr_t lr) {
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
          char bt[400]; size_t o = 0; bt[0] = 0;      /* callers: offsets in libil2cpp, or whole addresses */
          if (lr >= g_il2cpp_lo && lr < g_il2cpp_hi) o += (size_t)snprintf(bt + o, sizeof bt - o, " lr=%lx", (unsigned long)(lr - g_il2cpp_lo));
          else o += (size_t)snprintf(bt + o, sizeof bt - o, " lr=@%lx", (unsigned long)lr);
          for (int d = 0; d < 14 && fp > 0x10000 && !(fp & 7) && o + 20 < sizeof bt; d++) {
            lr = ((const uintptr_t *)fp)[1];
            const uintptr_t next = ((const uintptr_t *)fp)[0];
            if (lr >= g_il2cpp_lo && lr < g_il2cpp_hi) o += (size_t)snprintf(bt + o, sizeof bt - o, " %lx", (unsigned long)(lr - g_il2cpp_lo));
            else o += (size_t)snprintf(bt + o, sizeof bt - o, " @%lx", (unsigned long)lr);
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

/* Audit the selected 3.7.1 preset without writing any game settings. The
 * flags follow frame rate and RenderTargetSize in the LevelConfig array,
 * as in Bunker's native/render/render_effects.c. */
static void report_preset(void) {
  static int previous = -2;
  if (!config.debug_log || !g_il2cpp.class_get_field_from_name ||
      !g_il2cpp.class_get_method_from_name || !g_il2cpp.array_length) return;
  const rd_il2cpp_api *api = &g_il2cpp;
  void *cfg = rd_il2cpp_class(api, "Assembly-CSharp", "Dark.Component.PerformanceSetting", "Config");
  void *ctx = rd_il2cpp_class(api, "Assembly-CSharp", "Dark.Kernel", "Context");
  void *app = rd_il2cpp_class(api, "Assembly-CSharp", "Dark.Kernel", "ApplicationContext");
  void *access = rd_il2cpp_class(api, "Assembly-CSharp", "Dark.Kernel", "ContextApi");
  if (!cfg || !ctx || !app || !access) return;
  void (*read_static)(void *, void *) = nier_il2cpp_symbol("il2cpp_field_static_get_value");
  void *levels = api->class_get_field_from_name(cfg, "LevelConfigs");
  void **active = api->class_get_method_from_name(access, "get_ActiveContext", 0);
  uint32_t app_off, cfg_off, idx_off;
  if (!read_static || !levels || !active || !*active ||
      !rd_il2cpp_field_offset(api, ctx, "<Application>k__BackingField", &app_off) ||
      !rd_il2cpp_field_offset(api, app, "<PerformanceConfig>k__BackingField", &cfg_off) ||
      !rd_il2cpp_field_offset(api, cfg, "_currentLevel", &idx_off)) return;
  uint8_t *context = ((uint8_t *(*)(void *))*active)(NULL);
  uint8_t *application = context ? *(uint8_t **)(context + app_off) : NULL;
  uint8_t *settings = application ? *(uint8_t **)(application + cfg_off) : NULL;
  if (!settings) return;
  int level = *(int32_t *)(settings + idx_off);
  if (level == previous) return;
  if (level == 5) {
    debugPrintf("[gfx] power saving preset active\n");
    previous = level;
    return;
  }
  uint8_t *array = NULL;
  read_static(levels, &array);
  if (!array || level < 0 || (uint32_t)level >= api->array_length(array)) return;
  const uint8_t *entry = array + 0x20 + level * 12;
  debugPrintf("[gfx] preset=%d target=%d size=%d shadows=%d reflections=%d vignette=%d bloom=%d\n",
              level, *(const int32_t *)entry, *(const int32_t *)(entry + 4),
              entry[8], entry[9], entry[10], entry[11]);
  previous = level;
}

/* Once a frame: probes marked '!' in probes.txt are armed again after a hit. */
void nier_probes_frame(void) {
  if (g_nier_frame == 600 || (g_nier_frame && !(g_nier_frame % 1200))) report_preset();
  if (!g_nprobes && !g_ncounted) return;
  static int checked;
  int dump = 0;
  if (++checked % 30 == 0) {
    FILE *f = fopen(RD_GAME_HOME "/probe-dump", "rb");
    if (f) { fclose(f); remove(RD_GAME_HOME "/probe-dump"); dump = 1; }
  }
  mutexLock(&g_probe_lock);
  if (dump) {
    debugPrintf("[probe] counted probes at frame %d:\n", g_nier_frame);
    for (int i = 0; i < g_ncounted; i++)
      if (g_counted[i].hits)
        debugPrintf("[probe]   last %u, %u time(s): %s\n", g_counted[i].last, g_counted[i].hits, g_counted_name[i]);
  }
  for (int i = 0; i < g_nprobes; i++)
    if (g_probes[i].again && !g_probes[i].armed && g_probes[i].hits < 60 &&
        so_patch_code((void *)g_probes[i].entry, g_probes[i].code, sizeof g_probes[i].code) == 0)
      g_probes[i].armed = 1;
  mutexUnlock(&g_probe_lock);
}

void nier_probes_install(uintptr_t il2cpp_base, size_t il2cpp_size) {
  FILE *f = fopen(RD_GAME_HOME "/probes.txt", "rb");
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
    if (line[0] == '=') {                   /* "=<rva> <size>": game code that never runs, for the stubs */
      unsigned long at = 0, size = 0;
      if (sscanf(line + 1, "%lx %lx", &at, &size) == 2 && at && !(at & 3) && at + size <= il2cpp_size) { g_cave = il2cpp_base + at; g_cave_size = size; }
      continue;
    }
    if (line[0] == '+') {                   /* "+<rva> <name>": an async method's resumptions are counted */
      if (sscanf(line + 1, "%lx %95s", &rva, name) == 2 && rva && rva + 8 <= il2cpp_size && !(rva & 3)) count_resumptions(il2cpp_base + rva, name);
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
  debugPrintf("[probe] %d probe(s) armed, %d async method(s) counted\n", g_nprobes, g_ncounted);
}
#else
typedef int nier_probe_unused;
#endif
