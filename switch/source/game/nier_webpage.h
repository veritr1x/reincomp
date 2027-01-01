/* Unity's Android page bridge for embedded game pages (e.g. JP terms).
 * It delivers navigation events only. Consent is always handled by the game. */
#ifndef NIER_WEBPAGE_H
#define NIER_WEBPAGE_H
#include <stdint.h>

#ifdef NIER_STANDALONE
int nier_page_method(const char *cls);
float nier_page_dimension(const char *name);
int nier_page_call(const char *name, const void *arguments);
const char *nier_page_url(void);
void nier_page_frame(void);
void nier_page_request(unsigned id, const char *path);
/* Same dimensions as switch/tools/browser/game.go. */
enum { DETAILS_W = 864, DETAILS_H = 364, DETAILS_MAX_ROWS = 16384 };
void nier_page_loaded(unsigned id, int ok, int rows, int navigation);
int nier_page_bounds(unsigned id, int *x, int *y, int *width, int *height, int *offset);
int nier_page_scroll(uint64_t held, float stick);
int nier_page_touch(int down, float x, float y);
#endif

#endif
