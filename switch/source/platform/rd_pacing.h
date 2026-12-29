/* Frame pacing is selected once at boot, before the rendering thread starts. */
#ifndef RD_PACING_H
#define RD_PACING_H
#include "rd_platform.h"

typedef enum {
  RD_PACE_NATIVE,     /* Keep the loader's guard and the game's own clock. */
  RD_PACE_45,         /* Present every 22.22 ms on the emulator. */
  RD_PACE_60,         /* The emulator's EGL thread schedules presentations. */
  RD_PACE_UNLIMITED   /* Keep the driver's queue and fences, without a software wait. */
} rd_pacing;
extern rd_pacing nx_present_clock;
extern uint64_t nx_pace_present;

static inline uint64_t rd_present_period(rd_pacing mode) {
  if (mode == RD_PACE_45) return RD_NS_PER_S / 45;
  return mode == RD_PACE_60 ? RD_FRAME_NS : 0;
}

static inline uint32_t rd_swap_interval(rd_pacing mode, uint32_t requested) {
  return mode == RD_PACE_UNLIMITED ? 0 : requested;
}

/* A successful swap hands pacing to the renderer. Retain the loader's guard
 * during boot, when the surface is lost and while the renderer is idle. */
static inline int rd_present_active(rd_pacing mode, uint64_t now, uint64_t stamp) {
  return mode != RD_PACE_NATIVE && stamp && (stamp >= now || now - stamp < 3 * RD_FRAME_NS);
}
#endif
