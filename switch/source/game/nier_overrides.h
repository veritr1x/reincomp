/* nier_overrides.h -- see nier_overrides.c. */
#ifndef NIER_OVERRIDES_H
#define NIER_OVERRIDES_H
#include <stdint.h>
/* Patches the game's absent-SDK and server-profile entry points in the mapped libil2cpp.
 * Returns how many were patched (0 if the library is another build); *total gets the count. */
int nier_install_overrides(uintptr_t il2cpp_base, int *total);
#endif
