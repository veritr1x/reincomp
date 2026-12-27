/* rd_statcache.c -- see rd_statcache.h. MIT (see LICENSE). */
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "rd_game.h"
#include "rd_platform.h"
#include "rd_statcache.h"
#include "util.h"

#define ROOT        "/octo/"                         /* a key is the path from here on */
#define INDEX_PATH  RD_GAME_HOME "/octo-stat-v1.idx"
#define INDEX_TMP   INDEX_PATH ".tmp"
#define KEY_MAX     200
#define WRITERS     64
#define SETTLE_NS   (3ull * 1000000000ull)           /* no change for this long, and */
#define SAVE_GAP_NS (30ull * 1000000000ull)          /* this long since the last write */
#define KEPT_DEPTH  5                                /* /octo/v1/<n>/<bucket>/<id>: kept between runs */

typedef struct { char *key; uint32_t hash; uint32_t mode; int64_t size, mtime; } Entry;
typedef struct { Entry *slot; uint32_t cap, used, live; } Map;   /* key == TOMB: deleted */

static char TOMB[1];
static Map g_map;
/* Nothing that reaches the card or the log happens under this lock: the wraps below run inside
 * newlib's own file locks, so a thread here that waited for one of those would never get it. */
static Mutex g_lock;
static int g_loaded, g_off, g_dirty;   /* g_loaded: 0 not yet, 1 being read, 2 in use */
static int g_load_spoiled;             /* the card changed while the index was read */
static uint64_t g_gen, g_changed_ns, g_saved_ns;
static unsigned long long g_hits, g_misses;
static struct { const FsFile *file; char key[KEY_MAX]; } g_writer[WRITERS];

static uint32_t hash_of(const char *s) {
  uint32_t h = 2166136261u;
  for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
  return h;
}

/* The key of a path in the download cache, without a trailing slash; 0 for any other path. */
static int key_of(const char *path, char *key) {
  const char *at = path ? strstr(path, ROOT) : NULL;
  if (!at) return 0;
  size_t n = strlen(at);
  while (n > sizeof ROOT - 1 && at[n - 1] == '/') n--;
  if (n >= KEY_MAX) return 0;
  memcpy(key, at, n);
  key[n] = 0;
  return 1;
}

static Entry *map_find(const Map *m, const char *key, uint32_t hash) {
  if (!m->cap) return NULL;
  for (uint32_t i = hash & (m->cap - 1);; i = (i + 1) & (m->cap - 1)) {
    Entry *e = &m->slot[i];
    if (!e->key) return NULL;
    if (e->key != TOMB && e->hash == hash && !strcmp(e->key, key)) return e;
  }
}
static int map_put(Map *m, const char *key, uint32_t mode, int64_t size, int64_t mtime);
static int map_grow(Map *m) {
  Map bigger = { calloc(m->cap ? m->cap * 2 : 1024, sizeof(Entry)), m->cap ? m->cap * 2 : 1024, 0, 0 };
  if (!bigger.slot) return 0;
  for (uint32_t i = 0; i < m->cap; i++) {
    Entry *e = &m->slot[i];
    if (!e->key || e->key == TOMB) continue;
    uint32_t j = e->hash & (bigger.cap - 1);
    while (bigger.slot[j].key) j = (j + 1) & (bigger.cap - 1);
    bigger.slot[j] = *e;
    bigger.used++; bigger.live++;
  }
  free(m->slot);
  *m = bigger;
  return 1;
}
static int map_put(Map *m, const char *key, uint32_t mode, int64_t size, int64_t mtime) {
  const uint32_t hash = hash_of(key);
  Entry *e = map_find(m, key, hash);
  if (!e) {
    if ((m->used + 1) * 4 > m->cap * 3 && !map_grow(m)) return 0;
    char *copy = strdup(key);
    if (!copy) return 0;
    uint32_t i = hash & (m->cap - 1);
    while (m->slot[i].key) i = (i + 1) & (m->cap - 1);   /* tombstones are left for the next grow */
    e = &m->slot[i];
    e->key = copy; e->hash = hash;
    m->used++; m->live++;
  }
  e->mode = mode; e->size = size; e->mtime = mtime;
  return 1;
}
static void map_drop_entry(Map *m, Entry *e) { free(e->key); e->key = TOMB; m->live--; }

/* Forgets a path and, as a renamed or deleted folder takes its files along, everything under it. */
static void forget(const char *key) {
  const size_t n = strlen(key);
  Entry *e = map_find(&g_map, key, hash_of(key));
  if (e) { map_drop_entry(&g_map, e); g_dirty = 1; }
  for (uint32_t i = 0; i < g_map.cap; i++) {
    Entry *c = &g_map.slot[i];
    if (c->key && c->key != TOMB && !strncmp(c->key, key, n) && c->key[n] == '/') { map_drop_entry(&g_map, c); g_dirty = 1; }
  }
}

static int depth(const char *key) {
  int n = 0;
  for (; *key; key++) n += *key == '/';
  return n;
}

/* The index: one "mode size mtime key" line for each kept path. A path is taken only if the
 * folder that holds its files (<id>) is still listed in its bucket. */
static void load(Map *into, int *off_out, int *dropped_out) {
  FILE *off = fopen(RD_GAME_HOME "/no-stat-cache", "rb");
  if (off) { fclose(off); *off_out = 1; debugPrintf("[statcache] off (no-stat-cache)\n"); return; }
  FILE *f = fopen(INDEX_PATH, "r");
  if (!f) { debugPrintf("[statcache] no index yet\n"); return; }
  Map listed = { 0 };                 /* "<bucket>" once listed, and "<bucket>/<id>" for each folder in it */
  char line[KEY_MAX + 64], key[KEY_MAX], folder[KEY_MAX + sizeof RD_GAME_HOME];
  unsigned taken = 0, dropped = 0;
  const uint64_t t0 = rd_now_ns();
  while (fgets(line, sizeof line, f)) {
    unsigned mode; long long size, mtime; int at = 0;
    if (sscanf(line, "%x %lld %lld %n", &mode, &size, &mtime, &at) < 3 || !at) continue;
    line[strcspn(line, "\r\n")] = 0;
    if (!key_of(line + at, key) || depth(key) < KEPT_DEPTH) continue;
    char *id = key;                   /* the slash before <id> */
    for (int n = 0; n < KEPT_DEPTH; id++) n += *id == '/';
    id--;
    char *end = strchr(id + 1, '/');
    char bucket[KEY_MAX], owner[KEY_MAX];
    snprintf(bucket, sizeof bucket, "%.*s", (int)(id - key), key);
    snprintf(owner, sizeof owner, "%.*s", (int)(end ? end - key : (int)strlen(key)), key);
    if (!map_find(&listed, bucket, hash_of(bucket))) {
      map_put(&listed, bucket, 0, 0, 0);
      snprintf(folder, sizeof folder, "%s%s", RD_GAME_HOME, bucket);
      DIR *dir = opendir(folder);
      for (struct dirent *d; dir && (d = readdir(dir));) {
        char name[KEY_MAX + 300];
        snprintf(name, sizeof name, "%s/%s", bucket, d->d_name);
        if (strlen(name) < KEY_MAX) map_put(&listed, name, 0, 0, 0);
      }
      if (dir) closedir(dir);
    }
    if (map_find(&listed, owner, hash_of(owner)) && map_put(into, key, mode, size, mtime)) taken++;
    else dropped++;
  }
  fclose(f);
  for (uint32_t i = 0; i < listed.cap; i++) if (listed.slot[i].key) free(listed.slot[i].key);
  free(listed.slot);
  *dropped_out = dropped != 0;
  debugPrintf("[statcache] index: %u paths taken, %u dropped, in %llu ms\n", taken, dropped,
              (unsigned long long)((rd_now_ns() - t0) / 1000000));
}

static void save(void) {
  const uint64_t t0 = rd_now_ns();
  unsigned kept = 0;
  size_t length = 0;
  mutexLock(&g_lock);
  size_t room = 1;
  for (uint32_t i = 0; i < g_map.cap; i++)
    if (g_map.slot[i].key && g_map.slot[i].key != TOMB) room += strlen(g_map.slot[i].key) + 64;
  char *text = malloc(room);
  for (uint32_t i = 0; text && i < g_map.cap; i++) {
    const Entry *e = &g_map.slot[i];
    if (!e->key || e->key == TOMB || depth(e->key) < KEPT_DEPTH) continue;
    length += (size_t)sprintf(text + length, "%x %lld %lld %s\n", (unsigned)e->mode, (long long)e->size, (long long)e->mtime, e->key);
    kept++;
  }
  g_dirty = 0;
  const unsigned long long hits = g_hits, misses = g_misses;
  mutexUnlock(&g_lock);
  FILE *f = text ? fopen(INDEX_TMP, "w") : NULL;
  if (!f) { free(text); return; }
  int ok = fwrite(text, 1, length, f) == length;
  free(text);
  ok = fclose(f) == 0 && ok;
  remove(INDEX_PATH);
  if (!ok || rename(INDEX_TMP, INDEX_PATH) != 0) { remove(INDEX_TMP); debugPrintf("[statcache] index not written\n"); return; }
  debugPrintf("[statcache] index written: %u paths in %llu ms (%llu answers from memory, %llu from the card)\n",
              kept, (unsigned long long)((rd_now_ns() - t0) / 1000000), hits, misses);
}

int rd_statcache_stat(const char *path, struct stat *st) {
  char key[KEY_MAX];
  if (!key_of(path, key)) return stat(path, st);
  mutexLock(&g_lock);
  if (!g_loaded) {                    /* the first question reads the index; others meanwhile go to the card */
    g_loaded = 1;
    mutexUnlock(&g_lock);
    Map read = { 0 };
    int off = 0, dropped = 0;
    load(&read, &off, &dropped);
    mutexLock(&g_lock);
    if (g_load_spoiled) {             /* rare: start empty rather than trust what was read */
      for (uint32_t i = 0; i < read.cap; i++) if (read.slot[i].key) free(read.slot[i].key);
      free(read.slot);
      dropped = 1;
    } else {
      g_map = read;
    }
    g_off |= off; g_dirty |= dropped;
    g_loaded = 2;
  }
  if (g_off || g_loaded != 2) { mutexUnlock(&g_lock); return stat(path, st); }
  const uint32_t hash = hash_of(key);
  const Entry *e = map_find(&g_map, key, hash);
  if (e) {
    memset(st, 0, sizeof *st);
    st->st_mode = e->mode; st->st_size = e->size; st->st_nlink = 1;
    st->st_mtime = st->st_atime = st->st_ctime = e->mtime;
    g_hits++;
    mutexUnlock(&g_lock);
    return 0;
  }
  g_misses++;
  const uint64_t gen = g_gen;
  mutexUnlock(&g_lock);
  const int r = stat(path, st);
  if (r != 0) return r;
  mutexLock(&g_lock);
  int writing = g_gen != gen;         /* something changed on the card meanwhile: do not trust this answer later */
  for (int i = 0; !writing && i < WRITERS; i++) writing = g_writer[i].file && !strcmp(g_writer[i].key, key);
  if (!writing && map_put(&g_map, key, st->st_mode, st->st_size, st->st_mtime)) {
    g_dirty = 1;
    g_changed_ns = rd_now_ns();
  }
  mutexUnlock(&g_lock);
  return r;
}

void rd_statcache_tick(int now) {
  if (!g_dirty || g_off) return;      /* read without the lock: a late answer waits one more frame */
  const uint64_t t = rd_now_ns();
  if (!now && (t - g_changed_ns < SETTLE_NS || (g_saved_ns && t - g_saved_ns < SAVE_GAP_NS))) return;
  g_saved_ns = t;
  save();
}

/* ---- what changes the card ---- */
static void changed(const char *path, const FsFile *writer) {
  char key[KEY_MAX];
  const char *at = path ? strstr(path, ROOT) : NULL;
  if (!at) return;
  mutexLock(&g_lock);
  g_gen++;
  g_changed_ns = rd_now_ns();
  if (g_loaded == 1) g_load_spoiled = 1;
  if (!key_of(path, key)) {           /* too long to be a key: it was never remembered */
    mutexUnlock(&g_lock);
    return;
  }
  forget(key);
  if (writer) {
    int i = 0;
    while (i < WRITERS && g_writer[i].file) i++;
    if (i < WRITERS) { g_writer[i].file = writer; strcpy(g_writer[i].key, key); }
    else g_off = 1;                   /* more files written at once than are followed: stop answering */
  }
  mutexUnlock(&g_lock);
}

void rd_statcache_opened(const char *path, unsigned mode, const void *file) {
  if (mode & (FsOpenMode_Write | FsOpenMode_Append)) changed(path, file);
}

void   __real_fsFileClose(FsFile *f);
void   __wrap_fsFileClose(FsFile *f);
Result __real_fsFsCreateFile(FsFileSystem *fs, const char *path, s64 size, u32 option);
Result __wrap_fsFsCreateFile(FsFileSystem *fs, const char *path, s64 size, u32 option);
Result __real_fsFsDeleteFile(FsFileSystem *fs, const char *path);
Result __wrap_fsFsDeleteFile(FsFileSystem *fs, const char *path);
Result __real_fsFsDeleteDirectory(FsFileSystem *fs, const char *path);
Result __wrap_fsFsDeleteDirectory(FsFileSystem *fs, const char *path);
Result __real_fsFsDeleteDirectoryRecursively(FsFileSystem *fs, const char *path);
Result __wrap_fsFsDeleteDirectoryRecursively(FsFileSystem *fs, const char *path);
Result __real_fsFsCleanDirectoryRecursively(FsFileSystem *fs, const char *path);
Result __wrap_fsFsCleanDirectoryRecursively(FsFileSystem *fs, const char *path);
Result __real_fsFsRenameFile(FsFileSystem *fs, const char *cur, const char *to);
Result __wrap_fsFsRenameFile(FsFileSystem *fs, const char *cur, const char *to);
Result __real_fsFsRenameDirectory(FsFileSystem *fs, const char *cur, const char *to);
Result __wrap_fsFsRenameDirectory(FsFileSystem *fs, const char *cur, const char *to);

void __wrap_fsFileClose(FsFile *f) {
  mutexLock(&g_lock);
  for (int i = 0; i < WRITERS; i++) {
    if (g_writer[i].file != f) continue;
    g_writer[i].file = NULL;
    g_gen++;
    g_changed_ns = rd_now_ns();
    forget(g_writer[i].key);          /* an answer taken while it was being written */
  }
  mutexUnlock(&g_lock);
  __real_fsFileClose(f);
}
Result __wrap_fsFsCreateFile(FsFileSystem *fs, const char *path, s64 size, u32 option) {
  changed(path, NULL);
  const Result rc = __real_fsFsCreateFile(fs, path, size, option);
  changed(path, NULL);                     /* an answer taken meanwhile */
  return rc;
}
Result __wrap_fsFsDeleteFile(FsFileSystem *fs, const char *path) {
  changed(path, NULL);
  const Result rc = __real_fsFsDeleteFile(fs, path);
  changed(path, NULL);                     /* an answer taken meanwhile */
  return rc;
}
Result __wrap_fsFsDeleteDirectory(FsFileSystem *fs, const char *path) {
  changed(path, NULL);
  const Result rc = __real_fsFsDeleteDirectory(fs, path);
  changed(path, NULL);                     /* an answer taken meanwhile */
  return rc;
}
Result __wrap_fsFsDeleteDirectoryRecursively(FsFileSystem *fs, const char *path) {
  changed(path, NULL);
  const Result rc = __real_fsFsDeleteDirectoryRecursively(fs, path);
  changed(path, NULL);                     /* an answer taken meanwhile */
  return rc;
}
Result __wrap_fsFsCleanDirectoryRecursively(FsFileSystem *fs, const char *path) {
  changed(path, NULL);
  const Result rc = __real_fsFsCleanDirectoryRecursively(fs, path);
  changed(path, NULL);                     /* an answer taken meanwhile */
  return rc;
}
Result __wrap_fsFsRenameFile(FsFileSystem *fs, const char *cur, const char *to) {
  changed(cur, NULL); changed(to, NULL);
  const Result rc = __real_fsFsRenameFile(fs, cur, to);
  changed(cur, NULL); changed(to, NULL);   /* an answer taken while it moved */
  return rc;
}
Result __wrap_fsFsRenameDirectory(FsFileSystem *fs, const char *cur, const char *to) {
  changed(cur, NULL); changed(to, NULL);
  const Result rc = __real_fsFsRenameDirectory(fs, cur, to);
  changed(cur, NULL); changed(to, NULL);
  return rc;
}
