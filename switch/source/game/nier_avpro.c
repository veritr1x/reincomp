/* nier_avpro.c -- the AVPro Video Android player, played by nier_movie.c. See nier_avpro.h.
 *
 * The game's screens follow the movie's clock, not only its end -- the chapter title's picture
 * book waits until the playback time passes 3.7 or 5.1 s and takes the player apart when the
 * movie ends first -- so the clock runs in real time from Play to the movie's length, and
 * FinishedPlaying comes only then. Pictures and sound follow that clock.
 *
 * Each player has a texture of the movie's size, made and filled on the render thread at the
 * plugin event; a movie does not start counting before it exists. A file that cannot be
 * decoded is a black picture that lasts 6 s.
 *
 * Three threads meet here: the game's (the calls), the render thread (the pictures) and the
 * sound thread (the mix). g_lock guards which movie a player has; the rest is plain numbers.
 * MIT (see LICENSE). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <GLES3/gl3.h>

#include "nier_avpro.h"
#include "nier_movie.h"
#include "rd_platform.h"
#include "util.h"

#define AV_TAG          0x4156504cu   /* "AVPL" */
#define AV_MAX_PLAYERS  32            /* live at once, by index, for the native calls */
#define AV_DURATION_MS  6000          /* length of a movie that cannot be decoded */
#define AV_WAIT_UPDATES 300           /* updates the clock waits for the picture, at most */
#define AV_W            64            /* the black picture, 16:9 */
#define AV_H            36
#define AV_DEAD         16            /* textures waiting for the render thread to delete them */

static GLuint g_black;                /* 0 until the render thread has made it */
static Mutex g_lock;
static GLuint g_dead[AV_DEAD];
static int g_dead_n;
static int g_rate = 48000;            /* the sound output's, as the mixer last said */

typedef struct {
  uint32_t tag;
  int index, opened, playing, paused, finished, looping, muted, updates;
  float volume, pan, rate;
  int64_t duration_ms;
  uint64_t position_ns, last_ns;      /* playback time, and when it was last brought up to date */
  uint64_t loops;                     /* times the movie has started over */
  NierMovie *movie;                   /* NULL: the black picture */
  GLuint tex;                         /* the movie's picture; render thread */
  int shown;                          /* pictures put into it */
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

static GLuint picture_of(const Player *p) { return p->movie ? p->tex : g_black; }
static int width_of(const Player *p)  { return p->movie ? nier_movie_width(p->movie) : AV_W; }
static int height_of(const Player *p) { return p->movie ? nier_movie_height(p->movie) : AV_H; }

/* Closes the movie; its texture is left for the render thread to delete. */
static void reset(Player *p) {
  mutexLock(&g_lock);
  NierMovie *m = p->movie;
  p->movie = NULL;
  if (p->tex && g_dead_n < AV_DEAD) g_dead[g_dead_n++] = p->tex;
  p->tex = 0;
  mutexUnlock(&g_lock);
  nier_movie_close(m);
  p->opened = p->playing = p->paused = p->finished = p->updates = p->shown = 0;
  p->position_ns = 0; p->loops = 0;
}

/* The playback time now, counting every earlier round of a looping movie. */
static int64_t total_ms(const Player *p) {
  uint64_t ns = p->position_ns;
  if (p->playing && picture_of(p)) ns += (uint64_t)((double)(rd_now_ns() - p->last_ns) * (p->rate > 0.0f ? p->rate : 1.0f));
  return (int64_t)(p->loops * (uint64_t)p->duration_ms + ns / 1000000u);
}

/* Brings the playback time up to now; the movie finishes when it reaches the length. */
static void advance(Player *p) {
  if (!p->playing) return;
  const uint64_t now = rd_now_ns();
  if (!picture_of(p) && p->updates < AV_WAIT_UPDATES) { p->last_ns = now; return; }
  const float rate = p->rate > 0.0f ? p->rate : 1.0f;
  p->position_ns += (uint64_t)((double)(now - p->last_ns) * rate);
  p->last_ns = now;
  const uint64_t end = (uint64_t)p->duration_ms * 1000000u;
  if (p->position_ns < end) return;
  if (p->looping) { p->loops += p->position_ns / (end ? end : 1); p->position_ns %= end ? end : 1; return; }
  p->position_ns = end;
  p->playing = 0; p->finished = 1;
  debugPrintf("[movie] player %d finished\n", p->index);
}

void nier_avpro_open(void *player, const char *path, int64_t offset) {
  Player *p = player;
  reset(p);
  /* A movie inside the APK comes as "jar:file://<apk>!/assets/..."; Android finds it in there. */
  char file[512];
  const char *entry = NULL;
  if (path && !strncmp(path, "jar:file://", 11)) {
    const char *bang = strstr(path, "!/");
    const size_t n = bang ? (size_t)(bang - (path + 11)) : strlen(path + 11);
    if (bang) entry = bang + 2;
    if (n < sizeof file) { memcpy(file, path + 11, n); file[n] = 0; path = file; }
  } else if (path && !strncmp(path, "file://", 7)) path += 7;
  NierMovie *m = path ? nier_movie_open(path, entry, offset, g_rate) : NULL;
  if (m) nier_movie_set_looping(m, p->looping);
  const int64_t ms = m ? nier_movie_duration_ms(m) : 0;
  p->duration_ms = ms > 0 ? ms : AV_DURATION_MS;
  mutexLock(&g_lock);
  p->movie = m;
  mutexUnlock(&g_lock);
  p->opened = 1;
  debugPrintf("[movie] player %d opens %s: %lld ms%s\n", p->index, path ? path : "(no path)",
              (long long)p->duration_ms, m ? "" : " (black picture)");
}

uint64_t nier_avpro_call_int(void *player, const char *name, uint64_t arg) {
  Player *p = player; (void)arg;
  if (!strcmp(name, "OpenVideoFromFile")) return (uint64_t)p->opened;   /* nier_avpro_open ran just before */
  if (!strcmp(name, "GetPlayerIndex")) return (uint64_t)p->index;
  if (!strcmp(name, "CanPlay")) return (uint64_t)p->opened;
  if (!strcmp(name, "HasVideo")) return (uint64_t)(p->opened && picture_of(p));
  if (!strcmp(name, "HasAudio")) return 0;        /* mixed here, not handed to the game */
  if (!strcmp(name, "GetWidth")) return p->opened && picture_of(p) ? (uint64_t)width_of(p) : 0;
  if (!strcmp(name, "GetHeight")) return p->opened && picture_of(p) ? (uint64_t)height_of(p) : 0;
  if (!strcmp(name, "IsPlaying")) return (uint64_t)p->playing;
  if (!strcmp(name, "IsPaused")) return (uint64_t)p->paused;
  if (!strcmp(name, "IsFinished")) return (uint64_t)p->finished;
  if (!strcmp(name, "IsLooping")) return (uint64_t)p->looping;
  if (!strcmp(name, "IsMuted")) return (uint64_t)p->muted;
  if (!strcmp(name, "GetDurationMs")) return p->opened ? (uint64_t)p->duration_ms : 0;
  if (!strcmp(name, "GetCurrentTimeMs")) { advance(p); return p->position_ns / 1000000u; }
  return 0;   /* no error, not seeking, not buffering */
}

float nier_avpro_call_float(void *player, const char *name) {
  const Player *p = player;
  if (!strcmp(name, "GetVolume")) return p->volume;
  if (!strcmp(name, "GetAudioPan")) return p->pan;
  if (!strcmp(name, "GetPlaybackRate")) return p->rate;
  return 0.0f;
}

/* The decoder goes to where the clock now is. */
static void movie_follows(Player *p) {
  if (p->movie) nier_movie_seek(p->movie, (int64_t)(p->loops * (uint64_t)p->duration_ms + p->position_ns / 1000000u));
}

void nier_avpro_call_void(void *player, const char *name, uint64_t arg) {
  Player *p = player;
  float f; const uint32_t bits = (uint32_t)arg; memcpy(&f, &bits, sizeof f);
  if (!strcmp(name, "Play")) {
    if (!p->opened || p->playing) return;
    if (p->finished) { p->position_ns = 0; movie_follows(p); }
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
    movie_follows(p);
  } else if (!strcmp(name, "Update")) { p->updates++; advance(p); }
  else if (!strcmp(name, "CloseVideo")) { reset(p); debugPrintf("[movie] player %d closed\n", p->index); }
  else if (!strcmp(name, "SetLooping")) { p->looping = (int)(arg & 1); if (p->movie) nier_movie_set_looping(p->movie, p->looping); }
  else if (!strcmp(name, "MuteAudio")) p->muted = (int)(arg & 1);
  else if (!strcmp(name, "SetVolume")) p->volume = f;
  else if (!strcmp(name, "SetAudioPan")) p->pan = f;
  else if (!strcmp(name, "SetPlaybackRate")) p->rate = f;
}

/* The sound thread: every playing movie's sound joins the game's. */
void nier_avpro_mix(int32_t *acc, int frames, int rate) {
  g_rate = rate;
  mutexLock(&g_lock);
  for (int i = 0; i < AV_MAX_PLAYERS; i++) {
    Player *p = g_players[i];
    if (p && p->movie && p->playing && !p->muted && p->tex)
      nier_movie_mix(p->movie, acc, frames, total_ms(p), p->volume);
  }
  mutexUnlock(&g_lock);
}

/* libAVProLocal.so. Each query takes the player index. */
static int32_t n_zero(int32_t index) { (void)index; return 0; }
static int64_t n_duration(int32_t index) { const Player *p = by_index(index); return p && p->opened ? p->duration_ms : 0; }
static float n_rate(int32_t index) { (void)index; return 0.0f; }
static uint8_t n_can_play(int32_t index) { const Player *p = by_index(index); return p && p->opened; }
static int32_t n_width(int32_t index) { const Player *p = by_index(index); return p && p->opened && picture_of(p) ? width_of(p) : 0; }
static int32_t n_height(int32_t index) { const Player *p = by_index(index); return p && p->opened && picture_of(p) ? height_of(p) : 0; }
static int32_t n_texture(int32_t index) { const Player *p = by_index(index); return p && p->opened ? (int32_t)picture_of(p) : 0; }
static int32_t n_frames(int32_t index) {
  const Player *p = by_index(index);
  if (!p || !picture_of(p)) return 0;
  return p->movie ? p->shown : (int32_t)(p->position_ns / 33333333u) + 1;   /* black: as if 30 a second */
}

static GLuint new_texture(int w, int h, const uint8_t *rgba) {
  GLuint tex = 0;
  glGenTextures(1, &tex);
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  return tex;
}

/* GL.IssuePluginEvent target: runs on the render thread, where textures can be made and
 * filled. The engine tracks what is bound, so the bindings are put back. */
static void n_render_event(int32_t id) {
  (void)id;
  GLint bound = 0, unpack = 0, align = 4, row = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
  glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpack);
  glGetIntegerv(GL_UNPACK_ALIGNMENT, &align);
  glGetIntegerv(GL_UNPACK_ROW_LENGTH, &row);
  if (unpack) glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);

  if (!g_black) {
    static uint8_t black[AV_W * AV_H * 4];
    for (int i = 0; i < AV_W * AV_H; i++) black[i * 4 + 3] = 255;
    g_black = new_texture(AV_W, AV_H, black);
  }
  mutexLock(&g_lock);
  if (g_dead_n) { glDeleteTextures(g_dead_n, g_dead); g_dead_n = 0; }
  for (int i = 0; i < AV_MAX_PLAYERS; i++) {
    Player *p = g_players[i];
    if (!p || !p->movie) continue;
    const int w = nier_movie_width(p->movie), h = nier_movie_height(p->movie);
    const uint8_t *rgba = nier_movie_picture(p->movie, total_ms(p));
    if (!p->tex) {
      if (!rgba) continue;                         /* made with the first picture, not before */
      p->tex = new_texture(w, h, rgba);
      debugPrintf("[movie] player %d shows its first picture (texture %u, %dx%d)\n", p->index, (unsigned)p->tex, w, h);
    } else if (rgba) {
      glBindTexture(GL_TEXTURE_2D, p->tex);
      glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    }
    if (rgba) p->shown++;
  }
  mutexUnlock(&g_lock);

  glPixelStorei(GL_UNPACK_ALIGNMENT, align);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, row);
  if (unpack) glBindBuffer(GL_PIXEL_UNPACK_BUFFER, (GLuint)unpack);
  glBindTexture(GL_TEXTURE_2D, (GLuint)bound);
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
