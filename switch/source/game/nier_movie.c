/* nier_movie.c -- see nier_movie.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>

#include "nier_movie.h"
#include "rd_zip.h"
#include "libc_shim.h"   /* fopen_fake / fclose_fake: newlib's file table is not thread-safe */
#include "util.h"        /* debugPrintf */

#define MV_PICTURES    4             /* kept ahead of the clock */
#define MV_LONG_SIDE   1280          /* pictures are scaled down to this; the screen is 720p or 1080p */
#define MV_SOUND_SECS  4             /* sound kept ahead, at most */
#define MV_IO_BUFFER   (64 * 1024)
#define MV_STACK       (2 * 1024 * 1024)
#define MV_PRIO        0x2C          /* the engine's own priority */
#define MV_CORE        1             /* the engine's threads are on core 0, the sound on core 2 */
#define MV_LATE_MS     200           /* a picture this far behind the clock is not converted */
#define MV_SYNC_MS     150           /* sound this far from the clock is pulled back to it */
#define MV_FLIP        1             /* bottom row first: what a GL texture wants */

enum { PIC_FREE, PIC_WRITING, PIC_READY, PIC_SHOWN };

struct NierMovie {
  /* the file */
  FILE *file;
  int64_t base, size, pos, file_pos;
  AVIOContext *io;
  AVFormatContext *fmt;
  AVCodecContext *vdec, *adec;
  int vstream, astream;
  struct SwsContext *sws;
  SwrContext *swr;
  AVFrame *frame;
  AVPacket *packet;
  int w, h, rate;
  int64_t duration_ms;

  Thread thread;
  int thread_made;
  volatile int stop, looping;
  volatile int64_t clock_ms;         /* the last total time asked for */

  Mutex lock;                        /* everything below */
  int64_t seek_ms;                   /* total time to go to, or -1 */
  int64_t loop_base_ms;              /* total time at which the current pass through the file began */
  struct { int state; int64_t ms; uint8_t *rgba; } pic[MV_PICTURES];
  int16_t *sound;                    /* ring of stereo frames */
  int sound_cap, sound_head, sound_len;
  int64_t sound_ms;                  /* total time of the first frame put in since the ring was empty */
  int64_t sound_done;                /* frames taken out since then */
  int sound_timed;                   /* sound_ms is set for what is in the ring */
};

/* ---- reading the file ---------------------------------------------------- */

static uint32_t be32(const uint8_t *b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }

/* How many bytes the MP4 at `base` takes: its top-level boxes, one after the other. A movie
 * inside the APK is followed by other files, which the reader must not run into. */
static int64_t mp4_extent(FILE *f, int64_t base, int64_t file_size) {
  static const char known[][5] = { "ftyp", "moov", "mdat", "free", "skip", "wide", "uuid", "moof",
                                   "mfra", "meta", "sidx", "styp", "pdin" };
  int64_t pos = base;
  for (int boxes = 0; boxes < 4096 && pos + 8 <= file_size; boxes++) {
    uint8_t h[16] = { 0 };
    if (fseeko(f, (off_t)pos, SEEK_SET) || fread(h, 1, 16, f) < 8) break;
    int ok = 0;
    for (unsigned i = 0; i < sizeof known / sizeof *known; i++) ok |= !memcmp(h + 4, known[i], 4);
    if (!ok || (pos == base && memcmp(h + 4, "ftyp", 4))) break;
    int64_t size = be32(h);
    if (size == 1) size = (int64_t)((uint64_t)be32(h + 8) << 32 | be32(h + 12));
    else if (size == 0) size = file_size - pos;
    if (size < 8 || pos + size > file_size) break;
    pos += size;
  }
  return pos > base ? pos - base : file_size - base;
}

static int io_read(void *opaque, uint8_t *buf, int n) {
  NierMovie *m = opaque;
  if (m->pos >= m->size) return AVERROR_EOF;
  if (n > m->size - m->pos) n = (int)(m->size - m->pos);
  if (m->file_pos != m->base + m->pos && fseeko(m->file, (off_t)(m->base + m->pos), SEEK_SET)) return AVERROR(EIO);
  const size_t got = fread(buf, 1, (size_t)n, m->file);
  m->pos += (int64_t)got;
  m->file_pos = m->base + m->pos;
  return got ? (int)got : AVERROR_EOF;
}

static int64_t io_seek(void *opaque, int64_t offset, int whence) {
  NierMovie *m = opaque;
  if (whence & AVSEEK_SIZE) return m->size;
  whence &= ~AVSEEK_FORCE;
  const int64_t to = whence == SEEK_SET ? offset : whence == SEEK_CUR ? m->pos + offset :
                     whence == SEEK_END ? m->size + offset : -1;
  if (to < 0) return AVERROR(EINVAL);
  m->pos = to;
  return to;
}

/* ---- pictures and sound kept ahead --------------------------------------- */

static void drop_kept(NierMovie *m) {             /* with the lock held */
  for (int i = 0; i < MV_PICTURES; i++)
    if (m->pic[i].state == PIC_READY) m->pic[i].state = PIC_FREE;
  m->sound_head = m->sound_len = 0;
  m->sound_timed = 0;
}

static int free_picture(NierMovie *m) {
  int at = -1;
  mutexLock(&m->lock);
  for (int i = 0; i < MV_PICTURES && at < 0; i++)
    if (m->pic[i].state == PIC_FREE) { m->pic[i].state = PIC_WRITING; at = i; }
  mutexUnlock(&m->lock);
  return at;
}

static int64_t stream_ms(const AVStream *st, int64_t pts) {
  if (pts == AV_NOPTS_VALUE) return 0;
  const int64_t start = st->start_time == AV_NOPTS_VALUE ? 0 : st->start_time;
  return av_rescale_q(pts - start, st->time_base, (AVRational){ 1, 1000 });
}

static void keep_picture(NierMovie *m, const AVFrame *f, int slot) {
  const int64_t ms = m->loop_base_ms + stream_ms(m->fmt->streams[m->vstream], f->best_effort_timestamp);
  int late = m->clock_ms - ms > MV_LATE_MS;
  if (!late) {
    m->sws = sws_getCachedContext(m->sws, f->width, f->height, f->format, m->w, m->h, AV_PIX_FMT_RGBA,
                                  SWS_FAST_BILINEAR, NULL, NULL, NULL);
    if (m->sws) {
      uint8_t *rows[4] = { m->pic[slot].rgba + (MV_FLIP ? (size_t)(m->h - 1) * m->w * 4 : 0), NULL, NULL, NULL };
      const int stride[4] = { MV_FLIP ? -m->w * 4 : m->w * 4, 0, 0, 0 };
      sws_scale(m->sws, (const uint8_t *const *)f->data, f->linesize, 0, f->height, rows, stride);
    } else late = 1;
  }
  mutexLock(&m->lock);
  m->pic[slot].ms = ms;
  m->pic[slot].state = late || m->seek_ms >= 0 ? PIC_FREE : PIC_READY;
  mutexUnlock(&m->lock);
  /* Far behind: pictures nothing else depends on are not decoded until the clock is caught. */
  m->vdec->skip_frame = m->clock_ms - ms > 2 * MV_LATE_MS ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
}

static void keep_sound(NierMovie *m, const AVFrame *f) {
  int16_t buf[8192 * 2];
  uint8_t *out[1] = { (uint8_t *)buf };
  const uint8_t **in = (const uint8_t **)f->extended_data;
  int in_n = f->nb_samples;
  const int64_t ms = m->loop_base_ms + stream_ms(m->fmt->streams[m->astream], f->best_effort_timestamp);
  for (;;) {
    const int got = swr_convert(m->swr, out, 8192, in, in_n);
    if (got <= 0) break;
    mutexLock(&m->lock);
    if (m->seek_ms < 0) {
      if (!m->sound_len && !m->sound_timed) { m->sound_ms = ms; m->sound_done = 0; m->sound_timed = 1; }
      for (int i = 0; i < got && m->sound_len < m->sound_cap; i++, m->sound_len++) {
        const int at = (m->sound_head + m->sound_len) % m->sound_cap;
        m->sound[at * 2] = buf[i * 2]; m->sound[at * 2 + 1] = buf[i * 2 + 1];
      }
    }
    mutexUnlock(&m->lock);
    in = NULL; in_n = 0;                           /* what the converter still holds */
  }
}

static void decode(NierMovie *m, AVCodecContext *dec, const AVPacket *pkt) {
  if (avcodec_send_packet(dec, pkt) < 0) return;
  while (!m->stop) {
    if (dec == m->vdec) {
      int slot;
      while ((slot = free_picture(m)) < 0) {       /* enough kept ahead: wait for the clock */
        if (m->stop || m->seek_ms >= 0) return;
        svcSleepThread(2000000);
      }
      if (avcodec_receive_frame(dec, m->frame) < 0) {
        mutexLock(&m->lock); m->pic[slot].state = PIC_FREE; mutexUnlock(&m->lock);
        return;
      }
      keep_picture(m, m->frame, slot);
    } else {
      if (avcodec_receive_frame(dec, m->frame) < 0) return;
      keep_sound(m, m->frame);
    }
    av_frame_unref(m->frame);
  }
}

static void go_to(NierMovie *m, int64_t total_ms) {
  const int64_t len = m->duration_ms > 0 ? m->duration_ms : 1;
  const int64_t in_ms = total_ms % len;
  av_seek_frame(m->fmt, -1, in_ms * (AV_TIME_BASE / 1000), AVSEEK_FLAG_BACKWARD);
  if (m->vdec) avcodec_flush_buffers(m->vdec);
  if (m->adec) avcodec_flush_buffers(m->adec);
  mutexLock(&m->lock);
  m->loop_base_ms = total_ms - in_ms;
  drop_kept(m);
  m->seek_ms = -1;
  mutexUnlock(&m->lock);
}

static void decode_main(void *arg) {
  NierMovie *m = arg;
  int ended = 0;
  while (!m->stop) {
    if (m->seek_ms >= 0) { go_to(m, m->seek_ms); ended = 0; }
    if (ended) {
      if (!m->looping) { svcSleepThread(5000000); continue; }
      /* Round again: the next pass starts where this one's length ends. */
      av_seek_frame(m->fmt, -1, 0, AVSEEK_FLAG_BACKWARD);
      if (m->vdec) avcodec_flush_buffers(m->vdec);
      if (m->adec) avcodec_flush_buffers(m->adec);
      mutexLock(&m->lock); m->loop_base_ms += m->duration_ms; mutexUnlock(&m->lock);
      ended = 0;
    }
    const int r = av_read_frame(m->fmt, m->packet);
    if (r < 0) {                                   /* the end: what the decoders still hold */
      if (m->vdec) decode(m, m->vdec, NULL);
      if (m->adec) decode(m, m->adec, NULL);
      ended = 1;
      continue;
    }
    if (m->packet->stream_index == m->vstream) decode(m, m->vdec, m->packet);
    else if (m->adec && m->packet->stream_index == m->astream) decode(m, m->adec, m->packet);
    av_packet_unref(m->packet);
  }
}

/* ---- open / close -------------------------------------------------------- */

static AVCodecContext *open_decoder(const AVStream *st) {
  const AVCodec *codec = avcodec_find_decoder(st->codecpar->codec_id);
  AVCodecContext *dec = codec ? avcodec_alloc_context3(codec) : NULL;
  if (!dec) return NULL;
  dec->thread_count = 1;
  if (avcodec_parameters_to_context(dec, st->codecpar) < 0 || avcodec_open2(dec, codec, NULL) < 0)
    avcodec_free_context(&dec);
  return dec;
}

NierMovie *nier_movie_open(const char *path, const char *entry, int64_t offset, int rate) {
  NierMovie *m = calloc(1, sizeof *m);
  if (!m) return NULL;
  mutexInit(&m->lock);
  m->seek_ms = -1; m->vstream = m->astream = -1; m->rate = rate > 0 ? rate : 48000;
  const char *why = "the file does not open";
  m->file = fopen_fake(path, "rb");
  if (!m->file) goto fail;
  fseeko(m->file, 0, SEEK_END);
  const int64_t file_size = (int64_t)ftello(m->file);
  if (entry) {
    rd_zip_entry e;
    why = "it is not stored plain in the APK";
    if (rd_zip_find(m->file, entry, &e) || e.method != 0) goto fail;
    m->base = (int64_t)e.data_offset;
    m->size = (int64_t)e.size;
  } else {
    m->base = offset > 0 && offset < file_size ? offset : 0;
    m->size = mp4_extent(m->file, m->base, file_size);
  }
  m->file_pos = -1;

  why = "FFmpeg does not read it";
  uint8_t *iobuf = av_malloc(MV_IO_BUFFER);
  m->io = iobuf ? avio_alloc_context(iobuf, MV_IO_BUFFER, 0, m, io_read, NULL, io_seek) : NULL;
  m->fmt = avformat_alloc_context();
  if (!m->io || !m->fmt) { if (!m->io) av_free(iobuf); goto fail; }
  m->fmt->pb = m->io;
  int err = avformat_open_input(&m->fmt, NULL, NULL, NULL);
  if (err < 0) m->fmt = NULL;
  else err = avformat_find_stream_info(m->fmt, NULL);
  if (err < 0) {
    char text[96] = "";
    av_strerror(err, text, sizeof text);
    debugPrintf("[movie] FFmpeg: %s (offset %lld, %lld bytes of %lld)\n", text, (long long)m->base,
                (long long)m->size, (long long)file_size);
    goto fail;
  }

  why = "no picture stream it can decode";
  m->vstream = av_find_best_stream(m->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
  if (m->vstream < 0) goto fail;
  m->vdec = open_decoder(m->fmt->streams[m->vstream]);
  if (!m->vdec || m->vdec->width <= 0 || m->vdec->height <= 0) goto fail;
  m->astream = av_find_best_stream(m->fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
  if (m->astream >= 0) m->adec = open_decoder(m->fmt->streams[m->astream]);
  if (m->adec) {
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    if (swr_alloc_set_opts2(&m->swr, &stereo, AV_SAMPLE_FMT_S16, m->rate, &m->adec->ch_layout,
                            m->adec->sample_fmt, m->adec->sample_rate, 0, NULL) < 0 || swr_init(m->swr) < 0) {
      swr_free(&m->swr);
      avcodec_free_context(&m->adec);                /* a movie without its sound still plays */
    }
  }

  /* Pictures no larger than the screen needs, with even sides. */
  const int vw = m->vdec->width, vh = m->vdec->height;
  const int longest = vw > vh ? vw : vh;
  m->w = longest > MV_LONG_SIDE ? (int)((int64_t)vw * MV_LONG_SIDE / longest) : vw;
  m->h = longest > MV_LONG_SIDE ? (int)((int64_t)vh * MV_LONG_SIDE / longest) : vh;
  m->w &= ~1; m->h &= ~1;
  m->duration_ms = m->fmt->duration > 0 ? m->fmt->duration / (AV_TIME_BASE / 1000) : 0;

  why = "out of memory";
  m->frame = av_frame_alloc();
  m->packet = av_packet_alloc();
  m->sound_cap = m->rate * MV_SOUND_SECS;
  m->sound = m->adec ? malloc((size_t)m->sound_cap * 2 * sizeof(int16_t)) : NULL;
  int ok = m->frame && m->packet && (!m->adec || m->sound);
  for (int i = 0; i < MV_PICTURES && ok; i++) {
    m->pic[i].rgba = calloc((size_t)m->w * m->h, 4);
    ok = m->pic[i].rgba != NULL;
  }
  if (!ok) goto fail;

  why = "its thread does not start";
  u64 mask = 0;
  if (R_FAILED(svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0))) mask = 0;
  const int core = (mask & (1ull << MV_CORE)) ? MV_CORE : -2;
  if (R_FAILED(threadCreate(&m->thread, decode_main, m, NULL, MV_STACK, MV_PRIO, core))) goto fail;
  m->thread_made = 1;
  if (R_FAILED(threadStart(&m->thread))) goto fail;
  debugPrintf("[movie] %s%s%s: %dx%d %s shown as %dx%d, %s, %lld ms, %lld bytes\n", path, entry ? " > " : "", entry ? entry : "", vw, vh,
              avcodec_get_name(m->vdec->codec_id), m->w, m->h,
              m->adec ? avcodec_get_name(m->adec->codec_id) : "no sound",
              (long long)m->duration_ms, (long long)m->size);
  return m;

fail:
  debugPrintf("[movie] %s%s%s is not played: %s\n", path, entry ? " > " : "", entry ? entry : "", why);
  if (m->thread_made) { threadClose(&m->thread); m->thread_made = 0; }
  nier_movie_close(m);
  return NULL;
}

void nier_movie_close(NierMovie *m) {
  if (!m) return;
  if (m->thread_made) {
    m->stop = 1;
    threadWaitForExit(&m->thread);
    threadClose(&m->thread);
  }
  sws_freeContext(m->sws);
  swr_free(&m->swr);
  avcodec_free_context(&m->vdec);
  avcodec_free_context(&m->adec);
  av_frame_free(&m->frame);
  av_packet_free(&m->packet);
  if (m->fmt) avformat_close_input(&m->fmt);
  if (m->io) { av_freep(&m->io->buffer); avio_context_free(&m->io); }
  if (m->file) fclose_fake(m->file);
  for (int i = 0; i < MV_PICTURES; i++) free(m->pic[i].rgba);
  free(m->sound);
  free(m);
}

int     nier_movie_width(const NierMovie *m)       { return m->w; }
int     nier_movie_height(const NierMovie *m)      { return m->h; }
int64_t nier_movie_duration_ms(const NierMovie *m) { return m->duration_ms; }
void    nier_movie_set_looping(NierMovie *m, int looping) { m->looping = looping; }

void nier_movie_seek(NierMovie *m, int64_t total_ms) {
  mutexLock(&m->lock);
  m->seek_ms = total_ms < 0 ? 0 : total_ms;
  drop_kept(m);
  mutexUnlock(&m->lock);
  m->clock_ms = total_ms;
}

/* ---- the player's side --------------------------------------------------- */

const uint8_t *nier_movie_picture(NierMovie *m, int64_t total_ms) {
  m->clock_ms = total_ms;
  int best = -1;
  mutexLock(&m->lock);
  for (int i = 0; i < MV_PICTURES; i++)
    if (m->pic[i].state == PIC_READY && m->pic[i].ms <= total_ms && (best < 0 || m->pic[i].ms > m->pic[best].ms))
      best = i;
  if (best >= 0) {
    for (int i = 0; i < MV_PICTURES; i++)          /* the one shown before, and those passed over */
      if (i != best && (m->pic[i].state == PIC_SHOWN || (m->pic[i].state == PIC_READY && m->pic[i].ms < m->pic[best].ms)))
        m->pic[i].state = PIC_FREE;
    m->pic[best].state = PIC_SHOWN;
  }
  mutexUnlock(&m->lock);
  return best >= 0 ? m->pic[best].rgba : NULL;
}

void nier_movie_mix(NierMovie *m, int32_t *acc, int frames, int64_t total_ms, float volume) {
  if (!m->sound) return;
  const int32_t gain = (int32_t)(volume * 256.0f);
  mutexLock(&m->lock);
  if (m->sound_timed && m->seek_ms < 0) {
    /* Sound that fell behind the clock is skipped; sound that is early waits for it. */
    const int64_t off = total_ms - (m->sound_ms + m->sound_done * 1000 / m->rate);
    int skip = 0, wait = 0;
    if (off > MV_SYNC_MS) skip = (int)(off * m->rate / 1000);
    else if (off < -MV_SYNC_MS) wait = (int)(-off * m->rate / 1000);
    if (skip > m->sound_len) skip = m->sound_len;
    m->sound_head = (m->sound_head + skip) % m->sound_cap;
    m->sound_len -= skip;
    m->sound_done += skip;
    int n = wait < frames ? frames - wait : 0;
    if (n > m->sound_len) n = m->sound_len;
    for (int i = 0; i < n; i++) {
      const int at = (m->sound_head + i) % m->sound_cap;
      acc[(wait + i) * 2]     += m->sound[at * 2] * gain >> 8;
      acc[(wait + i) * 2 + 1] += m->sound[at * 2 + 1] * gain >> 8;
    }
    if (n > 0) {
      m->sound_head = (m->sound_head + n) % m->sound_cap;
      m->sound_len -= n;
      m->sound_done += n;                          /* frames, so the time does not drift by rounding */
    }
    if (!m->sound_len) m->sound_timed = 0;
  }
  mutexUnlock(&m->lock);
}
