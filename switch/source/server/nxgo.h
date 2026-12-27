/* Runtime support for a bundled, pure-Go Bunker server. */
#ifndef NIER_NXGO_H
#define NIER_NXGO_H
#include <stddef.h>
#include <stdint.h>

/* Start the linked server image once. Paths use virtual root "/" and are
 * relative to the Switch game directory. */
int nxgo_start(const char *root, const char *assets, int offset);
int nxgo_status(void); /* 0 starting, 1 listening, -1 stopped */
void nxgo_stop(void);
#endif
