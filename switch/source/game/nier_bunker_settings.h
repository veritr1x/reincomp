/* Native inputs to the same display_patch.c entry point as Bunker's Android
 * player. Only settings explicitly written by Display override the game. */
#ifndef NIER_BUNKER_SETTINGS_H
#define NIER_BUNKER_SETTINGS_H

#include <stdio.h>
#include <string.h>

enum { NIER_FPS_UNLIMITED = 1000 };  /* Same display.conf value as Bunker's other players. */

typedef struct {
  int fps, size, effects_off;
} NierDisplay;

static inline NierDisplay nier_read_display(FILE *in, int high_frame_rate) {
  NierDisplay value = { .fps = high_frame_rate ? 60 : 0 };
  char line[256], field[48], choice[48];
  while (in && fgets(line, sizeof line, in)) {
    if (sscanf(line, " %47[a-z_] = %47s", field, choice) != 2) continue;
    int on = !strcmp(choice, "on"), off = !strcmp(choice, "off");
    if (!strcmp(field, "fps")) {
      if (!strcmp(choice, "30")) value.fps = 0;
      else if (!strcmp(choice, "45")) value.fps = 45;
      else if (!strcmp(choice, "60")) value.fps = 60;
      else if (!strcmp(choice, "1000")) value.fps = NIER_FPS_UNLIMITED;
    } else if (!strcmp(field, "resolution")) {
      /* Unity RenderTargetSize values. Leave unsupported mobile settings
       * at the game's 720p default, including old supersampling profiles. */
      value.size = !strcmp(choice, "540") ? 3 : !strcmp(choice, "640") ? 4 :
                   !strcmp(choice, "1080") ? 6 : 0;
    } else if (on || off) {
      int flag = !strcmp(field, "shadows") ? 1 : !strcmp(field, "reflections") ? 2 :
                 !strcmp(field, "bloom") ? 4 : 0;
      if (off) value.effects_off |= flag;
      else value.effects_off &= ~flag;
    }
  }
  return value;
}
#endif
