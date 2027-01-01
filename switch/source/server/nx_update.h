/* The console side of tools/pods/nx_update.py: the question at startup, the
 * progress and the exchange of the two NRO files on the next start. */
#ifndef NIER_NX_UPDATE_H
#define NIER_NX_UPDATE_H

#include <stdint.h>

/* Keep these in step with nx_update.py. */
enum { NX_UPDATE_NONE, NX_UPDATE_CHECKING, NX_UPDATE_OFFER, NX_UPDATE_WORKING, NX_UPDATE_READY, NX_UPDATE_FAILED };
enum { NX_UPDATE_WAITING, NX_UPDATE_INSTALL, NX_UPDATE_LATER, NX_UPDATE_SKIP };

/* Before RomFS is mounted: put a finished update in place. 1 when the
 * process has to end so that the new NRO can start. */
int nx_update_begin(const char *program);
/* Once the local services run: 1 to restart into an update, 0 to play, -1 when the applet closes. */
int nx_update_run(void);
/* The game is about to start. Drop the previous version on the second such start. */
void nx_update_started(void);
/* Ask for this NRO once the process has ended. WAIT explains it when the loader cannot do that. */
void nx_update_relaunch(int wait);

/* For the Python service. */
const char *nx_update_program(void);
void nx_update_report(int state, const char *text, int percent);
int nx_update_choice(void);
int nx_update_online(void);
int64_t nx_update_free_space(void);

#endif
