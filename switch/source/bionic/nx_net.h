/* nx_net.h -- real sockets for the Android libraries (nx_net.c).
 *
 * The game's libraries call the Linux/bionic socket API; the Switch network service (libnx
 * "bsd") speaks the BSD one. Same calls, different numbers: address layout, option and flag
 * values, error numbers. nx_net.c translates both ways. IPv4 only. MIT (see LICENSE). */
#ifndef NX_NET_H
#define NX_NET_H

#include <stddef.h>
#include <stdint.h>

/* Starts the network service. Returns 1 when sockets are usable. */
int  nx_net_init(void);
/* 1 once nx_net_init has succeeded. */
int  nx_net_is_up(void);
/* close() hook: the fd is no longer a socket. */
void nx_net_forget(int fd);
#ifdef NIER_STANDALONE
int nx_net_local(int fd);
#endif

int  nx_net_socket(int domain, int type, int proto);
int  nx_net_connect(int fd, const void *addr, unsigned len);
int  nx_net_bind(int fd, const void *addr, unsigned len);
int  nx_net_listen(int fd, int backlog);
int  nx_net_accept(int fd, void *addr, unsigned *len);
long nx_net_send(int fd, const void *buf, size_t len, int flags);
long nx_net_recv(int fd, void *buf, size_t len, int flags);
long nx_net_sendto(int fd, const void *buf, size_t len, int flags, const void *addr, unsigned alen);
long nx_net_recvfrom(int fd, void *buf, size_t len, int flags, void *addr, unsigned *alen);
long nx_net_sendmsg(int fd, const void *msg, int flags);
long nx_net_recvmsg(int fd, void *msg, int flags);
int  nx_net_shutdown(int fd, int how);
int  nx_net_setsockopt(int fd, int level, int name, const void *val, unsigned len);
int  nx_net_getsockopt(int fd, int level, int name, void *val, unsigned *len);
int  nx_net_getsockname(int fd, void *addr, unsigned *len);
int  nx_net_getpeername(int fd, void *addr, unsigned *len);
int  nx_net_getaddrinfo(const char *node, const char *service, const void *hints, void **res);
void nx_net_freeaddrinfo(void *res);
const char *nx_net_gai_strerror(int code);
int  nx_net_poll(void *fds, unsigned long nfds, int timeout);
int  nx_net_fcntl(int fd, int cmd, long arg);
int  nx_net_ioctl(int fd, unsigned long req, void *arg);
int  nx_net_inet_pton(int af, const char *src, void *dst);
const char *nx_net_inet_ntop(int af, const void *src, char *dst, unsigned size);
int  nx_net_eventfd(unsigned initval, int flags);
int  nx_net_eventfd_read(int fd, uint64_t *value);
int  nx_net_eventfd_write(int fd, uint64_t value);

/* Most bytes to ask the service for in one stream read or write. A read with a larger buffer
 * comes back empty (0 bytes, no error) in the test emulator, which a caller takes for the end
 * of the connection; smaller pieces are always legal on a stream. */
#define NX_NET_MAX_IO 16384

#endif
