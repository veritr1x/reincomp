/* nier_bunker_core.c -- Bunker's controller core (controller_actions.c), the code behind the
 * controller's direct buttons on every other player: skip, auto-run, the battle's skills and
 * switches, the menu's tabs, A at rest. Built only with BUNKER=<the pinned Bunker checkout>
 * (bunker.lock.json), as the Linux player is; nier_padnative.cpp feeds it. */
#ifdef NIER_BUNKER_PAD
int bunker_nx_controls(const char *name, void *type, void **result);
#include "bunker_nx_controller.h"
#else
typedef int nier_bunker_core_unused;
#endif
