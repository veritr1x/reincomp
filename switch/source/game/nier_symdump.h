/* nier_symdump.h -- see nier_symdump.c (emulator builds only). */
#ifndef NIER_SYMDUMP_H
#define NIER_SYMDUMP_H
#include <stddef.h>
#include <stdint.h>
#ifdef NIER_EMU
void nier_symdump(uintptr_t il2cpp_base, size_t il2cpp_size,
                  void *(*sym)(void *ctx, const char *name), void *ctx);
#endif
#endif
