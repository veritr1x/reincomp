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
void nier_page_loaded(unsigned id, int ok);
int nier_page_bounds(unsigned id, int *x, int *y, int *width, int *height);
#endif

#endif
