/* nier_server.c -- see nier_server.h. MIT (see LICENSE). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nier_server.h"
#include "rd_game.h"
#include "util.h"

#define METADATA_LEAF "global-metadata.dat"
#define METADATA_PATH RD_GAME_HOME "/il2cpp/Metadata/" METADATA_LEAF
#define METADATA_ORIG METADATA_PATH ".orig"
#ifdef NIER_JP
#define SERVICE_DOMAIN "app.nierreincarnation.jp"
#else
#define SERVICE_DOMAIN "app.nierreincarnation.com"
#endif
#define OFFICIAL_API  "api." SERVICE_DOMAIN
#define WEB_HOST      "web." SERVICE_DOMAIN

static char g_host[64] = "127.0.0.1";
#ifdef NIER_STANDALONE
static const int g_grpc_port = 8003 + RD_BUNKER_OFFSET;
static const int g_web_port = 8080 + RD_BUNKER_OFFSET;
#else
static int  g_grpc_port = 38003;
static int  g_web_port  = 38080;
#endif

void nier_server_init(void) {
#ifdef NIER_STANDALONE
  debugPrintf("[server] local Bunker, gRPC %d, web %d\n", g_grpc_port, g_web_port);
#else
  FILE *f = fopen(RD_GAME_HOME "/server.txt", "r");
  if (f) {
    char line[160];
    while (fgets(line, sizeof line, f)) {
      line[strcspn(line, "\r\n")] = 0;
      char *eq = strchr(line, '=');
      if (!eq || line[0] == '#') continue;
      *eq++ = 0;
      if (!strcmp(line, "host") && *eq && strlen(eq) < sizeof g_host) strcpy(g_host, eq);
      else if (!strcmp(line, "grpc_port") && atoi(eq) > 0) g_grpc_port = atoi(eq);
      else if (!strcmp(line, "web_port") && atoi(eq) > 0) g_web_port = atoi(eq);
    }
    fclose(f);
  }
  debugPrintf("[server] %s, gRPC port %d, web port %d%s\n", g_host, g_grpc_port, g_web_port,
              f ? " (server.txt)" : " (defaults; no server.txt)");
#endif
}

static uint8_t *read_all(const char *path, size_t *size) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  const long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t *data = n > 0 ? malloc((size_t)n) : NULL;
  if (data && fread(data, 1, (size_t)n, f) != (size_t)n) { free(data); data = NULL; }
  fclose(f);
  if (data) *size = (size_t)n;
  return data;
}
static int write_all(const char *path, const uint8_t *data, size_t size) {
  FILE *f = fopen(path, "wb");
  if (!f) return 0;
  const int ok = fwrite(data, 1, size, f) == size;
  return fclose(f) == 0 && ok;
}
static const uint8_t *find(const uint8_t *hay, size_t n, const char *needle, size_t m) {
  if (m > n) return NULL;
  for (const uint8_t *p = hay, *end = hay + n - m; p <= end; p++) {
    p = memchr(p, needle[0], (size_t)(end - p) + 1);
    if (!p) return NULL;
    if (!memcmp(p, needle, m)) return p;
  }
  return NULL;
}
static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

/* IL2CPP metadata v24 string literals: a table of (length, data index) pairs at header offset
 * 8 and the UTF-8 blob at header offset 16. A literal is replaced in place by a text no
 * longer than it: its table length shrinks and the rest of its bytes are zeroed. A text can
 * also occur inside a longer literal, so only an exact table entry counts. Returns 1 when
 * the literal was replaced. */
static int replace_literal(uint8_t *data, size_t size, const char *old_text, const char *new_text) {
  const size_t old_len = strlen(old_text), new_len = strlen(new_text);
  const uint32_t table = rd32(data + 8), table_size = rd32(data + 12);
  const uint32_t blob = rd32(data + 16), blob_size = rd32(data + 20);
  if (new_len > old_len || (uint64_t)table + table_size > size || (uint64_t)blob + blob_size > size) return 0;
  const uint8_t *begin = data + blob, *end = begin + blob_size;
  for (const uint8_t *at = find(begin, blob_size, old_text, old_len); at;
       at = find(at + 1, (size_t)(end - at - 1), old_text, old_len)) {
    const uint32_t index = (uint32_t)(at - begin);
    for (uint32_t e = table; e + 8 <= table + table_size; e += 8) {
      if (rd32(data + e) != old_len || rd32(data + e + 4) != index) continue;
      const uint32_t len32 = (uint32_t)new_len;
      memcpy(data + e, &len32, 4);
      memcpy(data + blob + index, new_text, new_len);
      memset(data + blob + index + new_len, 0, old_len - new_len);
      return 1;
    }
  }
  return 0;
}

/* Both editions store a web root literal. JP can include a userinfo
 * component. Match only an exact root and do not record that component. */
static int replace_web_root(uint8_t *data, size_t size, const char *web) {
  const uint32_t table = rd32(data + 8), table_size = rd32(data + 12);
  const uint32_t blob = rd32(data + 16), blob_size = rd32(data + 20);
  if ((uint64_t)table + table_size > size || (uint64_t)blob + blob_size > size) return 0;
  const size_t host = sizeof WEB_HOST - 1;
  for (size_t i = 0; i + 8 <= table_size; i += 8) {
    uint8_t *row = data + table + i;
    uint32_t len = rd32(row), at = rd32(row + 4);
    if (len < 8 + host || len > 160 || (uint64_t)at + len > blob_size) continue;
    uint8_t *text = data + blob + at;
    size_t prefix = len - host;
    if (memcmp(text, "https://", 8) || memcmp(text + prefix, WEB_HOST, host)) continue;
    if (prefix > 8 && (text[prefix-1] != '@' || memchr(text + 8, '/', prefix - 8))) continue;
    size_t n = strlen(web);
    if (n > len) return 0;
    uint32_t new_size = (uint32_t)n;
    memcpy(row, &new_size, 4);
    memcpy(text, web, n);
    memset(text + n, 0, len - n);
    return 1;
  }
  return 0;
}

void nier_server_patch_metadata(const char *path) {
  if (path) {
    const size_t n = strlen(path), m = sizeof METADATA_LEAF - 1;
    if (n < m || strcmp(path + n - m, METADATA_LEAF)) return;
  }
  size_t size = 0, live_size = 0;
  uint8_t *live = read_all(METADATA_PATH, &live_size);
  if (!live) return;                       /* not extracted yet: the open hook comes back */
  if (live_size < 24 || rd32(live) != 0xfab11bafu || rd32(live + 4) != 24) {
    debugPrintf("[server] metadata is not IL2CPP v24; addresses not changed\n");
    free(live); return;
  }
  /* Always patch from the untouched file, so a changed server.txt takes effect: the live file
   * is untouched if it still names the official host, else the copy kept beside it is. */
  uint8_t *data;
  if (find(live, live_size, OFFICIAL_API, sizeof OFFICIAL_API - 1)) {
    data = malloc(live_size); size = live_size;
    if (data) memcpy(data, live, size);
    FILE *have = fopen(METADATA_ORIG, "rb");
    if (have) fclose(have);
    else if (!write_all(METADATA_ORIG, live, live_size)) debugPrintf("[server] could not keep a copy of the metadata\n");
  } else {
    data = read_all(METADATA_ORIG, &size);
  }
  if (!data) { debugPrintf("[server] no untouched metadata to patch from; addresses not changed\n"); free(live); return; }

  char web[96], web_db[160], web_slash[100];
  snprintf(web, sizeof web, "http://%s:%d", g_host, g_web_port);
  snprintf(web_db, sizeof web_db, "%s/assets/release/{0}/database.bin", web);
  snprintf(web_slash, sizeof web_slash, "%s/", web);
  const struct { const char *from, *to; } swaps[] = {
    { OFFICIAL_API, g_host },
    { "https://" WEB_HOST "/assets/release/{0}/database.bin", web_db },
    { "https://resources-api." SERVICE_DOMAIN "/", web_slash },
  };
  int done = replace_web_root(data, size, web);
  for (unsigned i = 0; i < sizeof swaps / sizeof *swaps; i++) done += replace_literal(data, size, swaps[i].from, swaps[i].to);
  const int same = size == live_size && !memcmp(data, live, size);
  if (!same && !write_all(METADATA_PATH, data, size)) debugPrintf("[server] metadata write failed\n");
  debugPrintf("[server] metadata: %d of %u address literal(s) point at %s%s\n", done,
              1 + (unsigned)(sizeof swaps / sizeof *swaps), g_host, same ? " (already written)" : "");
  free(data); free(live);
}

/* The game opens its channel to "<host>:443"; the server's gRPC port is elsewhere. */
static const char *grpc_target(const char *target, char *buf, size_t cap) {
  const size_t n = target ? strlen(target) : 0;
  if (n > 4 && !strcmp(target + n - 4, ":443") && n < cap) {
    snprintf(buf, cap, "%.*s:%d", (int)(n - 4), target, g_grpc_port);
    debugPrintf("[server] gRPC channel %s -> %s\n", target, buf);
    return buf;
  }
  debugPrintf("[server] gRPC channel %s\n", target ? target : "(null)");
  return target;
}
static void *(*g_insecure)(const char *target, const void *args);
static void *(*g_secure)(void *credentials, const char *target, const void *args);
static void *insecure_channel_create(const char *target, const void *args) {
  char buf[128];
  return g_insecure(grpc_target(target, buf, sizeof buf), args);
}
static void *secure_channel_create(void *credentials, const char *target, const void *args) {
  char buf[128];
  return g_secure(credentials, grpc_target(target, buf, sizeof buf), args);
}
void *nier_server_wrap_export(const char *name, void *fn) {
  if (!fn || !name) return fn;
  if (!strcmp(name, "grpcsharp_insecure_channel_create")) { g_insecure = fn; return (void *)insecure_channel_create; }
  if (!strcmp(name, "grpcsharp_secure_channel_create"))   { g_secure = fn;   return (void *)secure_channel_create; }
  return fn;
}
