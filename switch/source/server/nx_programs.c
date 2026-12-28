/* First-launch GLES cache. The original Unity cache remains the first
 * choice. On a new link, try only a program built from the same stages,
 * vertex bindings and driver. All failures use the normal GL path. */
#include "nx_programs.h"
#if defined(NIER_MAXWELL_ID)
#include <GLES3/gl31.h>
#include <EGL/egl.h>
#include <lz4.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <switch.h>
#include <zlib.h>
#include "nx_program_cache.h"
#include "nx_pods.h"
#include "rd_game.h"
#include "rd_platform.h"
#include "util.h"

#define CACHE_FILE RD_GAME_HOME "/gles-programs.cache"
static NxProgramCache cache;

/* SHA-256 over the exact two input texts and the attribute mask. */
typedef struct {
  uint32_t mask, stages;
  uint8_t source[2][32];
} ProgramKey;

static const char *const names[] = {
  "in_POSITION0", "in_NORMAL0", "in_TANGENT0", "in_COLOR0", "in_TEXCOORD0",
  "in_TEXCOORD1", "in_TEXCOORD2", "in_TEXCOORD3", "in_TEXCOORD4"
};

static void program_key(uint8_t out[32], const char *first, uint32_t n, const char *second,
                        uint32_t m, uint32_t mask, ProgramKey *inputs) {
  ProgramKey key = {.mask = mask, .stages = second ? 2 : 1};
  sha256CalculateHash(key.source[0], first, n);
  if (second) sha256CalculateHash(key.source[1], second, m);
  sha256CalculateHash(out, &key, sizeof key);
  if (inputs) *inputs = key;
}

static uint8_t *read_plan(size_t *size) {
  FILE *fp = fopen("romfs:/" RD_GAME_REGION ".gles", "rb");
  if (!fp) return NULL;
  uint8_t *bytes = NULL;
  if (!fseek(fp, 0, SEEK_END)) {
    long n = ftell(fp);
    if (n > 0 && (unsigned long)n <= NX_PLAN_LIMIT && !fseek(fp, 0, SEEK_SET)) {
      bytes = malloc((size_t)n);
      if (bytes && fread(bytes, 1, n, fp) != (size_t)n) {
        free(bytes);
        bytes = NULL;
      }
      *size = (size_t)n;
    }
  }
  fclose(fp);
  return bytes;
}

static uint8_t *load_block(const NxProgramBlock *b, const uint8_t *request, int *offline) {
  void *packed = NULL;
  size_t n = 0;
  int status = nx_pods_request(request, b->request, &packed, &n);
  if (status <= 0) {
    *offline = status < 0;
    return NULL;
  }
  if (n != b->size || nx_program_crc(packed, n) != b->crc) {
    free(packed);
    return NULL;
  }
  if (!b->expanded) return packed;
  uint8_t *data = malloc(b->expanded);
  if (data && LZ4_decompress_safe(packed, (char *)data, b->size, b->expanded) != (int)b->expanded) {
    free(data);
    data = NULL;
  }
  free(packed);
  return data;
}

typedef struct {
  uint8_t key[32];
  GLuint shader;
  uint32_t stamp;
} Stage;
#define NX_RECENT 8
typedef struct {
  Stage recent[3][NX_RECENT];
  uint32_t tick, reused;
  int offline;
  EGLDisplay display;
  EGLContext context;
  uint8_t *output;
} Compiler;

/* Switch Mesa advertises window surfaces and KHR_surfaceless_context.
 * Do not take the console framebuffer or create a second swapchain. */
static int start_compiler(Compiler *c) {
  const EGLint choose[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_NONE};
  const EGLint version[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
  EGLConfig cfg;
  EGLint n = 0;
  EGLDisplay d = c->display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  if (d == EGL_NO_DISPLAY || !eglInitialize(d, NULL, NULL) || !eglBindAPI(EGL_OPENGL_ES_API) ||
      !eglChooseConfig(d, choose, &cfg, 1, &n) || n != 1) return 0;
  c->context = eglCreateContext(d, cfg, EGL_NO_CONTEXT, version);
  if (!c->context || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c->context)) return 0;
  GLint formats = 0;
  glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formats);
  if (!formats) return 0;
  c->output = malloc(NX_PROGRAM_BYTES);
  return c->output != NULL;
}

static void end_compiler(Compiler *c) {
  if (c->tick) {
    for (unsigned i = 0; i < 3; ++i)
      for (unsigned j = 0; j < NX_RECENT; ++j) {
        GLuint stage = c->recent[i][j].shader;
        if (stage) glDeleteShader(stage);
      }
    debugPrintf("[programs] reused %u shader stages in %u requests\n", c->reused, c->tick);
  }
  free(c->output);
  if (c->display) {
    eglMakeCurrent(c->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (c->context) eglDestroyContext(c->display, c->context);
    eglTerminate(c->display);
    eglReleaseThread();
  }
  if (c->offline) return;
  const char end[] = "{\"op\":\"shader\"}";
  void *out = NULL;
  size_t n = 0;
  nx_pods_request(end, sizeof end - 1, &out, &n);
  free(out);
}

/* Consecutive keyword variants often share the same vertex shader. Keep
 * eight compiled stages of each type for the lifetime of this context.
 * Re-link every pair with its own attribute locations. */
static int add_stage(Compiler *c, GLuint program, GLenum kind, const uint8_t key[32], const char *text, GLint length) {
  unsigned set = kind == GL_VERTEX_SHADER ? 0 : kind == GL_FRAGMENT_SHADER ? 1 : 2;
  Stage *recent = c->recent[set];
  unsigned replace = 0;
  for (unsigned i = 0; i < NX_RECENT; ++i) {
    if (recent[i].stamp && !memcmp(key, recent[i].key, 32)) {
      c->reused++;
      recent[i].stamp = ++c->tick;
      if (recent[i].shader) glAttachShader(program, recent[i].shader);
      return recent[i].shader != 0;
    }
    if (recent[i].stamp < recent[replace].stamp) replace = i;
  }
  GLuint stage = glCreateShader(kind);
  if (!stage) return 0;
  glShaderSource(stage, 1, &text, &length);
  glCompileShader(stage);
  GLint ok = 0;
  glGetShaderiv(stage, GL_COMPILE_STATUS, &ok);
  Stage *entry = &recent[replace];
  if (entry->shader) glDeleteShader(entry->shader);
  entry->stamp = ++c->tick;
  memcpy(entry->key, key, 32);
  if (!ok) {
    glDeleteShader(stage);
    entry->shader = 0;
    return 0;
  }
  entry->shader = stage;
  glAttachShader(program, stage);
  return 1;
}

static void graphics_version(char *text, uint32_t size) {
  if (size >= 15 && (!memcmp(text, "#version 300 es", 15) || !memcmp(text, "#version 310 es", 15) ||
                     !memcmp(text, "#version 320 es", 15))) {
#if defined(NIER_EMU) && !defined(NIER_MESA_SKINNING)
    text[10] = '0';
#else
    text[10] = '2';
#endif
  }
}

static int compile_program(Compiler *c, uint32_t ordinal, uint8_t *data, const NxProgramRange *r) {
  char *first = (char *)data + r->first;
  char *second = r->fragment_length ? (char *)data + r->fragment : NULL;
  if (second) {
    graphics_version(first, r->length);
    graphics_version(second, r->fragment_length);
  }
  NxProgramRecord out = {0};
  ProgramKey inputs;
  program_key(out.key, first, r->length, second, r->fragment_length, r->attributes, &inputs);
  GLuint p = glCreateProgram();
  if (!p) return 0;
  GLint linked = 0;
  if (add_stage(c, p, second ? GL_VERTEX_SHADER : GL_COMPUTE_SHADER, inputs.source[0], first, r->length) &&
      (!second || add_stage(c, p, GL_FRAGMENT_SHADER, inputs.source[1], second, r->fragment_length))) {
    GLuint slot = 0;
    for (unsigned i = 0; i < sizeof names / sizeof *names; i++)
      if (r->attributes & (1u << i)) glBindAttribLocation(p, slot++, names[i]);
    glProgramParameteri(p, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &linked);
  }
  GLenum error = glGetError();
  if (linked && error == GL_NO_ERROR) {
    GLsizei length = 0;
    glGetProgramBinary(p, NX_PROGRAM_BYTES, &length, &out.format, c->output);
    error = glGetError();
    if (length > 0 && error == GL_NO_ERROR) out.length = (uint32_t)length;
  }
  glDeleteProgram(p);
  if (!out.length) {
    if (error != GL_NO_ERROR) return 0;
    out.length = NX_REJECTED;
  }
  return nx_cache_save(&cache, ordinal, &out, c->output);
}

static int run_plan(NxProgramIndex it, Compiler *c, void (*progress)(const char *)) {
  PadState pad;
  padConfigureInput(1, HidNpadStyleSet_NpadStandard);
  padInitializeDefault(&pad);
  uint32_t ordinal = 0, missed = 0;
  uint64_t next = 0;
  while (it.groups) {
    NxProgramBlock b;
    const uint8_t *request, *ranges;
    if (!nx_index_next(&it, &b, &request, &ranges)) {
      debugPrintf("[programs] invalid group at %u\n", ordinal);
      break;
    }
    uint8_t *data = NULL;
    for (uint32_t i = 0; i < b.count; i++, ordinal++) {
      if (cache.records[ordinal].length) continue;
      uint64_t now = armTicksToNs(armGetSystemTick());
      if (now >= next) {
        char message[124];
        snprintf(message, sizeof message, "Preparing shaders %u / %u. Press B to play and resume next launch.",
                 (unsigned)(cache.ready + cache.refused), (unsigned)cache.count);
        progress(message);
        next = now + 1000000000;
      }
      if (!appletMainLoop()) {
        free(data);
        return 0;
      }
      padUpdate(&pad);
      if (padGetButtonsDown(&pad) & HidNpadButton_B) {
        debugPrintf("[programs] deferred remaining shaders\n");
        free(data);
        return 1;
      }
      if (!data) {
        /* Retry a transient read once. If the service itself has stopped,
         * never wait for a separate timeout on every remaining block. */
        data = load_block(&b, request, &c->offline);
        if (!data && !c->offline) {
          data = load_block(&b, request, &c->offline);
          if (data) debugPrintf("[programs] recovered input at %u\n", ordinal);
        }
        if (c->offline) {
          debugPrintf("[programs] asset service unavailable, deferring at %u\n", ordinal);
          return 1;
        }
        if (!data) {
          if (++missed <= 3) debugPrintf("[programs] missing or changed input at %u\n", ordinal);
          ordinal += b.count - i;
          break;
        }
      }
      NxProgramRange r;
      if (!nx_program_range(ranges + i * sizeof r, &b, &r)) continue;
      if (!compile_program(c, ordinal, data, &r)) {
        debugPrintf("[programs] cache or GL resource unavailable at %u\n", ordinal);
        free(data);
        return 1;
      }
    }
    free(data);
  }
  if (missed) debugPrintf("[programs] skipped %u input blocks\n", missed);
  return 1;
}

int nx_prepare_programs(void (*progress)(const char *)) {
  size_t n = 0;
  uint8_t *plan = read_plan(&n);
  NxProgramIndex it;
  int play = 1;
  uint64_t start = armGetSystemTick();
  NxCacheVersion version = {
#if defined(NIER_EMU) && !defined(NIER_MESA_SKINNING)
    .magic = "NXGLBIN1-30",
#else
    .magic = "NXGLBIN1",
#endif
    .driver = NIER_MAXWELL_ID,
  };
  if (plan) sha256CalculateHash(version.index, plan, n);
  int valid = nx_index_open(&it, plan, n);
  if (valid) version.count = it.programs;
  if (!valid || !nx_cache_open(&cache, CACHE_FILE, &version)) {
    debugPrintf("[programs] no usable shader index or cache\n");
    nx_programs_close();
  } else {
    debugPrintf("[programs] loaded %u / %u cached, %u refused\n", cache.ready, cache.count, cache.refused);
    if (cache.ready + cache.refused < cache.count) {
      Compiler c = {0};
      if (start_compiler(&c)) play = run_plan(it, &c, progress);
      else debugPrintf("[programs] offline context unavailable\n");
      end_compiler(&c);
    }
    debugPrintf("[programs] %u / %u ready, %u refused, %u bytes in %llu ms\n",
                cache.ready, cache.count, cache.refused, cache.bytes,
                (unsigned long long)(armTicksToNs(armGetSystemTick() - start) / 1000000));
  }
  free(plan);
  return play;
}

/* Remember the bindings only for new, as-yet unlinked programs created
 * here. An unknown binding, object collision, cross-context use or relink
 * costs a lookup opportunity and always leaves the application's link intact. */
typedef struct {
  EGLContext context;
  GLuint program, mask;
} Pending;
static Mutex lock;
static Pending pending[128];
static atomic_uint hits, misses, errors;
static Pending *lookup(GLuint p) { return pending + (p % (sizeof pending / sizeof *pending)); }

static GLuint remember_create(void) {
  GLuint p = glCreateProgram();
  if (p) {
    EGLContext ctx = eglGetCurrentContext();
    mutexLock(&lock);
    *lookup(p) = (Pending){ctx, p, 0};
    mutexUnlock(&lock);
  }
  return p;
}

static void remember_attrib(GLuint p, GLuint index, const char *name) {
  glBindAttribLocation(p, index, name);
  EGLContext ctx = eglGetCurrentContext();
  mutexLock(&lock);
  Pending *item = lookup(p);
  if (p && item->program == p) {
    unsigned bit = 0;
    for (unsigned i = 0; name && i < sizeof names / sizeof *names; i++)
      if (!strcmp(name, names[i])) bit = 1u << i;
    if (ctx == item->context && bit > item->mask && index == (GLuint)__builtin_popcount(item->mask))
      item->mask |= bit;
    else item->program = 0;
  }
  mutexUnlock(&lock);
}

static Pending take(GLuint p) {
  mutexLock(&lock);
  Pending item = *lookup(p);
  if (item.program == p) lookup(p)->program = 0;
  mutexUnlock(&lock);
  return item;
}

static void forget_delete(GLuint p) {
  take(p);
  glDeleteProgram(p);
}

static void skip_feedback(GLuint p, GLsizei n, const GLchar *const *names_out, GLenum mode) {
  take(p);
  glTransformFeedbackVaryings(p, n, names_out, mode);
}

/* Do not bypass shader compilation, status queries or GL validation. */
static int attached_key(GLuint p, GLuint mask, uint8_t key[32]) {
  GLuint objects[3];
  GLsizei count = 0;
  glGetAttachedShaders(p, 3, &count, objects);
  if (count != 2 && (count != 1 || mask)) return 0;
  char *src[2] = {NULL, NULL};
  GLsizei len[2] = {0, 0};
  int ok = 0;
  for (GLsizei i = 0; i < count; i++) {
    GLint type = 0, n = 0, compiled = 0;
    glGetShaderiv(objects[i], GL_SHADER_TYPE, &type);
    if (count == 1 ? type != GL_COMPUTE_SHADER : type != GL_VERTEX_SHADER && type != GL_FRAGMENT_SHADER) goto done;
    unsigned j = type == GL_FRAGMENT_SHADER;
    glGetShaderiv(objects[i], GL_COMPILE_STATUS, &compiled);
    glGetShaderiv(objects[i], GL_SHADER_SOURCE_LENGTH, &n);
    if (!compiled || n <= 1 || n > (int)NX_SHADER_TEXT_LIMIT + 1 || src[j] || !(src[j] = malloc(n))) goto done;
    glGetShaderSource(objects[i], n, &len[j], src[j]);
    if (len[j] != n - 1) goto done;
  }
  program_key(key, src[0], len[0], src[1], len[1], mask, NULL);
  ok = 1;
done:
  free(src[0]);
  free(src[1]);
  return ok;
}

static int try_binary(GLuint p, const uint8_t key[32]) {
  uint32_t slot = *nx_cache_slot(&cache, key);
  if (!slot) return 0;
  const NxProgramRecord *r = cache.records + slot - 1;
  uint8_t *buf = malloc(r->length);
  if (!buf) return 0;
  mutexLock(&lock);
  int ok = nx_cache_read(&cache, r, buf);
  mutexUnlock(&lock);
  GLint linked = 0;
  if (ok) {
    glProgramBinary(p, r->format, buf, r->length);
    glGetProgramiv(p, GL_LINK_STATUS, &linked);
  }
  free(buf);
  if (!linked) {
    /* Retry this one entry on the next launch. Keep the in-memory
     * directory immutable for other threads still looking it up. */
    atomic_fetch_add(&errors, 1);
    mutexLock(&lock);
    nx_cache_invalidate(&cache, slot - 1);
    mutexUnlock(&lock);
  }
  return linked;
}

static void cached_link(GLuint p) {
  Pending item = take(p);
  uint8_t key[32];
  if (p && item.program == p && item.context == eglGetCurrentContext() &&
      attached_key(p, item.mask, key) && try_binary(p, key)) {
    atomic_fetch_add(&hits, 1);
    return;
  }
  atomic_fetch_add(&misses, 1);
  glLinkProgram(p);
}

static void remember_option(GLuint p, GLenum option, GLint value) {
  if (option != GL_PROGRAM_BINARY_RETRIEVABLE_HINT) take(p);
  glProgramParameteri(p, option, value);
}

void *nx_cached_program_proc(const char *name, void *original) {
  if (!cache.ready || !original) return NULL;
  if (!strcmp(name, "glCreateProgram")) return (void *)remember_create;
  if (!strcmp(name, "glBindAttribLocation")) return (void *)remember_attrib;
  if (!strcmp(name, "glLinkProgram")) return (void *)cached_link;
  if (!strcmp(name, "glDeleteProgram")) return (void *)forget_delete;
  if (!strcmp(name, "glProgramParameteri")) return (void *)remember_option;
  if (!strcmp(name, "glTransformFeedbackVaryings")) return (void *)skip_feedback;
  return NULL;
}

void nx_programs_report(void) {
  static unsigned last;
  unsigned loaded = atomic_load(&hits), normal = atomic_load(&misses);
  if (last != loaded + normal) {
    last = loaded + normal;
    debugPrintf("[programs] reused %u, linked %u, errors %u\n", loaded, normal, atomic_load(&errors));
  }
}

void nx_programs_close(void) {
  nx_programs_report();
  nx_cache_close(&cache);
}
#else
int nx_prepare_programs(void (*progress)(const char *)) { (void)progress; return 1; }
void *nx_cached_program_proc(const char *name, void *original) { (void)name; (void)original; return 0; }
void nx_programs_report(void) {}
void nx_programs_close(void) {}
#endif
