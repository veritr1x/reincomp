/* Updates on the console. tools/pods/nx_update.py builds the new NRO from the
 * release's empty player and the game files in this one. The questions and the
 * progress are drawn here, on the text console that is still open at startup.
 * They do not depend on the web applet. */
#include <switch.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "nx_pods.h"
#include "nx_update.h"
#include "nx_update_files.h"
#include "rd_game.h"
#include "util.h"

#define CHECK_SECONDS 6

static NxUpdateFiles files;
static int kind;          /* nx_update_names() */
static atomic_int choice;
static Mutex lock;
static struct { int state, percent; char text[256]; } report;

static void draw(const char *title, const char *body, const char *keys) {
  /* The console has 80 columns. Break a longer title at a space. */
  int cut = (int)strlen(title);
  if (cut > 74) for (cut = 74; cut && title[cut] != ' '; --cut) {}
  printf("\x1b[2J\x1b[4;6HBunker   /   " RD_PACKAGE_FOLDER "\x1b[7;6H%.*s\x1b[8;6H%s\x1b[10;6H%s\x1b[13;6H%s",
         cut, title, title[cut] ? title + cut + 1 : "", body, keys);
  consoleUpdate(NULL);
}

static void wait_for_a(void) {
  PadState pad;
  padConfigureInput(1, HidNpadStyleSet_NpadStandard);
  padInitializeDefault(&pad);
  while (appletMainLoop()) {
    padUpdate(&pad);
    if (padGetButtonsDown(&pad) & HidNpadButton_A) break;
    consoleUpdate(NULL);
    svcSleepThread(16000000);
  }
}

int nx_update_begin(const char *program) {
  choice = NX_UPDATE_WAITING;
  report.state = NX_UPDATE_NONE;
#if defined(NIER_EMU) && defined(NIER_UPDATES)
  /* Ryujinx starts an NRO without its path. Its launcher requires this one. */
  if (!program || !*program) program = RD_GAME_HOME "/" RD_PACKAGE_FOLDER ".nro";
#elif defined(NIER_EMU)
  program = NULL;  /* Releases carry players for the console only. */
#endif
  kind = program && !strncmp(program, "sdmc:/", 6) ? nx_update_names(&files, program) : 0;
  int done = kind == 1 ? nx_update_swap(&files) : kind == 2 ? nx_update_resume(&files) : 0;
  if (kind == 1 && !done && nx_update_exists(files.pending)) debugPrintf("[update] could not exchange the NRO\n");
  if (done) {
    fsdevCommitDevice("sdmc");
    debugPrintf("[update] installed\n");
  } else if (kind == 1) {
    report.state = NX_UPDATE_CHECKING;
  }
  if (!kind && program) debugPrintf("[update] unavailable for %s\n", program);
  return done;
}

const char *nx_update_program(void) { return kind == 1 ? files.program : NULL; }
int nx_update_choice(void) { return choice; }

void nx_update_report(int state, const char *text, int percent) {
  mutexLock(&lock);
  report.state = state;
  report.percent = percent;
  snprintf(report.text, sizeof report.text, "%s", text);
  mutexUnlock(&lock);
}

int nx_update_online(void) {
  if (R_FAILED(nifmInitialize(NifmServiceType_User))) return 0;
  NifmInternetConnectionType type;
  NifmInternetConnectionStatus status;
  u32 strength;
  Result rc = nifmGetInternetConnectionStatus(&type, &strength, &status);
  nifmExit();
  return R_SUCCEEDED(rc) && status == NifmInternetConnectionStatus_Connected;
}

int64_t nx_update_free_space(void) {
  FsFileSystem *card = fsdevGetDeviceFileSystem("sdmc");
  s64 size = 0;
  return card && R_SUCCEEDED(fsFsGetFreeSpace(card, "/", &size)) ? size : 0;
}

static int run(void) {
  PadState pad;
  padConfigureInput(1, HidNpadStyleSet_NpadStandard);
  padInitializeDefault(&pad);
  const uint64_t start = armGetSystemTick();
  int shown = -1, shown_percent = -2, awake = 0, result = 0;
  char text[sizeof report.text], shown_text[sizeof report.text] = "", body[320];
  for (;;) {
    if (!appletMainLoop()) { result = -1; break; }
    padUpdate(&pad);
    const u64 down = padGetButtonsDown(&pad);
    mutexLock(&lock);
    const int state = report.state, percent = report.percent;
    memcpy(text, report.text, sizeof text);
    mutexUnlock(&lock);
    const int changed = state != shown || percent != shown_percent || strcmp(text, shown_text);
    shown = state;
    shown_percent = percent;
    memcpy(shown_text, text, sizeof text);

    if (state == NX_UPDATE_NONE) break;
    if (state == NX_UPDATE_READY) { result = 1; break; }
    if (state == NX_UPDATE_CHECKING) {
      if (changed) draw("Checking for updates...", "", "B   Skip");
      /* A late answer finds this choice and ends quietly. */
      if ((down & HidNpadButton_B) || armTicksToNs(armGetSystemTick() - start) > CHECK_SECONDS * 1000000000ull) {
        choice = NX_UPDATE_LATER;
        break;
      }
    } else if (state == NX_UPDATE_OFFER) {
      if (changed) {
        snprintf(body, sizeof body, "re[in]comp %s is available. Your saves and settings stay in place.", text);
        draw(body, "The download is about 160 MB. Keep the console charged.",
             "A   Update now\x1b[14;6HB   Later\x1b[15;6HX   Skip this version");
      }
      if (down & HidNpadButton_A) {
        choice = NX_UPDATE_INSTALL;
        draw("Preparing the update...", "", "");
      } else if (down & (HidNpadButton_B | HidNpadButton_X)) {
        choice = down & HidNpadButton_B ? NX_UPDATE_LATER : NX_UPDATE_SKIP;
        break;
      }
    } else if (state == NX_UPDATE_WORKING) {
      if (!awake) { awake = 1; appletSetAutoSleepDisabled(true); }
      if (choice == NX_UPDATE_LATER) {
        /* The service removes its temporary files, then reports NONE. */
      } else if (down & HidNpadButton_B) {
        choice = NX_UPDATE_LATER;
        draw("Canceling...", "", "");
      } else if (changed) {
        if (percent >= 0) snprintf(body, sizeof body, "%d%%", percent);
        else body[0] = 0;
        draw(text, body, "B   Cancel");
      }
    } else {
      draw(text, "Your current version is unchanged.", "A   Play");
      wait_for_a();
      break;
    }
    consoleUpdate(NULL);
    svcSleepThread(16000000);
  }
  if (awake) appletSetAutoSleepDisabled(false);
  return result;
}

int nx_update_run(void) { return kind == 1 && nx_pods_state() == 3 ? run() : 0; }

void nx_update_started(void) {
  if (kind == 1) nx_update_settle(&files);
}

void nx_update_relaunch(int wait) {
  char arguments[NX_UPDATE_PATH + 4];
  snprintf(arguments, sizeof arguments, "\"%s\"", files.program);
  if (kind && envHasNextLoad() && R_SUCCEEDED(envSetNextLoad(files.program, arguments))) return;
  if (!wait) return;
  draw("Close Bunker and open it again to finish the update.", "", "A   Close");
  wait_for_a();
}
