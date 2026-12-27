/* A small ABI adapter for Bunker's pure-Go server. There is no general
 * program loader here. Only the PIE linked into the NRO at build time is
 * mapped. User data and game assets are never loaded as a Go executable. */
#include "nxgo_internal.h"
#include "nier_bunker_view.h"
#include "so_util.h"
#include "util.h"

#include <errno.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <switch/services/csrng.h>

extern const unsigned char nxgo_image[], nxgo_image_end[];
static so_module module;
static atomic_uint thread_id;
static atomic_int state, stopping;
static Mutex log_lock;
static char offset_arg[12];

int nxgo_status(void) { return state; }
void nxgo_stop(void) { stopping = 1; }

void nxgo_log(const char *fmt, ...) {
  char out[512];
  va_list args;
  va_start(args, fmt);
  vsnprintf(out, sizeof out, fmt, args);
  va_end(args);
  debugPrintf("[server-nx] %s\n", out);
}

void nxgo_console(int fd, const char *text, size_t length) {
#ifdef NIER_EMU
  /* Keep diagnostics limited to the registered method and a coarse result.
   * Neither the request nor the response (including error details) is safe
   * to put in the player log. */
  if (fd == 2 && length > 6 && length <= 4096) {
    char line[4097];
    memcpy(line, text, length);
    line[length] = 0;
    const char *mark = strstr(line, "<<< /");
    if (mark) {
      const char *method = mark + 4;
      size_t n = strspn(method, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_./");
      if (n && n < 142 && method[n] == ' ') {
        const char *res = method + n + 1;
        const char *category = !strncmp(res, "OK", 2) ? "OK" : "failed";
        static const char *known[] = {
          "UNIQUE constraint failed: sessions.session_key", "insert session:", "create session:",
          "database is locked", "constraint failed", "no such table", "disk I/O error",
          "read-only", "readonly", "unavailable", "file not found",
          "DeadlineExceeded", "deadline exceeded", "Canceled", "context canceled",
          "NotFound", "Internal", "PermissionDenied", "Unavailable", "Unauthenticated",
          "InvalidArgument", "FailedPrecondition", "Unimplemented"
        };
        for (unsigned i = 0; i < sizeof known / sizeof *known; ++i)
          if (strstr(res, known[i])) { category = known[i]; break; }
        debugPrintf("[rpc] %.*s %s\n", (int)n, method, category);
      }
    }
  }
#endif
  /* Report runtime failures without echoing application data or requests. */
  if (fd == 2 && length && length < 192) {
    char message[192];
    memcpy(message, text, length);
    message[length] = 0;
    if (!strncmp(message, "runtime: ", 9) || !strncmp(message, "fatal error:", 12) ||
        !strncmp(message, "panic:", 6)) {
      nxgo_log("runtime failure, %u threads, %s", atomic_load(&thread_id),
               !strncmp(message, "runtime: ", 9) ? message : "panic");
    }
  }
  /* Avoid writing player/account information from the server's raw log.
   * Ports() writes one JSON line to stdout as soon as the service is ready. */
  if (fd == 1 && length > 20 && length < 180) {
    char msg[180];
    memcpy(msg, text, length);
    msg[length] = 0;
    if (!strcmp(msg, "Switch field cache: preparing\n"))
      nxgo_log("preparing static field geometry");
    if (!strcmp(msg, "Switch field cache: original scene retained\n"))
      nxgo_log("using original field geometry");
    if (strstr(msg, "\"accounts\":") && strstr(msg, "\"game\":") && strstr(msg, "\"assets\":")) {
      state = 1;
      nxgo_log("Bunker ready");
    }
  }
#ifdef NXGO_TRACE
  static char line[500];
  static size_t n;
  mutexLock(&log_lock);
  for (size_t i = 0; i < length; ++i) {
    if (text[i] != '\n' && n < sizeof line - 1) line[n++] = text[i];
    else {
      line[n] = 0;
      nxgo_log("%s", line);
      n = 0;
    }
  }
  mutexUnlock(&log_lock);
#else
  (void)log_lock;
#endif
}

static void *link_server(void) {
  const unsigned char *image = nxgo_image;
  size_t size = nxgo_image_end - image;
  const Elf64_Ehdr *hdr = (const Elf64_Ehdr *)image;
  if (size < sizeof *hdr || memcmp(image, ELFMAG, SELFMAG) || hdr->e_type != ET_DYN ||
      hdr->e_machine != EM_AARCH64 || !hdr->e_phnum || hdr->e_phnum > SO_MAX_SEGMENTS * 2 ||
      hdr->e_phoff > size || hdr->e_phnum * sizeof(Elf64_Phdr) > size - hdr->e_phoff ||
      hdr->e_shoff > size || hdr->e_shnum * sizeof(Elf64_Shdr) > size - hdr->e_shoff) return NULL;
  so_module *m = &module;
  strcpy(m->name, "Bunker");
  m->phnum = hdr->e_phnum;
  memcpy(m->phdr, image + hdr->e_phoff, m->phnum * sizeof(Elf64_Phdr));
  const size_t limit = 128u << 20;
  for (int i = 0; i < m->phnum; ++i) {
    const Elf64_Phdr *ph = &m->phdr[i];
    if (ph->p_type != PT_LOAD) continue;
    if (ph->p_offset > size || ph->p_filesz > size - ph->p_offset ||
        ph->p_filesz > ph->p_memsz || ph->p_memsz > limit || ph->p_vaddr > limit - ph->p_memsz) return NULL;
    size_t end = ph->p_vaddr + ph->p_memsz;
    if (m->load_size < end) m->load_size = end;
  }
  if (hdr->e_entry >= m->load_size) return NULL;
  m->load_size = ALIGN_MEM(m->load_size, 4096ul);
  m->load_base = memalign(4096, m->load_size);
  if (!m->load_base) return NULL;
  memset(m->load_base, 0, m->load_size);
  virtmemLock();
  m->load_virtbase = virtmemFindCodeMemory(m->load_size, 4096);
  if (m->load_virtbase) m->load_memrv = virtmemAddReservation(m->load_virtbase, m->load_size);
  virtmemUnlock();
  if (!m->load_memrv) return NULL;
  for (int i = 0; i < m->phnum; ++i) {
    const Elf64_Phdr *ph = &m->phdr[i];
    if (ph->p_type == PT_LOAD) memcpy((char *)m->load_base + ph->p_vaddr, image + ph->p_offset, ph->p_filesz);
  }
  const Elf64_Shdr *sections = (const Elf64_Shdr *)(image + hdr->e_shoff);
  const uintptr_t base = (uintptr_t)m->load_virtbase;
  for (int i = 0; i < hdr->e_shnum; ++i) {
    const Elf64_Shdr *sh = &sections[i];
    if (sh->sh_type != SHT_RELA) continue;
    if (sh->sh_offset > size || sh->sh_size > size - sh->sh_offset || sh->sh_size % sizeof(Elf64_Rela)) return NULL;
    const Elf64_Rela *rela = (const Elf64_Rela *)(image + sh->sh_offset);
    for (unsigned j = 0; j < sh->sh_size / sizeof(*rela); ++j) {
      if (rela[j].r_info != R_AARCH64_RELATIVE || rela[j].r_offset > m->load_size - 8) return NULL;
      uintptr_t address = base + rela[j].r_addend;
      memcpy((char *)m->load_base + rela[j].r_offset, &address, sizeof address);
    }
  }
  so_finalize(m);
  so_flush_caches(m);
  return (void *)(base + hdr->e_entry);
}

static NxGoThread slots[72];
static atomic_int last_call[72];

static long start_thread(void *entry, void *stack) {
  unsigned id = atomic_fetch_add(&thread_id, 1);
  if (id >= sizeof slots / sizeof slots[0]) return -11;
  if (id && !(id % 8)) {
    unsigned exited = 0, wait = 0, poll = 0, other = 0;
    for (unsigned i = 0; i < id; ++i) {
      switch (atomic_load_explicit(&last_call[i], memory_order_relaxed)) {
        case 93: ++exited; break;
        case 98: ++wait; break;
        case 22: case 441: ++poll; break;
        default: ++other;
      }
    }
    nxgo_log("threads: %u created, %u exited, %u waiting, %u polling, %u other", id, exited, wait, poll, other);
  }
  NxGoThread *ctx = &slots[id];
  ctx->tid = 100 + id;
  ctx->bridge = nxgo_bridge;
  ctx->entry = entry;
  ctx->stack = stack;
  u64 mask = 0;
  if (R_FAILED(svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0))) mask = 0;
  int core = (mask & 2) ? 1 : -2;
  Result rc = threadCreate(&ctx->thread, nxgo_entry, ctx, NULL, 0x20000, 0x2C, core);
  if (R_SUCCEEDED(rc)) rc = threadStart(&ctx->thread);
  if (R_FAILED(rc)) { nxgo_log("thread creation failed %08x", (unsigned)rc); return -11; }
  return ctx->tid;
}

int nxgo_start(const char *root, const char *assets, int offset) {
  if (thread_id || offset < 0 || offset > 57455 || !nxgo_file_init(root, assets)) return 0;
  void *entry = link_server();
  if (!entry) { nxgo_log("could not map server"); return 0; }
  snprintf(offset_arg, sizeof offset_arg, "%d", offset);
  unsigned char *bootstrap = memalign(16, 0x40000);
  if (!bootstrap) return 0;
  unsigned char *seed = bootstrap + 0x3ff00;
  /* Go's getrandom and AT_RANDOM must use the system entropy service
   * directly, including for repeat boots in the same emulator profile. */
  if (R_FAILED(csrngInitialize())) { free(bootstrap); return 0; }
  if (R_FAILED(csrngGetRandomBytes(seed, 16))) {
    csrngExit();
    free(bootstrap);
    return 0;
  }
  /* Go's _rt0_arm64_linux reads argc, argv, envp and auxv from SP. */
  const uintptr_t args[] = {
#ifdef NXGO_TRACE
    9,
#else
    8,
#endif
    (uintptr_t)"bunker-server", (uintptr_t)"-data", (uintptr_t)"/data",
    (uintptr_t)"-assets", (uintptr_t)"/game", (uintptr_t)"-port-offset", (uintptr_t)offset_arg,
    (uintptr_t)"-stdin",
#ifdef NXGO_TRACE
    (uintptr_t)"-self-test",
#endif
    0, (uintptr_t)"GOMAXPROCS=1", (uintptr_t)"GODEBUG=asyncpreemptoff=1,madvdontneed=1",
    (uintptr_t)"GOMEMLIMIT=384MiB", (uintptr_t)"HOME=/data", (uintptr_t)"TZ=UTC",
    (uintptr_t)"TMPDIR=/data/tmp", 0,
    6, 4096, 16, 3, 25, (uintptr_t)seed, 0, 0,
  };
  void *stack = bootstrap + 0x3f000;
  memcpy(stack, args, sizeof args);
  nxgo_log("starting local Bunker");
  return start_thread(entry, stack) > 0;
}

static long wait_word(void *word, int op, int value, const int64_t *timeout) {
  if ((op & 127) == 1) {
    if (value < 1) return 0;
    Result rc = svcSignalToAddress(word, SignalType_Signal, 0, value);
    return R_SUCCEEDED(rc) ? 0 : -22;
  }
  if ((op & 127) != 0) return -38;
  int64_t ns = timeout ? timeout[0] * 1000000000LL + timeout[1] : -1;
  Result rc = svcWaitForAddress(word, ArbitrationType_WaitIfEqual, value, ns);
  if (R_SUCCEEDED(rc)) return 0;
  return rc == KERNELRESULT(TimedOut) ? -110 : -11;
}

/* The runtime reserves a span, then commits pages at fixed addresses inside
 * it. libnx supplies physical pages on allocation. Restrict fixed commits to
 * a known reservation, including the sparse page summary tables. */
typedef struct { uintptr_t start; size_t size; } Span;
static Span spans[2048];
static Mutex span_lock;
static size_t allocated;

static long mapping(long addr, long length, int flags, int fd, long offset, int release) {
  if (length <= 0 || length > (1L << 30)) return -12;
  size_t bytes = ALIGN_MEM((size_t)length, 4096ul);
  if (!release && !(flags & 0x20)) return nxgo_map_file(fd, bytes, offset, flags & 1);
  uintptr_t p = (uintptr_t)addr;
  long result = -12;
  mutexLock(&span_lock);
  if (release || (flags & 0x10)) {
    for (size_t i = 0; i < sizeof spans / sizeof spans[0]; ++i) {
      Span *s = &spans[i];
      if (!s->start || p < s->start || bytes > s->size || p - s->start > s->size - bytes) continue;
      if (release) {
        if (s->start == p && s->size == bytes) {
          free((void *)p);
          allocated -= bytes;
          *s = (Span){0};
        }
        result = 0;
      } else result = addr;
      break;
    }
  } else if (!p) {
    /* Reject hints outside our allocator. Go retries with its normal
     * aligned allocation path. An aligned base also avoids prefix splits. */
    for (size_t i = 0; i < sizeof spans / sizeof spans[0]; ++i) {
      if (spans[i].start) continue;
      size_t alignment = bytes >= (4u << 20) ? 4u << 20 : 4096;
      void *block = memalign(alignment, bytes);
      if (!block) break;
      memset(block, 0, bytes);
      spans[i] = (Span){(uintptr_t)block, bytes};
      allocated += bytes;
      result = (long)block;
      break;
    }
  }
  mutexUnlock(&span_lock);
  if (release && result < 0) return nxgo_unmap_file((void *)addr, bytes);
  if (result < 0 && (!addr || flags & 16))
    nxgo_log("cannot allocate %zu KiB, flags=%x, mapped=%zu MiB", bytes >> 10, flags, allocated >> 20);
#ifdef NXGO_TRACE
  if ((!addr && bytes >= 4194304) || (result < 0 && (!addr || flags & 16)))
    nxgo_log("allocation %zu KiB flags=%x total=%zu MiB result=%ld", bytes >> 10, flags, allocated >> 20, result);
#endif
  return result;
}

long nxgo_call(long a, long b, long c, long d, long e, long f, int number, NxGoThread *thread) {
  atomic_store_explicit(&last_call[thread - slots], number, memory_order_relaxed);
  if (number == 0x4e58) return nier_view_exchange(a, b, (void *)c, d);
  /* These are the AArch64 syscall numbers emitted by Go. Keep the
   * implementation small. Missing optional facilities report ENOSYS so the
   * Go runtime and standard library can take their built-in fallback paths. */
#ifdef NXGO_TRACE
  static atomic_uchar seen[512];
  if ((unsigned)number < 512 && !atomic_exchange(&seen[number], 1))
    nxgo_log("first syscall %d (tid %u)", number, thread->tid);
#endif
  switch (number) {
    case 63: /* read from stdin is Bunker's -stdin stop signal. */
      if (!a) {
        while (!stopping) svcSleepThread(200000000);
        return 0;
      }
      break;
    case 64:
      if (a == 1 || a == 2) { nxgo_console(a, (const char *)b, c); return c; }
      break;
    case 93: /* exit */
    case 94: /* exit_group */
      if (number == 94) { state = -1; nxgo_log("Bunker exited, code %ld", a); }
      threadExit();
    case 96: return thread->tid;
    case 98: return wait_word((void *)a, b, c, (const int64_t *)d);
    case 101: { /* nanosleep */
      const int64_t *t = (const int64_t *)a;
      svcSleepThread(t[0] * 1000000000LL + t[1]);
      return 0;
    }
    case 113: {
      int64_t *t = (int64_t *)b;
      if (a) {
        u64 ns = armTicksToNs(armGetSystemTick());
        t[0] = (int64_t)(ns / 1000000000ULL);
        t[1] = (int64_t)(ns % 1000000000ULL);
      } else {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        t[0] = ts.tv_sec;
        t[1] = ts.tv_nsec;
      }
      return 0;
    }
    case 123: /* sched_getaffinity */
      if (!b) return -22;
      memset((void *)c, 0, b);
      *(unsigned char *)c = 1;
      return 1;
    case 124: svcSleepThread(0); return 0;
    case 132: /* No asynchronous Linux signals. Mark the old alternate stack disabled. */
      if (b) { memset((void *)b, 0, 24); ((int *)b)[2] = 2; }
      return 0;
    case 134: /* rt_sigaction */
      if (c) memset((void *)c, 0, 32);
      return 0;
    case 135: /* rt_sigprocmask */
      if (c && d == 8) *(uint64_t *)c = 0;
      return 0;
    case 160: /* uname */
      memset((void *)a, 0, 6 * 65);
      strcpy((char *)a, "Linux");
      strcpy((char *)a + 65, "switch");
      /* 4.11+ advertises kernel emulation of EL1 ID register reads.
       * Horizon does not provide it. Keep Go on the ARMv8.0 fallback. */
      strcpy((char *)a + 130, "4.10.0");
      strcpy((char *)a + 260, "aarch64");
      return 0;
    case 172: return 100;
    case 173: case 174: case 175: case 176: case 177: return 1;
    case 178: return thread->tid;
    case 215: return mapping(a, b, 0, 0, 0, 1);
    case 220: /* clone: Go saves m, g, fn on the supplied child stack. */
      if (!(a & 0x10000) || !b) return -38;
      return start_thread(thread->resume, (void *)b);
    case 222: return mapping(a, b, d, e, f, 0);
    case 233: /* madvise: Go expects DONTNEED to zero pages. */
      if (c == 4 && b > 0) memset((void *)a, 0, b);
      return 0;
    case 278: /* getrandom */
      if (b < 0) return -22;
      if (!b) return 0;
      return R_SUCCEEDED(csrngGetRandomBytes((void *)a, (size_t)b)) ? b : -5;
    default: break;
  }
  if ((number >= 19 && number <= 22) || (number >= 198 && number <= 212) ||
      number == 242 || number == 281 || number == 441)
    return nxgo_network(number, a, b, c, d, e, f);
  if ((number == 57 || number == 63 || number == 64 || number == 25 ||
       number == 29 || number == 66) && nxgo_virtual_fd(a))
    return nxgo_fd_io(number, a, b, c);
  return nxgo_files(number, a, b, c, d, e, f);
}
