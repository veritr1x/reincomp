/* Host boundary for Bunker's normal Python launcher and Pod Programs. */
#ifndef NX_PODS_H
#define NX_PODS_H

#include <stddef.h>
#include <stdint.h>

int nx_pods_start(void);
void nx_pods_stop(void);
void nx_pods_close(void);
void nx_pods_quit_game(void);
int nx_pods_state(void);
void nx_pods_preparing(int phase);
long nx_pods_exchange(int op, unsigned id, void *buffer, long size);
/* 1 for a reply, 0 for an empty/invalid reply, -1 if no service claimed it. */
int nx_pods_request(const void *input, size_t length, void **output, size_t *size);
void nx_pods_ready(unsigned port, unsigned archive);
unsigned nx_pods_revision(void);
int nx_pods_stopping(void);
int nx_pods_admit(const char *ticket);
#ifndef NIER_EMU
int nx_pods_open(void);
#endif
#endif
