#include <assert.h>
#include "../../source/game/nier_bunker_settings.h"

static NierDisplay parse(const char *s) {
  FILE *file = tmpfile();
  assert(file && fputs(s, file) >= 0);
  rewind(file);
  NierDisplay result = nier_read_display(file, 1);
  fclose(file);
  return result;
}

int main(void) {
  NierDisplay d = nier_read_display(NULL, 1);
  assert(d.fps == 60 && !d.effects_off && !d.idle && !d.heat);
  d = parse("fps=60\nresolution=default\nshadows=on\nreflections=on\nbloom=on\n");
  assert(d.fps == 60 && d.size == 0 && !d.effects_off);
  d = parse("fps = 30\nresolution=1080\nshadows=off\nreflections=off\nbloom=off\nshadows=on\n");
  assert(!d.fps && d.size == 6 && d.effects_off == 6);
  d = parse("fps=max\nresolution=native150\nupscale=fsr\nbloom=bad\nidle=on\nheat=on\n");
  assert(d.fps == 60 && d.size == 8 && d.supersample == 150 && !d.upscale && d.idle && d.heat);
  d = parse("fps=invalid\nresolution=540\nupscale=sgsr\n");
  assert(d.fps == 60 && d.size == 3 && d.upscale == 2 && !d.effects_off);
  return 0;
}
