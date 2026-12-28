#ifndef NIER_NXGO_INTERNAL_H
#define NIER_NXGO_INTERNAL_H

#include "nxgo.h"
#include <switch.h>

typedef struct {
  void (*bridge)(void);
  void *native_sp;
  void *entry, *stack;
  void *go_sp, *resume;
  unsigned tid;
  Thread thread;
} NxGoThread;
_Static_assert(offsetof(NxGoThread, resume) == 40, "nxgo_entry.s offsets");

void nxgo_entry(void *arg);
void nxgo_bridge(void);
long nxgo_call(long a, long b, long c, long d, long e, long f, int number, NxGoThread *thread);
long nxgo_files(int number, long a, long b, long c, long d, long e, long f);
long nxgo_network(int number, long a, long b, long c, long d, long e, long f);
int nxgo_file_init(const char *root, const char *assets);
long nxgo_mapping(long addr, long length, int flags, int fd, long offset, int release);
long nxgo_map_file(int fd, size_t length, long offset, int shared);
long nxgo_unmap_file(void *addr, size_t length);
int nxgo_virtual_fd(int fd);
long nxgo_fd_io(int number, int fd, long arg, long size);
int nxgo_errno(int error);
void nxgo_console(int fd, const char *text, size_t length);
void nxgo_log(const char *fmt, ...) __attribute__((format(printf,1,2)));

#endif
