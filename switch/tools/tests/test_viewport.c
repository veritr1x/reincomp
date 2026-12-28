#include <assert.h>
#include "../../source/platform/rd_overlay.c"

static void expect_crop(int width, int height) {
  const rd_viewport crop = rd_overlay_viewport(1280, 720);
  assert(crop.width == width && crop.height == height);
}

int main(void) {
  expect_crop(1280, 720);
  rd_overlay_set_viewport(960, 540);
  expect_crop(960, 540);
  rd_overlay_set_viewport(0, 720);
  rd_overlay_set_viewport(1280, 65536);
  expect_crop(960, 540);
  rd_overlay_set_viewport(1137, 640);
  expect_crop(1137, 640);
  rd_overlay_set_viewport(1920, 1080);
  expect_crop(1920, 1080);
  rd_overlay_set_viewport(1280, 720);
  expect_crop(1280, 720);
  return 0;
}
