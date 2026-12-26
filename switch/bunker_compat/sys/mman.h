/* sys/mman.h for Bunker's native code in the Switch loader. Game code is never writable in
 * place here: mprotect answers 0 and the stores go through bunker_nx_poke (nier_bunker_nx.c).
 * MIT (see LICENSE). */
#ifndef BUNKER_COMPAT_SYS_MMAN_H
#define BUNKER_COMPAT_SYS_MMAN_H
#include <stddef.h>
#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
/* Writes game code through the loader's patcher; 0 on success. */
int bunker_nx_poke(void *at, const void *words, size_t bytes);
#define mprotect(addr, len, prot) ((void)(addr), (void)(len), (void)(prot), 0)
#endif
