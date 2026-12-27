/* Standalone. No APK, master data, save or real asset IDs are needed. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../../source/server/nx_assets.h"
#include "rd_game.h"

#define TEMP RD_GAME_HOME_DIR "/octo/d/"
#define MD "aa112233445566778899001122334455"
#define URL "http://127.0.0.1:40080/test-assetbundle/"

static void record(FILE *f, int type, const char *name, const char *key) {
  size_t n = strlen(name), k = strlen(key);
  assert(42+n+k < 128);
  fputc(type == 'A' ? 18 : 34, f);
  fputc((int)(40+n+k), f);
  fputc(26, f);
  fputc((int)n, f);
  fwrite(name, 1, n, f);
  fputc(32, f); fputc(9, f);
  fputc(82, f); fputc(32, f);
  fwrite(MD, 1, 32, f);
  fputc(90, f); fputc((int)k, f);
  fwrite(key, 1, k, f);
}

int main(void) {
  char tmp[]="/tmp/asset-test-XXXXXX", file[1300], list[128], expected[256], digest[33];
  assert(mkdtemp(tmp));
  snprintf(list, sizeof list, "%s/list.bin", tmp);
  FILE *f = fopen(list, "wb");
  assert(f);
  fputs("\x12\xff\xff\xff", f);
  assert(!fclose(f));
  assert(!nx_assets_init(tmp));
  f = fopen(list, "wb");
  assert(f);
  record(f, 'A', "dir)scene", "ab");
  record(f, 'R', "movie)intro.mp4", "ab");
  record(f, 'A', "dir)..)secret", "cd");
  record(f, 'A', "dir/other", "ef");
  assert(!fclose(f));
  assert(nx_assets_init(tmp) == 4);
  assert(!nx_assets_init(tmp));
  assert(nx_assets_download(URL "ab?x=1",TEMP "416162",file,sizeof file,digest)==9);
  snprintf(expected,sizeof expected,"%s/assetbundle/dir/scene.assetbundle",tmp);
  assert(!strcmp(expected,file) && !strcmp(digest,MD));
  assert(nx_assets_download("http://127.0.0.1:40080/test-resources/ab","sdmc:" TEMP "526162",file,sizeof file,digest)==9);
  snprintf(expected,sizeof expected,"%s/resources/movie/intro.mp4",tmp);
  assert(!strcmp(expected,file));
  assert(!nx_assets_download(URL "cd",TEMP "416364",file,sizeof file,digest));
  assert(!nx_assets_download(URL "ef",TEMP "416566",file,sizeof file,digest));
  assert(!nx_assets_download(URL "ab",TEMP "416162",file,4,digest));
  assert(!nx_assets_download(URL "abc",TEMP "416162",file,sizeof file,digest));
  assert(!nx_assets_download(URL "ab",TEMP "41616",file,sizeof file,digest));
  assert(!nx_assets_download(URL "ab",TEMP "526162",file,sizeof file,digest));
  assert(!nx_assets_download(URL "ab",TEMP "416162/test",file,sizeof file,digest));
  assert(!unlink(list) && !rmdir(tmp));
  puts("catalog and fallback cases passed");
  return 0;
}
