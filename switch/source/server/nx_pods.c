/* Bunker runs in the game process. A single mailbox serializes calls to
 * mobile's editor, asset converters and read-only Overview. Copy both ways:
 * a pointer into the Go heap must never outlive the syscall that supplied it.
 * No interpreter lock is held while waiting for the other runtime. */
#include "nx_pods.h"
#include "util.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <switch.h>

static atomic_int stopping;
static atomic_int phase;
static atomic_uint revision;
static struct {
  Mutex caller, lock;
  CondVar request, response;
  const void *input;
  void *output;
  size_t length, size;
  unsigned id;
  int running;
} box;

int nx_pods_stopping(void) { return stopping; }
unsigned nx_pods_revision(void) { return revision; }
int nx_pods_state(void) { return phase; }
void nx_pods_preparing(int step) { phase = step; }

int nx_pods_request(const void *input, size_t length, void **output, size_t *size) {
  if (!input || !length || length > (64u << 20)) return 0;
  mutexLock(&box.caller);
  mutexLock(&box.lock);
  if (!stopping) {
    box.id = box.id % 0x7ffffffe + 1;
    box.input = input;
    box.length = length;
    box.running = 1;
    condvarWakeOne(&box.request);
    /* A service may fail during startup. Once the server has claimed a
     * request, always let it finish (in particular an edit or DB handoff). */
    while (box.running && !stopping) {
      if (box.input) {
        if (R_FAILED(condvarWaitTimeout(&box.response, &box.lock, 15000000000ull)) && box.input) break;
      } else {
        condvarWait(&box.response, &box.lock);
      }
    }
  }
  *output = box.output;
  *size = box.size;
  int unavailable = stopping || box.input != NULL;
  box.input = box.output = NULL;
  box.size = box.length = box.running = 0;
  mutexUnlock(&box.lock);
  mutexUnlock(&box.caller);
  return *output ? 1 : unavailable ? -1 : 0;
}

long nx_pods_exchange(int op, unsigned id, void *buffer, long size) {
  if (op == 8) {
    ++revision;
    return 0;
  }
  long result = -22;
  mutexLock(&box.lock);
  if (op == 9) {
    while (!stopping && !box.input) condvarWait(&box.request, &box.lock);
    result = stopping ? 0 : (long)box.length;
  } else if (op == 10 && box.input && buffer && size == (long)box.length) {
    memcpy(buffer, box.input, box.length);
    box.input = NULL;
    result = box.id;
  } else if (op == 11 && box.running && !box.input && box.id == id) {
    if (buffer && size > 0 && size <= (64 << 20)) {
      box.output = malloc((size_t)size);
      if (box.output) {
        memcpy(box.output, buffer, (size_t)size);
        box.size = (size_t)size;
      }
    }
    result = 0;
    box.running = 0;
    condvarWakeOne(&box.response);
  }
  mutexUnlock(&box.lock);
  return result;
}

void nx_pods_stop(void) {
  mutexLock(&box.lock);
  stopping = 1;
  condvarWakeAll(&box.response);
  condvarWakeAll(&box.request);
  mutexUnlock(&box.lock);
}

static atomic_uint pods_port, archive_port;
void nx_pods_ready(unsigned port, unsigned archive) {
  archive_port = archive;
  pods_port = port;
  phase = 3;
  debugPrintf("[bunker] local web app ready\n");
}

#ifndef NIER_EMU
/* Only the applet launched by this process gets the single-use entry URL.
 * Never write a session cookie or that URL to the SD card or debug log. */
static Mutex admission;
static WebCommonConfig *opened;
static char ticket[49];

int nx_pods_admit(const char *key) {
  mutexLock(&admission);
  int ok = ticket[0] && !strcmp(ticket, key);
  if (ok) ticket[0] = 0;
  mutexUnlock(&admission);
  return ok;
}

int nx_pods_open(void) {
  unsigned port = pods_port;
  if (!port) return 0;
  unsigned char random[24];
  if (R_FAILED(csrngGetRandomBytes(random, sizeof random))) return 0;
  WebCommonConfig *web = calloc(1, sizeof *web);
  WebCommonReply *reply = calloc(1, sizeof *reply);
  if (!web || !reply) {
    free(web);
    free(reply);
    return 0;
  }
  char url[128], callback[96], allow[128];
  mutexLock(&admission);
  for (size_t i = 0; i < sizeof random; ++i) snprintf(ticket + i * 2, 3, "%02x", random[i]);
  snprintf(url, sizeof url, "http://127.0.0.1:%u/bunker/entry/%s", port, ticket);
  mutexUnlock(&admission);
  snprintf(callback, sizeof callback, "http://127.0.0.1:%u/bunker/desktop-toggle", port);
  snprintf(allow, sizeof allow, "^http://127\\.0\\.0\\.1:%u/.*\n^http://127\\.0\\.0\\.1:%u/.*", port,
           (unsigned)archive_port);
  Result rc = webPageCreate(web, url);
  if (R_SUCCEEDED(rc)) rc = webConfigSetWhitelist(web, allow);
  if (R_SUCCEEDED(rc)) rc = webConfigSetCallbackUrl(web, callback);
  if (R_SUCCEEDED(rc)) {
    webConfigSetPointer(web, true);
    webConfigSetDisplayUrlKind(web, false);
    rc = appletSetFocusHandlingMode(AppletFocusHandlingMode_NoSuspend);
    if (R_SUCCEEDED(rc)) {
      mutexLock(&admission);
      opened = web;
      mutexUnlock(&admission);
      rc = webConfigShow(web, reply);
      mutexLock(&admission);
      opened = NULL;
      mutexUnlock(&admission);
      appletSetFocusHandlingMode(AppletFocusHandlingMode_SuspendHomeSleep);
    }
  }
  mutexLock(&admission);
  ticket[0] = 0;
  mutexUnlock(&admission);
  free(reply);
  free(web);
  if (R_FAILED(rc)) debugPrintf("[bunker] web applet error 0x%x\n", rc);
  return R_SUCCEEDED(rc);
}
#else
int nx_pods_admit(const char *key) { (void)key; return 0; }
#endif
/* The launcher sends this only after its original exit confirmation. */
void nx_pods_quit_game(void) {
  extern volatile int jni_quit_requested;
  jni_quit_requested = 1;
#ifndef NIER_EMU
  mutexLock(&admission);
  if (opened) webConfigRequestExit(opened);
  mutexUnlock(&admission);
#endif
}
