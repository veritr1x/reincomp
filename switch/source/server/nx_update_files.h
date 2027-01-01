/* File names and the exchange of two versions of the player, with standard
 * calls only (tools/tests/test_update_files.c runs them on the host).
 *
 * The SD card's file system cannot replace a file in one step. The running
 * version is therefore renamed, never deleted, before the new one takes its
 * name. It keeps the .nro extension so that the homebrew menu can still start
 * it: if power fails between the two renames it is the only one in the folder. */
#ifndef NIER_NX_UPDATE_FILES_H
#define NIER_NX_UPDATE_FILES_H

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define NX_UPDATE_PATH 640
typedef struct {
  char program[NX_UPDATE_PATH], pending[NX_UPDATE_PATH + 16];
  char previous[NX_UPDATE_PATH + 16], marker[NX_UPDATE_PATH + 16];
} NxUpdateFiles;

static int nx_update_ends(const char *text, const char *suffix) {
  size_t n = strlen(text), m = strlen(suffix);
  return n > m && !strcmp(text + n - m, suffix);
}

/* 1 for an installed player, 2 when PROGRAM is the kept previous version, else 0. */
static int nx_update_names(NxUpdateFiles *f, const char *program) {
  memset(f, 0, sizeof *f);
  if (!program || strlen(program) >= NX_UPDATE_PATH || !nx_update_ends(program, ".nro")) return 0;
  int kept = nx_update_ends(program, ".old.nro");
  int stem = (int)(strlen(program) - strlen(kept ? ".old.nro" : ".nro"));
  snprintf(f->program, sizeof f->program, "%.*s.nro", stem, program);
  snprintf(f->previous, sizeof f->previous, "%.*s.old.nro", stem, program);
  snprintf(f->pending, sizeof f->pending, "%s.new", f->program);
  snprintf(f->marker, sizeof f->marker, "%s.updated", f->program);
  return kept ? 2 : 1;
}

static int nx_update_exists(const char *path) {
  struct stat st;
  return !stat(path, &st);
}

/* A complete player: the RomFS that holds the game ends where the file does. */
static int nx_update_complete(const char *path) {
  struct stat st;
  unsigned char head[32], assets[56];
  uint32_t start;
  uint64_t offset, size;
  if (stat(path, &st) || st.st_size < 4096) return 0;
  FILE *file = fopen(path, "rb");
  if (!file) return 0;
  int ok = fread(head, 1, sizeof head, file) == sizeof head && !memcmp(head + 16, "NRO0", 4);
  if (ok) {
    memcpy(&start, head + 24, 4);
    ok = !fseeko(file, (off_t)start, SEEK_SET) && fread(assets, 1, sizeof assets, file) == sizeof assets &&
         !memcmp(assets, "ASET", 4);
  }
  if (ok) {
    memcpy(&offset, assets + 40, 8);
    memcpy(&size, assets + 48, 8);
    ok = size && start + offset + size == (uint64_t)st.st_size;
  }
  fclose(file);
  return ok;
}

/* 1 when the file named PROGRAM is now the new version. On any failure the
 * running version has its own name again. */
static int nx_update_swap(const NxUpdateFiles *f) {
  if (!nx_update_exists(f->pending)) return 0;
  if (!nx_update_complete(f->pending)) {
    remove(f->pending);
    return 0;
  }
  if (remove(f->previous) && errno != ENOENT) return 0;
  if (rename(f->program, f->previous)) return 0;
  if (rename(f->pending, f->program)) {
    rename(f->previous, f->program);
    return 0;
  }
  FILE *marker = fopen(f->marker, "wb");
  if (marker) fclose(marker);
  return 1;
}

/* The kept version was started because the exchange stopped halfway. */
static int nx_update_resume(const NxUpdateFiles *f) {
  return !nx_update_exists(f->program) && nx_update_complete(f->pending) && !rename(f->pending, f->program);
}

/* The first good start of a new version keeps the previous one, the second removes it. */
static void nx_update_settle(const NxUpdateFiles *f) {
  if (remove(f->marker)) remove(f->previous);
}

#endif
