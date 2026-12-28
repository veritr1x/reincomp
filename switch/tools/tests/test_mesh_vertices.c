/* Run with an AArch64 GCC toolchain, or under qemu-aarch64 with a static build.
 * Compare the four-wide path against the previous loop, including padding, the
 * scalar remainder and the guard bytes on both sides of the output. */
#include "../../source/engine/rd_mesh_vertices.h"

#pragma GCC push_options
#pragma GCC optimize("fp-contract=off")
static __attribute__((noinline)) void reference(const StreamState *s, uint8_t *restrict dst, uint32_t vertices,
                                               size_t stride, uint8_t *scratch) {
  const uint8_t *src = (const uint8_t *)s->r[22];
  const float *matrix = (const float *)s->r[19];
  float32x4_t m[3] = {vld1q_f32(matrix), vld1q_f32(matrix + 4), vld1q_f32(matrix + 8)};
  float32x4_t translation = vld1q_f32(matrix + 12);
  uint32_t color = s->r[10] | s->r[11] << 8 | s->r[12] | s->r[17] << 8;
  uint8x8_t tint = vreinterpret_u8_u32(vdup_n_u32(color));
  uint32_t constant = stride == 48 ? modulate(mesh_u32((const void *)s->r[25], 0), tint) : 0;
  uint8x16_t a = vld1q_u8(scratch + 16), b = vld1q_u8(scratch + 32);
  for (uint32_t i = 0; i < vertices; i++, src += stride, dst += 76) {
    float32x4_t pos = vld1q_f32((const float *)src);
    float32x4_t norm = vld1q_f32((const float *)(src + 12));
    uint32_t rgba = stride == 52 ? modulate(mesh_u32(src, 40), tint) : constant;
    uint8x8_t uv = vld1_u8(src + stride - 8);
    float32x4_t p = vaddq_f32(translation, transform(m, pos));
    float32x4_t n = unit_vector(transform(s->q, norm), s->q[4]);
    vst1q_u8(dst, vreinterpretq_u8_f32(p));
    vst1q_u8(dst + 12, vreinterpretq_u8_f32(n));
    memcpy(dst + 24, &rgba, 4);
    vst1q_u8(dst + 28, vcombine_u8(uv, uv));
    vst1q_u8(dst + 44, a);
    vst1q_u8(dst + 60, b);
  }
}
#pragma GCC pop_options

static uint32_t seed = 76847;
static uint32_t roll(void) {
  seed = seed * 1664525u + 1013904223u;
  return seed;
}
static float noise(void) {
  return ((int)(roll() % 200001) - 100000) / 9238.f;
}

enum { LIMIT = 520 };
_Alignas(16) static uint8_t src[LIMIT * 52 + 32], actual[LIMIT * 76 + 32], expected[LIMIT * 76 + 32];
static StreamState state;
static float matrix[16];
static uint8_t scratch[48];

int main(void) {
  for (int it = 0; it < 4500; it++) {
    int n = it < 2 * LIMIT ? it / 2 : (int)(roll() % LIMIT);
    int stride = it % 2 ? 48 : 52;
    int offset = 4 * (it / 2 % 4) + 4;
    uint32_t color = roll();
    state.r[10] = roll() & 0xff;
    state.r[11] = roll() & 0xff;
    state.r[12] = roll() & 0xff0000;
    state.r[17] = roll() & 0xff0000;
    state.r[19] = (uintptr_t)matrix;
    state.r[22] = (uintptr_t)(src + offset);
    state.r[25] = stride == 48 ? (uintptr_t)&color : state.r[22] + 40;
    for (int j = 0; j < 48; j++) scratch[j] = roll() >> 20;
    for (int j = 0; j < 16; j++) matrix[j] = noise();
    for (int j = 0; j < 6; j++) state.q[j] = (float32x4_t){noise(), noise(), noise(), noise()};
    /* A squared-length cutoff is nonnegative. This also keeps zero-length
     * normals masked, as they are in the renderer, including at zero cutoff. */
    state.q[4] = it % 3 ? vdupq_n_f32(1e-8f) : it % 2 ? vabsq_f32(state.q[4]) : vdupq_n_f32(0.f);
    for (int j = 0; j < n * stride / 4; j++) {
      float v = noise();
      int lane = j % (stride / 4);
      if (j % 53 == 0 || (lane >= 3 && lane < 6 && j / (stride / 4) % 11 == 0)) v = 0.f;
      if (it % 9 == 0 && j % 13 == 0) v = -0.f;
      if (it % 57 == 0 && j % 6 == 0) v = 1e25f;
      if (it % 67 == 0 && j % 7 == 0) v = 1e-32f;
      memcpy(src + offset + 4 * j, &v, 4);
    }
    for (int j = 0; j < n * 76 + 32; j++) actual[j] = expected[j] = 0x3d;
    reference(&state, expected + offset, n, stride, scratch);
    render_stream(&state, actual + offset, n, stride, scratch);
    for (int j = 0; j < n * 76 + 32; j++)
      if (actual[j] != expected[j]) return 1 + j % 76;
  }
  return 0;
}
