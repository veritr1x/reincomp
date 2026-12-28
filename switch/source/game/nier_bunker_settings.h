/* Native inputs to the same display_patch.c entry point as Bunker's Android
 * player. Only settings explicitly written by Display override the game. */
#ifndef NIER_BUNKER_SETTINGS_H
#define NIER_BUNKER_SETTINGS_H

#include <stdio.h>
#include <string.h>

typedef struct {
  int fps, size, idle, heat, effects_off, upscale, supersample;
} NierDisplay;

static inline NierDisplay nier_read_display(FILE *in, int high_frame_rate) {
  NierDisplay value = { .fps = high_frame_rate ? 60 : 0 };
  char line[256], field[48], choice[48];
  while (in && fgets(line, sizeof line, in)) {
    if (sscanf(line, " %47[a-z_] = %47s", field, choice) != 2) continue;
    int on = !strcmp(choice, "on"), off = !strcmp(choice, "off");
    if (!strcmp(field, "fps")) {
      if (!strcmp(choice, "30")) value.fps = 0;
      else if (!strcmp(choice, "60") || !strcmp(choice, "90") || !strcmp(choice, "120") ||
               !strcmp(choice, "max") || !strcmp(choice, "1000")) value.fps = 60;
    } else if (!strcmp(field, "resolution")) {
      value.size = !strcmp(choice, "540") ? 3 : !strcmp(choice, "640") ? 4 :
                   !strcmp(choice, "1080") ? 6 : !strcmp(choice, "1440") ? 7 :
                   !strcmp(choice, "native") || !strcmp(choice, "native150") ||
                   !strcmp(choice, "native200") ? 8 : 0;
      value.supersample = !strcmp(choice, "native150") ? 150 : !strcmp(choice, "native200") ? 200 : 0;
    } else if (!strcmp(field, "upscale")) {
      value.upscale = !strcmp(choice, "fsr") ? 1 : !strcmp(choice, "sgsr") ? 2 : 0;
    } else if (!strcmp(field, "idle")) value.idle = on;
    else if (!strcmp(field, "heat")) value.heat = on;
    else if (on || off) {
      int flag = !strcmp(field, "shadows") ? 1 : !strcmp(field, "reflections") ? 2 :
                 !strcmp(field, "bloom") ? 4 : 0;
      if (off) value.effects_off |= flag;
      else value.effects_off &= ~flag;
    }
  }
  if (value.supersample) value.upscale = 0;
  return value;
}
#endif
