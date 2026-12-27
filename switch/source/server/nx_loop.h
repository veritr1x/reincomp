/* In-process streaming connection to the embedded Bunker server. The
 * Android client and Go still use their ordinary HTTP and gRPC stacks. */
#ifndef NIER_NX_LOOP_H
#define NIER_NX_LOOP_H

#include <stddef.h>
#include <stdint.h>

/* Ports are in host byte order. These functions use newlib's errno. */
int nx_loop_open(unsigned port);
void nx_loop_close(int stream);
int nx_loop_shutdown(int stream, int how);
int nx_loop_port(int stream, int peer);
int nx_loop_available(int stream);
long nx_loop_send(int stream, const void *data, size_t count, int flags);
long nx_loop_recv(int stream, void *data, size_t count, int flags);
short nx_loop_poll(int stream, short events);

#endif
