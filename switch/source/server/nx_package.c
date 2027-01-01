/* Start directly from a browser-built NRO plus the player's extracted assets.
 * A completed install is reused. Only the generated files listed here may be
 * replaced. In particular a failed update must never delete a user's save. */
#include <switch.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "nx_package.h"
#include "nxgo.h"
#include "nx_pods.h"
#include "nx_programs.h"
#include "nx_assets.h"
#include "nx_net.h"
#include "nx_update.h"
#include "rd_game.h"
#include "rd_zip.h"
#include "util.h"

#define GAME_DIR RD_GAME_HOME "/game"
#define RELEASE GAME_DIR "/assets/release"
/* This is the server's internal name for the active region's database. */
#define MASTER RELEASE "/20240404193219.bin.e"
#define RECEIPT RD_GAME_HOME "/.installed"
#define DATA_DIR RD_GAME_HOME "/data"
#define PATCHER DATA_DIR "/patcher"
#define ORIGINAL PATCHER "/origin.bin.e"
#define APK RD_GAME_HOME "/" RD_BASE_APK_NAME
#ifdef NIER_EMU
#define BUILD_PROFILE "emu"
#else
#define BUILD_PROFILE "device"
#endif

/* The web builder only ships a template matching this version and region. */
static const char version[] = "BUNKER_NX_RUNTIME/1/" RD_GAME_REGION "/" BUILD_PROFILE;
#ifdef NIER_JP
#define APK_SIZE 270384690
#define ORIGINAL_SIZE 7584512
#define ORIGINAL_SHA "13730fb40bafaeace7a4eedb3dc9029200bac3ccdc334035bb6d2aebc2209b69"
#define APK_SHA "e2d3416993458c4d9bccb64ff914928646cf01d50056108806385f387c5efa65"
#else
#define APK_SIZE 279828053
#define ORIGINAL_SIZE 7801104
#define ORIGINAL_SHA "60555788242de9a0580b0d86f6d109d67bd9cabd16d7bcda9b9a99745f270778"
#define APK_SHA "807825fb2c82a2f386cfd8102dac3d83308067d541cabf8352e187f06a5ef90b"
#endif

static char assets[720];
static int started;
const char *nx_package_assets(void) { return assets; }

/* What a new player has to accept to run with the files in this one. Only
 * console players are published, so an emulator build with UPDATES=1 takes
 * those. Other emulator builds must not contain the console's marker: the web
 * builder tells the two apart by it. */
void nx_package_identity(const char **player, const char **apk, const char **original) {
#if defined(NIER_EMU) && defined(NIER_UPDATES)
  *player = "BUNKER_NX_RUNTIME/1/" RD_GAME_REGION "/device";
#else
  *player = version;
#endif
  *apk = APK_SHA;
  *original = ORIGINAL_SHA;
}

static void progress(const char *message) {
  printf("\x1b[2J\x1b[4;6HBunker   /   " RD_PACKAGE_FOLDER
         "\x1b[7;6H%s\x1b[10;6HPlease keep the game open.", message);
  consoleUpdate(NULL);
  debugPrintf("[package] %s\n", message);
  debug_log_flush();
}

static void NX_NORETURN fail(const char *message) {
  debugPrintf("[package] Error: %s\n", message);
  debug_log_flush();
  printf("\x1b[2J\x1b[3;4HBunker  /  " RD_PACKAGE_FOLDER "\n\n%s\n\nGame folder: " RD_GAME_HOME
         "\n\nPress A to exit.\n", message);
  consoleUpdate(NULL);
  PadState pad;
  padConfigureInput(1, HidNpadStyleSet_NpadStandard);
  padInitializeDefault(&pad);
  while (appletMainLoop()) {
    padUpdate(&pad);
    if (padGetButtonsDown(&pad) & HidNpadButton_A) break;
    svcSleepThread(16000000);
  }
  consoleExit(NULL);
  extern void NX_NORETURN __libnx_exit(int rc);
  __libnx_exit(1);
}

static int exists(const char *path, uint64_t size) {
  struct stat st;
  return !stat(path, &st) && S_ISREG(st.st_mode) && st.st_size > 0 &&
         (!size || (uint64_t)st.st_size == size);
}

static int find_assets(const char *directory) {
  static const char *variants[] = { "/revisions/0", "/revision/0", "/0" };
  char path[sizeof assets + 32];
  for (unsigned i = 0; i < sizeof variants / sizeof *variants; i++) {
    int len = snprintf(assets, sizeof assets, "%s%s", directory, variants[i]);
    if (len < 0 || (size_t)len >= sizeof assets) continue;
    snprintf(path, sizeof path, "%s/list.bin", assets);
    if (!exists(path, 0)) continue;
    struct stat st;
    snprintf(path, sizeof path, "%s/assetbundle", assets);
    if (!stat(path, &st) && S_ISDIR(st.st_mode)) return 1;
  }
  return 0;
}

static int locate_assets(const char *program) {
  if (program && !strncmp(program, "sdmc:/", 6)) {
    const char *slash = strrchr(program, '/');
    if (slash && slash - program < 680) {
      char directory[680];
      size_t len = (size_t)(slash - program);
      memcpy(directory, program, len);
      directory[len] = 0;
      if (find_assets(directory)) return 1;
    }
  }
  return find_assets(RD_GAME_HOME);
}

static void make_dir(const char *path) {
  if (mkdir(path, 0777) && errno != EEXIST) fail("Could not create a game folder. Check SD card space.");
}

static int install_file(FILE *src, uint64_t offset, uint64_t length, const char *path,
                        const char *check) {
  if (!src || !length || length > APK_SIZE || fseeko(src, offset, SEEK_SET)) return 0;
  char temp[256];
  if (snprintf(temp, sizeof temp, "%s.partial", path) >= (int)sizeof temp) return 0;
  FILE *dest = fopen(temp, "wb");
  if (!dest) return 0;
  setvbuf(dest, NULL, _IONBF, 0);
  size_t block = 1024 * 1024;
  unsigned char *buffer = malloc(block);
  Sha256Context ctx;
  if (check) sha256ContextCreate(&ctx);
  while (buffer && length) {
    size_t n = length < block ? (size_t)length : block;
    if (fread(buffer, 1, n, src) != n || fwrite(buffer, 1, n, dest) != n) break;
    if (check) sha256ContextUpdate(&ctx, buffer, n);
    length -= n;
  }
  free(buffer);
  int ok = !fclose(dest) && !length;
  if (ok && check) {
    unsigned char hash[32];
    char value[65];
    sha256ContextGetHash(&ctx, hash);
    for (int i = 0; i < 32; ++i) snprintf(value + 2 * i, 3, "%02x", hash[i]);
    ok = !strcmp(value, check);
  }
  if (ok && remove(path) && errno != ENOENT) ok = 0;
  if (ok && rename(temp, path)) ok = 0;
  if (!ok) remove(temp);
  return ok;
}

static int check_region(void) {
  FILE *in = fopen("romfs:/region.txt", "rb");
  if (!in) return 0;
  char region[16] = {0};
  int ok = fgets(region, sizeof region, in) && !strcmp(region, RD_GAME_REGION "\n");
  fclose(in);
  return ok;
}

static int master_stamp(char *stamp, size_t cap) {
  struct stat st;
  if (stat("romfs:/master.bin", &st) || st.st_size < 1024 || st.st_size > 32 * 1024 * 1024)
    return 0;
  FILE *f = fopen("romfs:/master.bin", "rb");
  if (!f) return 0;
  size_t n = (size_t)st.st_size;
  void *p = malloc(n);
  int ok = p && fread(p, 1, n, f) == n;
  fclose(f);
  if (ok) {
    unsigned char hash[32];
    progress("Checking the master data version...");
    sha256CalculateHash(hash, p, n);
    size_t pos = (size_t)snprintf(stamp, cap, "%s/" APK_SHA "/", version);
    if (pos + 65 > cap) ok = 0;
    else for (int i = 0; i < 32; i++) snprintf(stamp + pos + 2 * i, 3, "%02x", hash[i]);
  }
  free(p);
  return ok ? (int)n : 0;
}

static void install(void) {
  progress("Mounting the game package...");
  if (R_FAILED(romfsInit()) && R_FAILED(romfsMountFromCurrentProcess("romfs")))
    fail("Missing game data. Build a complete NRO with the Bunker web builder.");
  char stamp[256], old[256] = {0};
  progress("Reading master data...");
  int master = master_stamp(stamp, sizeof stamp);
  progress("Checking the game region...");
  if (!master) fail("The NRO contains no readable master data.");
  if (!check_region()) fail("This NRO was built with a different game region.");
  if (!exists("romfs:/base.apk", APK_SIZE)) fail("The APK in this NRO is incomplete. Rebuild the NRO.");
  FILE *receipt = fopen(RECEIPT, "rb");
  if (receipt) {
    (void)fread(old, 1, sizeof old - 1, receipt);
    fclose(receipt);
  }
  int fresh = strcmp(stamp, old) || !exists(APK, APK_SIZE);
  if (fresh) {
    progress("Preparing the game files. This only runs on first launch or update.");
    FILE *src = fopen("romfs:/base.apk", "rb");
    int ok = install_file(src, 0, APK_SIZE, APK, APK_SHA);
    if (src) fclose(src);
    if (!ok) fail("Could not install the game. Check your NRO and free SD space.");
  }
  static const struct { const char *source, *dest; } libraries[] = {
#define LIB(name) { "lib/arm64-v8a/" name, RD_GAME_HOME "/" name }
    LIB(RD_LIB_MAIN), LIB(RD_LIB_UNITY), LIB(RD_LIB_IL2CPP), LIB(RD_LIB_GRPC), LIB(RD_LIB_FASTAES),
#undef LIB
  };
  FILE *apk = fopen(APK, "rb");
  if (!apk) fail("Cannot read base.apk.");
  for (unsigned i = 0; i < sizeof libraries / sizeof *libraries; ++i) {
    rd_zip_entry entry;
    if (rd_zip_find(apk, libraries[i].source, &entry) || entry.method || entry.size != entry.comp_size ||
        entry.size > APK_SIZE || entry.data_offset > APK_SIZE - entry.size)
      fail("An expected game library is missing from this APK.");
    if (fresh || !exists(libraries[i].dest, entry.size)) {
      progress(libraries[i].source);
      if (!install_file(apk, entry.data_offset, entry.size, libraries[i].dest, NULL))
        fail("Cannot install the game libraries. Check free SD space.");
    }
  }
  fclose(apk);
  make_dir(GAME_DIR);
  make_dir(GAME_DIR "/assets");
  make_dir(RELEASE);
  /* Content always builds from the original regional file. Seed missing
   * originals on upgrades too, without overwriting an imported original. */
  if (!exists(ORIGINAL, 0)) {
    make_dir(DATA_DIR);
    make_dir(PATCHER);
    progress("Preparing the original master data for Content...");
    FILE *src = fopen("romfs:/original-master.bin.e", "rb");
    int ok = exists("romfs:/original-master.bin.e", ORIGINAL_SIZE) &&
             install_file(src, 0, ORIGINAL_SIZE, ORIGINAL, ORIGINAL_SHA);
    if (src) fclose(src);
    if (!ok) fail("Check the original master data for this edition and rebuild the NRO.");
  }
  /* A custom selection or calendar can change the live file's size.
   * Replacing the NRO or restarting must not reset that selection. */
  int managed = exists(MASTER, 0) && (exists(PATCHER "/active.json", 0) ||
                exists(DATA_DIR "/content.json", 0) || exists(DATA_DIR "/calendar.json", 0));
  int install_master = !managed && (fresh || !exists(MASTER, master));
  if (install_master) {
    FILE *src = fopen("romfs:/master.bin", "rb");
    int ok = install_file(src, 0, master, MASTER, NULL);
    if (src) fclose(src);
    if (!ok) fail("Could not install master data. Check SD space.");
  }
  if (fresh || install_master) {
    receipt = fopen(RECEIPT, "wb");
    if (!receipt || fputs(stamp, receipt) < 0 || fclose(receipt))
      fail("Could not save install information.");
  }
  /* The web application continues to serve the packaged files from RomFS. */
}

/* Both 3.7.1 releases use the same Octo format marker. Without it a new
 * game process discards the previous download cache. Match the desktop
 * cache publisher and leave any existing version entirely to the game. */
static void init_octo_version(void) {
  const char path[] = RD_GAME_HOME "/octo/v";
  const char temp[] = RD_GAME_HOME "/octo/.version-new";
  static const unsigned char format[] = {4, 8, 2, 0};
  make_dir(RD_GAME_HOME "/octo");
  struct stat st;
  if (!stat(path, &st) || errno != ENOENT) return;
  FILE *file = fopen(temp, "wb");
  if (!file) return;
  int ok = fwrite(format, 1, sizeof format, file) == sizeof format;
  if (fclose(file) || !ok || rename(temp, path)) remove(temp);
}

int nx_package_start(const char *program) {
  consoleInit(NULL);
  /* RomFS keeps this NRO open. Exchange the files before it is mounted. */
  if (nx_update_begin(program)) {
    progress("Starting the updated player...");
    nx_update_relaunch(1);
    consoleExit(NULL);
    return 0;
  }
  progress("Checking local game data...");
  debugPrintf("[package] %s\n", version);
  if (!locate_assets(program))
    fail("Place the extracted revision/0 or revisions/0 folder beside this NRO.\n"
         "It must include list.bin, assetbundle and resources.");
  install();
  init_octo_version();
  progress("Indexing local assets...");
  int entries = nx_assets_init(assets);
  debugPrintf("[package] %d local asset entries\n", entries);
  if (!entries) fail("Could not read list.bin. Check the extracted asset folder beside this NRO.");
  if (!nx_net_init()) fail("The Switch socket service is unavailable.");
  int first = !exists(RD_GAME_HOME "/data/game.db", 0);
  if (!nxgo_start(RD_GAME_HOME, assets, RD_BUNKER_OFFSET)) fail("Could not start Bunker.");
  started = 1;
  /* Populate the same master tables and localized names as the other
   * players while the server installs. Keep this work out of gameplay. */
#ifdef NIER_EMU
  remove(RD_GAME_HOME "/bunker-site.json");
#endif
  if (!nx_pods_start()) nx_pods_preparing(-1);
  for (unsigned i = 0; nxgo_status() >= 0 && (!nxgo_status() ||
       (nx_pods_state() >= 0 && nx_pods_state() < 3)); ++i) {
    if (!appletMainLoop()) {
      nx_package_stop();
      consoleExit(NULL);
      return 0;
    }
    if (i % 10 == 0) {
      char message[128];
      const char *what = first ? "Building local game data. This can take several minutes." :
                                 "Starting local Bunker...";
      if (nx_pods_state() == 1) what = "Preparing Pod Programs game data...";
      if (nx_pods_state() == 2) what = "Preparing item and character names...";
      snprintf(message, sizeof message, "%s  %um %02us", what, i / 600, (i / 10) % 60);
      progress(message);
    }
    svcSleepThread(100000000);
  }
  if (nxgo_status() < 0) fail("Bunker stopped. Check the master data and free SD space.");
  if (nx_pods_state() < 0) debugPrintf("[package] Bunker web app failed to start\n");
  int update = nx_update_run();
  if (update) {
    if (update > 0) progress("Restarting to finish the update...");
    nx_package_stop();
    if (update > 0) nx_update_relaunch(1);
    consoleExit(NULL);
    return 0;
  }
  if (!nx_prepare_programs(progress)) {
    nx_package_stop();
    consoleExit(NULL);
    return 0;
  }
  nx_update_started();
  progress("Starting the game...");
  consoleExit(NULL);
  return 1;
}

void nx_package_stop(void) {
  nx_programs_close();
  if (!started) return;
  started = 0;
  nx_pods_stop();
  nx_pods_close();
#ifdef NIER_EMU
  remove(RD_GAME_HOME "/bunker-site.json");
#endif
  nxgo_stop();
  for (int i = 0; i < 100 && nxgo_status() >= 0; ++i) svcSleepThread(50000000);
  debug_log_flush();
}
