/* The exchange of two NRO files at startup, including an interruption at each
 * step. It works in a temporary directory of its own. */
#include <assert.h>
#include <stdlib.h>
#include <unistd.h>
#include "../../source/server/nx_update_files.h"

static void player(const char *path, char kind, int complete) {
  unsigned char image[8192] = {0};
  uint32_t start = 4096;
  uint64_t offset = 56, size = sizeof image - start - offset;
  memcpy(image + 16, "NRO0", 4);
  memcpy(image + 24, &start, 4);
  memcpy(image + start, "ASET", 4);
  memcpy(image + start + 40, &offset, 8);
  memcpy(image + start + 48, &size, 8);
  image[start + 60] = (unsigned char)kind;
  FILE *f = fopen(path, "wb");
  assert(f && fwrite(image, 1, sizeof image - (complete ? 0 : 1), f));
  fclose(f);
}

static int version(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  assert(!fseeko(f, 4096 + 60, SEEK_SET));
  int kind = fgetc(f);
  fclose(f);
  return kind;
}

int main(void) {
  char root[] = "/tmp/nx-update-XXXXXX";
  assert(mkdtemp(root) && !chdir(root));
  NxUpdateFiles f;
  assert(!nx_update_names(&f, NULL) && !nx_update_names(&f, "game.nsp") && !nx_update_names(&f, ".nro"));
  char longer[NX_UPDATE_PATH + 8];
  memset(longer, 'a', sizeof longer);
  strcpy(longer + sizeof longer - 5, ".nro");
  assert(!nx_update_names(&f, longer));
  assert(nx_update_names(&f, "My Bunker.old.nro") == 2 && !strcmp(f.program, "My Bunker.nro"));
  assert(nx_update_names(&f, "My Bunker.nro") == 1);
  assert(!strcmp(f.pending, "My Bunker.nro.new") && !strcmp(f.previous, "My Bunker.old.nro"));

  /* Nothing to install, then a damaged file that must not replace a working player. */
  player(f.program, 'a', 1);
  assert(!nx_update_swap(&f) && version(f.program) == 'a');
  player(f.pending, 'x', 0);
  assert(!nx_update_swap(&f) && version(f.program) == 'a' && !nx_update_exists(f.pending));

  /* The previous version stays through the first start and goes at the second. */
  player(f.pending, 'b', 1);
  assert(nx_update_swap(&f) && version(f.program) == 'b' && version(f.previous) == 'a');
  assert(!nx_update_exists(f.pending) && !nx_update_swap(&f));
  nx_update_settle(&f);
  assert(version(f.previous) == 'a' && !nx_update_exists(f.marker));
  nx_update_settle(&f);
  assert(!nx_update_exists(f.previous) && version(f.program) == 'b');
  nx_update_settle(&f);
  assert(version(f.program) == 'b');

  /* A leftover previous version makes room for the current one. */
  player(f.previous, 'a', 1);
  player(f.pending, 'c', 1);
  assert(nx_update_swap(&f) && version(f.program) == 'c' && version(f.previous) == 'b');

  /* Power loss between the renames: the kept version finishes the exchange. */
  player(f.pending, 'd', 1);
  assert(!remove(f.previous) && !rename(f.program, f.previous));
  assert(nx_update_resume(&f) && version(f.program) == 'd' && version(f.previous) == 'c');
  /* Started by hand afterwards it must leave the installed version alone. */
  player(f.pending, 'e', 1);
  assert(!nx_update_resume(&f) && version(f.program) == 'd');
  remove(f.pending);
  remove(f.program);
  assert(!nx_update_resume(&f) && version(f.previous) == 'c');

  /* If the new file cannot take the name, the running version gets it back. */
  assert(!rename(f.previous, f.program));
  player(f.pending, 'f', 1);
  NxUpdateFiles blocked = f;
  strcpy(blocked.program, "missing/Bunker.nro");
  assert(!nx_update_swap(&blocked) && version(f.program) == 'c' && version(f.pending) == 'f');

  remove(f.program);
  remove(f.pending);
  remove(f.marker);
  assert(!chdir("/") && !rmdir(root));
  puts("update files OK");
  return 0;
}
