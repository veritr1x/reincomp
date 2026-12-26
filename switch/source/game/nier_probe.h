/* nier_probe.h -- see nier_probe.c (emulator builds only). */
#ifndef NIER_PROBE_H
#define NIER_PROBE_H
#include <stddef.h>
#include <stdint.h>
#ifdef NIER_EMU
void nier_probes_install(uintptr_t il2cpp_base, size_t il2cpp_size);
void nier_probes_frame(void);
#endif
#endif
