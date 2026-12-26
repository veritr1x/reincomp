/* nier_movie.h -- one movie file being decoded: H.264 pictures and AAC sound out of an MP4.
 *
 * A thread of its own reads the file with FFmpeg, keeps a few pictures ahead as RGBA and the
 * sound ahead as S16 stereo at the output rate. The player (nier_avpro.c) owns the clock and
 * asks with it; times here are "total" ms: the playback time plus the movie's length for every
 * time it has already looped, so they only run forward.
 * MIT (see LICENSE). */
#ifndef NIER_MOVIE_H
#define NIER_MOVIE_H

#include <stdint.h>

typedef struct NierMovie NierMovie;

/* Opens an MP4 and starts decoding: the file `path` itself from `offset` on, or, with `entry`,
 * the file of that name stored inside the ZIP `path` (a movie in the APK). `rate` is the sound
 * output's sample rate. NULL when the file cannot be played (logged). */
NierMovie *nier_movie_open(const char *path, const char *entry, int64_t offset, int rate);
/* Stops the thread and frees everything. Not from the sound thread. */
void nier_movie_close(NierMovie *m);

int     nier_movie_width(const NierMovie *m);        /* of the pictures handed out */
int     nier_movie_height(const NierMovie *m);
int64_t nier_movie_duration_ms(const NierMovie *m);

void nier_movie_set_looping(NierMovie *m, int looping);
/* Decoding goes on from this time; pictures and sound kept so far are dropped. */
void nier_movie_seek(NierMovie *m, int64_t total_ms);

/* The newest picture due at total_ms, as width*height RGBA with the bottom row first, when it
 * is another one than the last call returned; else NULL. The memory stays valid until the next
 * call. One caller (the render thread). */
const uint8_t *nier_movie_picture(NierMovie *m, int64_t total_ms);

/* Adds the movie's sound for the `frames` stereo frames that start at total_ms to acc
 * (frames * 2 values), at `volume`. Called on the sound thread. */
void nier_movie_mix(NierMovie *m, int32_t *acc, int frames, int64_t total_ms, float volume);

#endif
