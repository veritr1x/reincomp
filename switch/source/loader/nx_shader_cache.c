/* Cache the results of Mesa's Maxwell backend. Shader creation only
 * publishes immutable bytes. One low-priority thread handles SD writes. */
#include "nx_shader_cache.h"

#ifdef NIER_MAXWELL_ID
#include "nx_shader_map.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <switch.h>

_Static_assert(sizeof(NIER_MAXWELL_ID) == NX_SHADER_ID_BYTES + 1, "driver ID");
static NxShaderMap shaders;
static uint32_t hits, misses, saved, reported;
static const char *cache_path;
static Mutex cache_lock;
static CondVar wake;
static Thread writer;
static int running, stopping;

const void *nx_shader_get(const uint8_t key[20], size_t *size) {
  const void *payload = NULL;
  mutexLock(&cache_lock);
  if (shaders.bytes && !stopping) {
    uint32_t offset = shaders.slot[nx_shader_slot(&shaders, key)];
    if (offset) {
      const NxShaderEntry *entry = (const NxShaderEntry *)(shaders.bytes + offset);
      *size = entry->size;
      payload = entry + 1;
      hits++;
    } else {
      misses++;
    }
  }
  mutexUnlock(&cache_lock);
  return payload;
}

void nx_shader_put(const uint8_t key[20], const void *data, size_t size) {
  mutexLock(&cache_lock);
  if (shaders.bytes && !stopping && nx_shader_add(&shaders, key, data, size) && running)
    condvarWakeOne(&wake);
  mutexUnlock(&cache_lock);
}

static void nx_shader_writer(void *arg) {
  (void)arg;
  mutexLock(&cache_lock);
  for (;;) {
    while (!stopping && shaders.used == saved) condvarWait(&wake, &cache_lock);
    if (shaders.used == saved) break;
    if (!stopping) {
      /* Collect a burst of vertex/fragment pairs into one transfer. */
      mutexUnlock(&cache_lock);
      svcSleepThread(200000000);
      mutexLock(&cache_lock);
    }
    uint32_t offset = saved;
    uint32_t length = shaders.used - offset;
    mutexUnlock(&cache_lock);
    FILE *fp = fopen(cache_path, offset ? "ab" : "wb");
    int ok = fp && fwrite(shaders.bytes + offset, 1, length, fp) == length;
    if (fp && fclose(fp)) ok = 0;
    mutexLock(&cache_lock);
    if (!ok) {
      debugPrintf("[maxwell] cache write failed, continuing in memory\n");
      break;
    }
    saved += length;
  }
  mutexUnlock(&cache_lock);
}

void nx_shader_cache_init(const char *path) {
  cache_path = path;
  shaders.bytes = malloc(NX_SHADER_LIMIT);
  if (!shaders.bytes) return;

  FILE *fp = fopen(path, "rb");
  size_t length = 0;
  if (fp) {
    length = fread(shaders.bytes, 1, NX_SHADER_LIMIT, fp);
    if (ferror(fp) || fgetc(fp) != EOF) length = 0;
    fclose(fp);
  }
  if (length < NX_SHADER_ID_BYTES || memcmp(shaders.bytes, NIER_MAXWELL_ID, NX_SHADER_ID_BYTES)) length = 0;
  nx_shader_index(&shaders, length, NIER_MAXWELL_ID);
  if (length == shaders.used) saved = shaders.used;
  debugPrintf("[maxwell] loaded=%u bytes=%u\n", shaders.count, shaders.used);
  Result rc = threadCreate(&writer, nx_shader_writer, NULL, NULL, 0x8000, 0x32, -2);
  if (R_SUCCEEDED(rc)) {
    rc = threadStart(&writer);
    if (R_SUCCEEDED(rc)) running = 1;
    else threadClose(&writer);
  }
  if (!running) debugPrintf("[maxwell] writer unavailable, using memory only\n");
}

void nx_shader_cache_report(void) {
  mutexLock(&cache_lock);
  uint32_t h = hits, m = misses, n = shaders.count, bytes = saved;
  mutexUnlock(&cache_lock);
  if (reported == h + m) return;
  reported = h + m;
  debugPrintf("[maxwell] hits=%u misses=%u entries=%u saved=%u\n", h, m, n, bytes);
}

void nx_shader_cache_close(void) {
  mutexLock(&cache_lock);
  stopping = 1;
  condvarWakeAll(&wake);
  mutexUnlock(&cache_lock);
  if (running) {
    threadWaitForExit(&writer);
    threadClose(&writer);
  }
  nx_shader_cache_report();
  /* Keep the immutable records reachable through final driver teardown. */
}
#endif
