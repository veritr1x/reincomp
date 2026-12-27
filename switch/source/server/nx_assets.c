/* Map a download to its entry in this region's list.bin. Only unmodified
 * local objects use this fast path. The game still owns cache insertion. */
#include "nx_assets.h"
#include <limits.h>
#include "rd_game.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>

enum { KEY_MAX = 96, NAME_MAX_BYTES = 440, TABLE_BITS = 19 };
#define RESOURCE (1u << 31)
#define ROOT RD_GAME_HOME_DIR "/octo/d/"

typedef struct { const uint8_t *p; size_t len; } Span;
typedef struct {
  Span key, name, digest;
  uint32_t bytes;
} Item;
typedef struct {
  uint32_t offset;
} Slot;

static Span catalog;
static Slot *slots;
static char directory[720];

static int varint(Span *input, uint64_t *result) {
  uint64_t v = 0;
  for (unsigned shift = 0; shift < 64 && input->len; shift += 7) {
    unsigned char c = *input->p++;
    input->len--;
    if (shift == 63 && c > 1) return 0;
    v |= (uint64_t)(c & 127) << shift;
    if (!(c & 128)) { *result = v; return 1; }
  }
  return 0;
}

static int field(Span *s, unsigned *id, Span *bytes, uint64_t *number) {
  uint64_t tag, n;
  if (!varint(s, &tag) || tag < 8 || tag > UINT32_MAX) return 0;
  *id = (unsigned)(tag >> 3);
  *bytes = (Span){0};
  *number = 0;
  switch (tag & 7) {
    case 0: return varint(s, number);
    case 1: n = 8; break;
    case 2:
      if (!varint(s, &n)) return 0;
      break;
    case 5: n = 4; break;
    default: return 0;
  }
  if (n > s->len) return 0;
  if ((tag & 7) == 2) *bytes = (Span){s->p, (size_t)n};
  s->p += n;
  s->len -= n;
  return 1;
}

static int decode(Span s, Item *item) {
  *item = (Item){0};
  while (s.len) {
    Span value;
    uint64_t number;
    unsigned id;
    if (!field(&s, &id, &value, &number)) return 0;
    switch (id) {
      case 3: item->name = value; break;
      case 4: if (number <= UINT32_MAX) item->bytes = (uint32_t)number; break;
      case 10: item->digest = value; break;
      case 11: item->key = value; break;
    }
  }
  return item->bytes && item->name.len && item->name.len <= NAME_MAX_BYTES &&
         item->digest.len == 32 && item->key.len && item->key.len <= KEY_MAX;
}

static uint32_t key_hash(Span key, unsigned kind) {
  uint32_t h = 2166136261u ^ kind;
  for (size_t i = 0; i < key.len; ++i) h = (h ^ key.p[i]) * 16777619u;
  return h;
}

static int index_catalog(Span data) {
  unsigned count = 0;
  const uint32_t mask = (1u << TABLE_BITS) - 1;
  while (data.len) {
    const uint8_t *record = data.p;
    unsigned id;
    Span bytes;
    uint64_t ignored;
    if (!field(&data, &id, &bytes, &ignored)) return 0;
    if (id != 2 && id != 4) continue;
    Item item;
    if (!decode(bytes, &item)) continue;
    if (++count >= mask * 3 / 4) return 0;
    uint32_t pos = key_hash(item.key, id) & mask;
    while (slots[pos].offset) pos = (pos + 1) & mask;
    slots[pos].offset = ((uint32_t)(record - catalog.p) + 1) | (id == 4 ? RESOURCE : 0);
  }
  return (int)count;
}

int nx_assets_init(const char *root) {
  if (!root || !*root || slots || strlen(root) > sizeof directory - 32) return 0;
  char path[sizeof directory];
  snprintf(path, sizeof path, "%s/list.bin", root);
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  if (fseek(f, 0, SEEK_END)) { fclose(f); return 0; }
  long n = ftell(f);
  rewind(f);
  if (n < 1 || n > 64 * 1024 * 1024) { fclose(f); return 0; }
  uint8_t *data = malloc(n);
  int ok = data && fread(data, 1, n, f) == (size_t)n;
  fclose(f);
  if (!ok) { free(data); return 0; }
  catalog = (Span){data, (size_t)n};
  slots = calloc(1u << TABLE_BITS, sizeof *slots);
  int count = slots ? index_catalog(catalog) : 0;
  if (!count) {
    free(slots);
    free(data);
    slots = NULL;
    catalog = (Span){0};
    return 0;
  }
  strcpy(directory, root);
  return count;
}

static int digit(unsigned char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

/* Octo serializes the type byte and object key as hex. */
static Slot *lookup(const char **name, Item *item) {
  const char *path = *name;
  if (!slots || !path) return NULL;
  if (!strncmp(path, "sdmc:", 5)) path += 5;
  if (strncmp(path, ROOT, sizeof ROOT - 1)) return NULL;
  path += sizeof ROOT - 1;
  uint8_t key[KEY_MAX + 1];
  unsigned n = 0;
  while (*path && *path != '/') {
    int a = digit(path[0]), b = digit(path[1]);
    if (n >= sizeof key || a < 0 || b < 0) return NULL;
    key[n++] = (uint8_t)((a << 4) | b);
    path += 2;
  }
  if (n < 2 || (key[0] != 'R' && key[0] != 'A')) return NULL;
  *name = *path ? path + 1 : path;
  unsigned kind = key[0] == 'A' ? 2 : 4;
  Span decoded = {key + 1, n - 1};
  uint32_t mask = (1u << TABLE_BITS) - 1;
  for (uint32_t i = key_hash(decoded, kind) & mask; slots[i].offset; i = (i + 1) & mask) {
    uint32_t offset = slots[i].offset;
    if (!!(offset & RESOURCE) != (kind == 4)) continue;
    offset = (offset & ~RESOURCE) - 1;
    Span entry = {catalog.p + offset, catalog.len - offset}, bytes;
    uint64_t ignored;
    unsigned id;
    if (!field(&entry, &id, &bytes, &ignored) || !decode(bytes, item)) continue;
    if (item->key.len == decoded.len && !memcmp(item->key.p, decoded.p, decoded.len)) return &slots[i];
  }
  return NULL;
}

static int safe_name(Span name) {
  size_t start = 0;
  for (size_t i = 0; i <= name.len; i++) {
    if (i == name.len || name.p[i] == ')') {
      if (i == start || name.p[i-1] == '.' || name.p[i-1] == ' ') return 0;
      start = i + 1;
    } else if (name.p[i] < 32 || strchr(":/\\?*<>|\"", name.p[i])) return 0;
  }
  return 1;
}

int nx_assets_download(const char *url, const char *tmp, char *file, size_t cap, char digest[33]) {
  if (!url || !tmp || !file || !digest) return 0;
  Item item;
  Slot *slot = lookup(&tmp, &item);
  if (!slot || *tmp || item.bytes > INT_MAX || !safe_name(item.name)) return 0;
  int resource = (slot->offset & RESOURCE) != 0;
  const char *type = resource ? "-resources/" : "-assetbundle/";
  const char *key = strstr(url, type);
  if (!key) return 0;
  key += strlen(type);
  if (strcspn(key, "?") != item.key.len || memcmp(key, item.key.p, item.key.len)) return 0;
  for (int i = 0; i < 32; ++i) if (digit(item.digest.p[i]) < 0) return 0;
  int n = snprintf(file, cap, "%s/%s/%.*s%s", directory, resource ? "resources" : "assetbundle",
                   (int)item.name.len, (const char *)item.name.p, resource ? "" : ".assetbundle");
  if (n < 0 || (size_t)n >= cap) return 0;
  for (char *p = file + strlen(directory) + 1; *p; ++p) if (*p == ')') *p = '/';
  memcpy(digest, item.digest.p, 32);
  digest[32] = 0;
  return (int)item.bytes;
}

/* The desktop publisher does this too (player/native/octo_cache.py).
 * Octo's next scan drops an object if it has no DateTime.ToBinary stamp.
 * Only create a missing stamp and never overwrite the game's own date. */
void nx_assets_published(const char *path) {
  static const char base[] = RD_GAME_HOME_DIR "/octo/v1/";
  if (!path) return;
  if (!strncmp(path, "sdmc:", 5)) path += 5;
  if (strncmp(path, base, sizeof base - 1)) return;
  const char *bucket = strchr(path + sizeof base - 1, '/');
  if (!bucket || digit(bucket[1]) < 0 || bucket[2] != '/') return;
  const char *entry = bucket + 3;
  size_t n = strcspn(entry, "/");
  if (n < 4 || n > 2 * (KEY_MAX + 1) || (n & 1)) return;
  for (size_t i = 0; i < n; i++) if (digit(entry[i]) < 0) return;
  if (entry[n] && (!strcmp(entry+n, "/.meta") || strchr(entry+n+1, '/'))) return;
  char file[320];
  size_t len = (size_t)(entry - path) + n;
  if (len + sizeof "/.meta" > sizeof file) return;
  memcpy(file, path, len);
  strcpy(file + len, "/.meta");
  int fd = open(file, O_WRONLY | O_CREAT | O_EXCL, 0666);
  if (fd < 0) return;
  uint64_t stamp = (UINT64_C(62135596800) + (uint64_t)time(NULL)) * UINT64_C(10000000);
  stamp |= UINT64_C(1) << 62;
  int ok = write(fd, &stamp, sizeof stamp) == sizeof stamp;
  if (close(fd) || !ok) unlink(file);
}
