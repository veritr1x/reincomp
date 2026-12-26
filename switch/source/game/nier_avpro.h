/* nier_avpro.h -- the AVPro Video Android player, as the game sees it (nier_avpro.c).
 *
 * The game plays its story movies through AVPro Video: a Java player object
 * (com.RenderHeads.AVProVideo.AVProVideoPlayer, made by AVProMobileVideo.CreatePlayer) plus the
 * native library libAVProLocal.so. Neither exists here; this module answers both. The movie
 * itself is decoded by nier_movie.c (FFmpeg): pictures go into a texture the game shows, sound
 * into the game's sound output. A file that cannot be decoded is a black picture that still
 * finishes, so the game moves on. The counterpart on the PC is host/avpro_video.h.
 * MIT (see LICENSE). */
#ifndef NIER_AVPRO_H
#define NIER_AVPRO_H

#include <stdint.h>

/* 1 if `obj` is a player object made by nier_avpro_create. */
int nier_avpro_is_player(const void *obj);
/* 1 if the method name is AVProMobileVideo.CreatePlayer. */
int nier_avpro_is_create(const char *name);
/* AVProMobileVideo.CreatePlayer: a new player object. */
void *nier_avpro_create(void);
/* Method calls on a player, by name. `arg` is the first argument as a raw 64-bit jvalue (0 if
 * none). integer covers boolean, int and long results. */
/* Before the player's OpenVideoFromFile call: the file and where the movie starts in it, for
 * the movie's length. */
void nier_avpro_open(void *player, const char *path, int64_t offset);
uint64_t nier_avpro_call_int(void *player, const char *name, uint64_t arg);
float    nier_avpro_call_float(void *player, const char *name);
void     nier_avpro_call_void(void *player, const char *name, uint64_t arg);
/* An export of libAVProLocal.so by name, for dlsym; NULL if it is not one. */
void *nier_avpro_lookup(const char *symbol);

/* The sound thread: adds every playing movie's sound to acc (frames * 2 values, S16 range)
 * for a device running at `rate`. */
void nier_avpro_mix(int32_t *acc, int frames, int rate);

#endif
