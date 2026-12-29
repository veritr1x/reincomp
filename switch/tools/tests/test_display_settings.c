#include <assert.h>
#include "../../source/platform/rd_pacing.h"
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
  assert(d.fps == 60 && !d.effects_off);
  d = parse("fps=60\nresolution=default\nshadows=on\nreflections=on\nbloom=on\n");
  assert(d.fps == 60 && d.size == 0 && !d.effects_off);
  d = parse("fps = 30\nresolution=1080\nshadows=off\nreflections=off\nbloom=off\nshadows=on\n");
  assert(!d.fps && d.size == 6 && d.effects_off == 6);
  assert(parse("fps=45\n").fps == 45);
  d = parse("fps=60\nresolution=640\nframe_stats=bottom_left\n");
  assert(d.fps == 60 && d.size == 4 && !d.effects_off);
  d = parse("fps=1000\nresolution=1080\nshadows=on\nreflections=on\nbloom=on\n");
  assert(d.fps == NIER_FPS_UNLIMITED && d.fps == 1000 && d.size == 6 && !d.effects_off);
  assert(parse("fps=1000\nfps=30\n").fps == 0);
  assert(parse("fps=1000\nfps=60\n").fps == 60);
  assert(parse("fps=1000oops\n").fps == 60);
  assert(!nier_read_display(NULL, 0).fps);
  const uint64_t recent = 10 * RD_FRAME_NS;
  assert(!rd_present_active(RD_PACE_NATIVE, recent, recent));
  assert(!rd_present_active(RD_PACE_UNLIMITED, recent, 0));
  assert(rd_present_active(RD_PACE_UNLIMITED, recent, recent - RD_FRAME_NS));
  assert(rd_present_active(RD_PACE_UNLIMITED, recent, recent + 1));
  assert(!rd_present_active(RD_PACE_UNLIMITED, recent, recent - 3 * RD_FRAME_NS));
  assert(rd_present_active(RD_PACE_60, recent, recent));
  assert(rd_present_period(RD_PACE_45) == 22222222);
  assert(rd_present_period(RD_PACE_60) == RD_FRAME_NS);
  assert(!rd_present_period(RD_PACE_NATIVE) && !rd_present_period(RD_PACE_UNLIMITED));
  assert(rd_swap_interval(RD_PACE_UNLIMITED, 1) == 0);
  assert(rd_swap_interval(RD_PACE_UNLIMITED, 2) == 0);
  assert(rd_swap_interval(RD_PACE_60, 1) == 1);
  assert(rd_swap_interval(RD_PACE_NATIVE, 2) == 2);
  assert(rd_swap_interval(RD_PACE_NATIVE, 0) == 0);
  /* Stale mobile options must not select an oversized or unscaled buffer. */
  d = parse("fps=max\nresolution=native150\nupscale=fsr\nbloom=bad\nidle=on\nheat=on\n");
  assert(d.fps == 60 && !d.size && !d.effects_off);
  d = parse("fps=invalid\nresolution=540\nupscale=sgsr\n");
  assert(d.fps == 60 && d.size == 3 && !d.effects_off);
  return 0;
}
