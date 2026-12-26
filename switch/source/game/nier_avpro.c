/* nier_avpro.c -- stand-in for the AVPro Video Android player. See nier_avpro.h.
 *
 * What the game's C# (RenderHeads.Media.AVProVideo.MediaPlayer) needs to move on: Started is
 * raised on an update where IsPlaying is true, FinishedPlaying on a later one where IsFinished
 * is true. So a playing movie stays playing for one Update() and finishes on the next, the
 * sequence the Windows host delivers for a movie it cannot time. MIT (see LICENSE). */
#include <stdlib.h>
#include <string.h>

#include "nier_avpro.h"
#include "util.h"

#define AV_TAG          0x4156504cu   /* "AVPL" */
#define AV_MAX_PLAYERS  32            /* live at once, by index, for the native calls */
#define AV_DURATION_MS  1000          /* reported length of every movie */
#define AV_UPDATES      2             /* updates a movie stays "playing" */

typedef struct {
  uint32_t tag;
  int index, opened, playing, paused, finished, looping, muted, updates;
  float volume, pan, rate;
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

static void reset(Player *p) { p->opened = p->playing = p->paused = p->finished = p->updates = 0; }

uint64_t nier_avpro_call_int(void *player, const char *name, uint64_t arg) {
  Player *p = player; (void)arg;
  if (!strcmp(name, "OpenVideoFromFile")) {
    reset(p); p->opened = 1;
    debugPrintf("[movie] player %d opened (not decoded: it will finish at once)\n", p->index);
    return 1;
  }
  if (!strcmp(name, "GetPlayerIndex")) return (uint64_t)p->index;
  if (!strcmp(name, "CanPlay")) return (uint64_t)p->opened;
  if (!strcmp(name, "IsPlaying")) return (uint64_t)p->playing;
  if (!strcmp(name, "IsPaused")) return (uint64_t)p->paused;
  if (!strcmp(name, "IsFinished")) return (uint64_t)p->finished;
  if (!strcmp(name, "IsLooping")) return (uint64_t)p->looping;
  if (!strcmp(name, "IsMuted")) return (uint64_t)p->muted;
  if (!strcmp(name, "GetDurationMs")) return p->opened ? AV_DURATION_MS : 0;
  if (!strcmp(name, "GetCurrentTimeMs")) return p->finished ? AV_DURATION_MS : 0;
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
    p->playing = 1; p->paused = p->finished = p->updates = 0;
    debugPrintf("[movie] player %d play\n", p->index);
  } else if (!strcmp(name, "Pause")) { if (p->playing) { p->playing = 0; p->paused = 1; } }
  else if (!strcmp(name, "Stop")) { p->playing = p->paused = 0; }
  else if (!strcmp(name, "Seek") || !strcmp(name, "SeekFast")) { if ((int32_t)arg < AV_DURATION_MS) p->finished = 0; }
  else if (!strcmp(name, "Update")) {
    if (!p->playing || p->looping || ++p->updates < AV_UPDATES) return;
    p->playing = 0; p->finished = 1;
    debugPrintf("[movie] player %d finished\n", p->index);
  } else if (!strcmp(name, "CloseVideo")) reset(p);
  else if (!strcmp(name, "SetLooping")) p->looping = (int)(arg & 1);
  else if (!strcmp(name, "MuteAudio")) p->muted = (int)(arg & 1);
  else if (!strcmp(name, "SetVolume")) p->volume = f;
  else if (!strcmp(name, "SetAudioPan")) p->pan = f;
  else if (!strcmp(name, "SetPlaybackRate")) p->rate = f;
}

/* libAVProLocal.so. Each query takes the player index. */
static int32_t n_zero(int32_t index) { (void)index; return 0; }
static int64_t n_duration(int32_t index) { const Player *p = by_index(index); return p && p->opened ? AV_DURATION_MS : 0; }
static float n_rate(int32_t index) { (void)index; return 0.0f; }
static uint8_t n_can_play(int32_t index) { const Player *p = by_index(index); return p && p->opened; }
static void n_render_event(int32_t id) { (void)id; }           /* GL.IssuePluginEvent target */
static void *n_render_event_func(void) { return (void *)n_render_event; }
static void n_nothing(void) {}

void *nier_avpro_lookup(const char *symbol) {
  static const struct { const char *name; void *fn; } exports[] = {
    { "_GetWidth", n_zero }, { "_GetHeight", n_zero }, { "_GetTextureHandle", n_zero },
    { "_GetLastErrorCode", n_zero }, { "_GetFrameCount", n_zero }, { "_GetDuration", n_duration },
    { "_GetVideoDisplayRate", n_rate }, { "_CanPlay", n_can_play },
    { "GetRenderEventFunc", n_render_event_func }, { "UnityRenderEvent", n_render_event },
    { "FillAudioData", n_nothing }, { "UnitySetGraphicsDevice", n_nothing }, { "OnGraphicsDeviceEvent", n_nothing },
  };
  for (unsigned i = 0; i < sizeof exports / sizeof *exports; i++)
    if (!strcmp(symbol, exports[i].name)) return exports[i].fn;
  return NULL;
}
