/* nier_avpro.c -- stand-in for the AVPro Video Android player. See nier_avpro.h.
 *
 * Nothing is decoded: a movie is a black picture that lasts as long as the real one. The
 * game's screens follow the movie's clock, not only its end -- the chapter title's picture
 * book waits until the playback time passes 3.7 or 5.1 s and takes the player apart when the
 * movie ends first -- so the clock runs in real time from Play to the length read from the
 * file (its mvhd box), and FinishedPlaying comes only then.
 *
 * The picture is one small black texture shared by all players, made on the render thread at
 * the first plugin event; a movie does not start counting before it exists.
 * MIT (see LICENSE). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GLES3/gl3.h>

#include "nier_avpro.h"
#include "rd_platform.h"
#include "util.h"

#define AV_TAG          0x4156504cu   /* "AVPL" */
#define AV_MAX_PLAYERS  32            /* live at once, by index, for the native calls */
#define AV_DURATION_MS  6000          /* length of a movie whose file does not tell */
#define AV_MAX_MS       (20 * 60 * 1000)   /* a longer length read from a file is not believed */
#define AV_WAIT_UPDATES 300           /* updates the clock waits for the picture, at most */
#define AV_W            64            /* the black picture, 16:9 */
#define AV_H            36

static GLuint g_picture;              /* 0 until the render thread has made it */

typedef struct {
  uint32_t tag;
  int index, opened, playing, paused, finished, looping, muted, updates;
  float volume, pan, rate;
  int64_t duration_ms;
  uint64_t position_ns, last_ns;      /* playback time, and when it was last brought up to date */
} Player;

static Player *g_players[AV_MAX_PLAYERS];
static int g_next_index;

int nier_avpro_is_player(const void *obj) { return obj && ((const Player *)obj)->tag == AV_TAG; }
int nier_avpro_is_create(const char *name) { return !strcmp(name, "CreatePlayer"); }

void *nier_avpro_create(void) {
  Player *p = calloc(1, sizeof *p);
  if (!p) return NULL;
  p->tag = AV_TAG; p->index = g_next_index++; p->volume = p->rate = 1.0f;
  g_players[p->index % AV_MAX_PLAYERS] = p;      /* an older player in the slot is closed by then */
  debugPrintf("[movie] player %d created\n", p->index);
  return p;
}

static Player *by_index(int index) {
  Player *p = index >= 0 ? g_players[index % AV_MAX_PLAYERS] : NULL;
  return p && p->index == index ? p : NULL;
}

static void reset(Player *p) {
  p->opened = p->playing = p->paused = p->finished = p->updates = 0;
  p->position_ns = 0;
}

/* Brings the playback time up to now; the movie finishes when it reaches the length. */
static void advance(Player *p) {
  if (!p->playing) return;
  const uint64_t now = rd_now_ns();
  if (!g_picture && p->updates < AV_WAIT_UPDATES) { p->last_ns = now; return; }
  const float rate = p->rate > 0.0f ? p->rate : 1.0f;
  p->position_ns += (uint64_t)((double)(now - p->last_ns) * rate);
  p->last_ns = now;
  const uint64_t end = (uint64_t)p->duration_ms * 1000000u;
  if (p->position_ns < end) return;
  if (p->looping) { p->position_ns %= end ? end : 1; return; }
  p->position_ns = end;
  p->playing = 0; p->finished = 1;
  debugPrintf("[movie] player %d finished\n", p->index);
}

static uint32_t be32(const uint8_t *b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }

/* The length in ms of the MP4 that starts `offset` bytes into `path` (moov > mvhd), or 0. */
static int64_t mp4_duration_ms(const char *path, int64_t offset) {
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  int64_t ms = 0, pos = offset, end = INT64_MAX;
  int in_moov = 0;
  for (int boxes = 0; boxes < 256 && pos < end; boxes++) {
    uint8_t h[16];
    if (fseeko(f, (off_t)pos, SEEK_SET) || fread(h, 1, 16, f) != 16) break;
    int64_t size = be32(h);
    int64_t body = 8;
    if (size == 1) { size = (int64_t)((uint64_t)be32(h + 8) << 32 | be32(h + 12)); body = 16; }
    if (size < body) break;                        /* 0 (to the end of the file) or broken */
    if (!in_moov && !memcmp(h + 4, "moov", 4)) { in_moov = 1; end = pos + size; pos += body; continue; }
    if (in_moov && !memcmp(h + 4, "mvhd", 4)) {
      uint8_t b[32];
      if (fseeko(f, (off_t)(pos + body), SEEK_SET) || fread(b, 1, 32, f) != 32) break;
      const uint32_t scale = b[0] == 1 ? be32(b + 20) : be32(b + 12);
      const uint64_t length = b[0] == 1 ? (uint64_t)be32(b + 24) << 32 | be32(b + 28) : be32(b + 16);
      if (scale) ms = (int64_t)(length * 1000u / scale);
      break;
    }
    pos += size;
  }
  fclose(f);
  return ms > 0 && ms <= AV_MAX_MS ? ms : 0;
}

void nier_avpro_open(void *player, const char *path, int64_t offset) {
  Player *p = player;
  /* A movie inside the APK comes as "jar:file://<apk>!/assets/..." with its offset in the APK. */
  char file[512];
  if (path && !strncmp(path, "jar:file://", 11)) {
    const char *bang = strchr(path, '!');
    const size_t n = bang ? (size_t)(bang - (path + 11)) : strlen(path + 11);
    if (n < sizeof file) { memcpy(file, path + 11, n); file[n] = 0; path = file; }
  } else if (path && !strncmp(path, "file://", 7)) path += 7;
  const int64_t ms = path ? mp4_duration_ms(path, offset) : 0;
  p->duration_ms = ms ? ms : AV_DURATION_MS;
  debugPrintf("[movie] player %d opens %s: %lld ms%s\n", p->index, path ? path : "(no path)",
              (long long)p->duration_ms, ms ? "" : " (length unknown)");
}

uint64_t nier_avpro_call_int(void *player, const char *name, uint64_t arg) {
  Player *p = player; (void)arg;
  if (!strcmp(name, "OpenVideoFromFile")) {
    const int64_t ms = p->duration_ms;             /* set by nier_avpro_open just before */
    reset(p); p->opened = 1;
    p->duration_ms = ms ? ms : AV_DURATION_MS;
    return 1;
  }
  if (!strcmp(name, "GetPlayerIndex")) return (uint64_t)p->index;
  if (!strcmp(name, "CanPlay")) return (uint64_t)p->opened;
  if (!strcmp(name, "HasVideo")) return (uint64_t)(p->opened && g_picture);
  if (!strcmp(name, "GetWidth")) return p->opened && g_picture ? AV_W : 0;
  if (!strcmp(name, "GetHeight")) return p->opened && g_picture ? AV_H : 0;
  if (!strcmp(name, "IsPlaying")) return (uint64_t)p->playing;
  if (!strcmp(name, "IsPaused")) return (uint64_t)p->paused;
  if (!strcmp(name, "IsFinished")) return (uint64_t)p->finished;
  if (!strcmp(name, "IsLooping")) return (uint64_t)p->looping;
  if (!strcmp(name, "IsMuted")) return (uint64_t)p->muted;
  if (!strcmp(name, "GetDurationMs")) return p->opened ? (uint64_t)p->duration_ms : 0;
  if (!strcmp(name, "GetCurrentTimeMs")) { advance(p); return p->position_ns / 1000000u; }
  return 0;   /* no video, no audio, no error, not seeking, not buffering, no frames */
}

float nier_avpro_call_float(void *player, const char *name) {
  const Player *p = player;
  if (!strcmp(name, "GetVolume")) return p->volume;
  if (!strcmp(name, "GetAudioPan")) return p->pan;
  if (!strcmp(name, "GetPlaybackRate")) return p->rate;
  return 0.0f;
}

void nier_avpro_call_void(void *player, const char *name, uint64_t arg) {
  Player *p = player;
  float f; const uint32_t bits = (uint32_t)arg; memcpy(&f, &bits, sizeof f);
  if (!strcmp(name, "Play")) {
    if (!p->opened || p->playing) return;
    if (p->finished) p->position_ns = 0;
    p->playing = 1; p->paused = p->finished = p->updates = 0;
    p->last_ns = rd_now_ns();
    debugPrintf("[movie] player %d play\n", p->index);
  } else if (!strcmp(name, "Pause")) { advance(p); if (p->playing) { p->playing = 0; p->paused = 1; } }
  else if (!strcmp(name, "Stop")) { advance(p); p->playing = p->paused = 0; }
  else if (!strcmp(name, "Seek") || !strcmp(name, "SeekFast")) {
    advance(p);
    const int64_t to = (int32_t)arg < 0 ? 0 : (int32_t)arg;
    p->position_ns = (uint64_t)(to < p->duration_ms ? to : p->duration_ms) * 1000000u;
    if (to < p->duration_ms) p->finished = 0;
  } else if (!strcmp(name, "Update")) { p->updates++; advance(p); }
  else if (!strcmp(name, "CloseVideo")) reset(p);
  else if (!strcmp(name, "SetLooping")) p->looping = (int)(arg & 1);
  else if (!strcmp(name, "MuteAudio")) p->muted = (int)(arg & 1);
  else if (!strcmp(name, "SetVolume")) p->volume = f;
  else if (!strcmp(name, "SetAudioPan")) p->pan = f;
  else if (!strcmp(name, "SetPlaybackRate")) p->rate = f;
}

/* libAVProLocal.so. Each query takes the player index. */
static int32_t n_zero(int32_t index) { (void)index; return 0; }
static int64_t n_duration(int32_t index) { const Player *p = by_index(index); return p && p->opened ? p->duration_ms : 0; }
static float n_rate(int32_t index) { (void)index; return 0.0f; }
static uint8_t n_can_play(int32_t index) { const Player *p = by_index(index); return p && p->opened; }
static int32_t n_width(int32_t index) { const Player *p = by_index(index); return p && p->opened && g_picture ? AV_W : 0; }
static int32_t n_height(int32_t index) { const Player *p = by_index(index); return p && p->opened && g_picture ? AV_H : 0; }
static int32_t n_texture(int32_t index) { const Player *p = by_index(index); return p && p->opened ? (int32_t)g_picture : 0; }
static int32_t n_frames(int32_t index) {
  const Player *p = by_index(index);
  if (!p || !g_picture) return 0;
  return (int32_t)(p->position_ns / 33333333u) + 1;      /* as if 30 pictures a second */
}

/* GL.IssuePluginEvent target: runs on the render thread, where the picture can be made. The
 * engine tracks which texture is bound, so the binding is put back. */
static void n_render_event(int32_t id) {
  (void)id;
  if (g_picture) return;
  static uint8_t black[AV_W * AV_H * 4];
  for (int i = 0; i < AV_W * AV_H; i++) black[i * 4 + 3] = 255;
  GLint bound = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
  GLuint tex = 0;
  glGenTextures(1, &tex);
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, AV_W, AV_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, black);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glBindTexture(GL_TEXTURE_2D, (GLuint)bound);
  g_picture = tex;
  debugPrintf("[movie] black picture ready (texture %u)\n", (unsigned)tex);
}
static void *n_render_event_func(void) { return (void *)n_render_event; }
static void n_nothing(void) {}

void *nier_avpro_lookup(const char *symbol) {
  static const struct { const char *name; void *fn; } exports[] = {
    { "_GetWidth", n_width }, { "_GetHeight", n_height }, { "_GetTextureHandle", n_texture },
    { "_GetLastErrorCode", n_zero }, { "_GetFrameCount", n_frames }, { "_GetDuration", n_duration },
    { "_GetVideoDisplayRate", n_rate }, { "_CanPlay", n_can_play },
    { "GetRenderEventFunc", n_render_event_func }, { "UnityRenderEvent", n_render_event },
    { "FillAudioData", n_nothing }, { "UnitySetGraphicsDevice", n_nothing }, { "OnGraphicsDeviceEvent", n_nothing },
  };
  for (unsigned i = 0; i < sizeof exports / sizeof *exports; i++)
    if (!strcmp(symbol, exports[i].name)) return exports[i].fn;
  return NULL;
}
