/* Pure AArch64 math shared by the Unity 2019 stream hook and its differential test.
 * The bridge saves x0..29, q0..5 and exposes the current frame in that order. */
#pragma once
#include <arm_neon.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct {
  uintptr_t r[30];
  float32x4_t q[6];
  uint8_t frame[0x1c0];
} StreamState;
_Static_assert(__builtin_offsetof(StreamState, frame) == 336, "stack offset");

static inline uint32_t mesh_u32(const void *p, size_t off) {
  uint32_t a;
  memcpy(&a, (const uint8_t *)p + off, sizeof a);
  return a;
}

#pragma GCC push_options
#pragma GCC optimize("fp-contract=off")
static inline float32x4_t transform(const float32x4_t *m, float32x4_t v) {
  return vaddq_f32(vmulq_laneq_f32(m[0], v, 0),
                   vaddq_f32(vmulq_laneq_f32(m[1], v, 1), vmulq_laneq_f32(m[2], v, 2)));
}
static inline float32x4_t unit_vector(float32x4_t v, float32x4_t cutoff) {
  float32x4_t t = vsetq_lane_f32(0.f, vmulq_f32(v, v), 3);
  float32x2_t xy = vpadd_f32(vget_low_f32(t), vget_high_f32(t));
  xy = vpadd_f32(xy, xy);
  float32x4_t length = vcombine_f32(xy, xy);
  float32x4_t r = vrsqrteq_f32(length);
  r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(length, r), r));
  r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(length, r), r));
  return vreinterpretq_f32_u32(
      vandq_u32(vcgtq_f32(length, cutoff), vreinterpretq_u32_f32(vmulq_f32(v, r))));
}

/* The three components of each transformed normal share a length. Compute
 * four lengths at once, keeping the original (x*x + y*y) + (z*z + 0)
 * reduction and both reciprocal-square-root refinements for every vertex. */
static inline __attribute__((always_inline))
void normalize_four(float32x4_t v[4], float32x4_t cutoff) {
  float32x4_t sq[4];
#pragma GCC unroll 4
  for (unsigned i = 0; i < 4; i++)
    sq[i] = vsetq_lane_f32(0.f, vmulq_f32(v[i], v[i]), 3);
  float32x4_t length = vpaddq_f32(vpaddq_f32(sq[0], sq[1]), vpaddq_f32(sq[2], sq[3]));
  float32x4_t r = vrsqrteq_f32(length);
  r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(length, r), r));
  r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(length, r), r));
#pragma GCC unroll 4
  for (unsigned i = 0; i < 4; i++) {
    float32x4_t n = vmulq_n_f32(v[i], r[i]);
    uint32x4_t keep = vcgtq_f32(vdupq_n_f32(length[i]), cutoff);
    v[i] = vreinterpretq_f32_u32(vandq_u32(keep, vreinterpretq_u32_f32(n)));
  }
}

static inline uint32_t modulate(uint32_t col, uint8x8_t tint) {
  uint8x8_t c = vreinterpret_u8_u32(vdup_n_u32(col));
  uint16x8_t sum = vmlal_u8(vmovl_u8(tint), c, tint);
  return vget_lane_u32(vreinterpret_u32_u8(vshrn_n_u16(sum, 8)), 0);
}

static inline __attribute__((always_inline))
void write_vertex(const uint8_t *src, uint8_t *dst, size_t stride, float32x4_t n,
                  const float32x4_t m[3], float32x4_t translation, uint32_t constant,
                  uint8x8_t tint, uint8x16_t a, uint8x16_t b) {
  float32x4_t pos = vld1q_f32((const float *)src);
  uint32_t rgba = stride == 52 ? modulate(mesh_u32(src, 40), tint) : constant;
  uint8x8_t uv = vld1_u8(src + stride - 8);
  float32x4_t p = vaddq_f32(translation, transform(m, pos));
  vst1q_u8(dst, vreinterpretq_u8_f32(p));
  vst1q_u8(dst + 12, vreinterpretq_u8_f32(n));
  memcpy(dst + 24, &rgba, 4);
  vst1q_u8(dst + 28, vcombine_u8(uv, uv));
  vst1q_u8(dst + 44, a);
  vst1q_u8(dst + 60, b);
}

static inline void render_stream(const StreamState *s, uint8_t *restrict dst, uint32_t vertices,
                                 size_t stride, uint8_t *scratch) {
  const uint8_t *src = (const uint8_t *)s->r[22];
  const float *matrix = (const float *)s->r[19];
  float32x4_t m[3] = {vld1q_f32(matrix), vld1q_f32(matrix + 4), vld1q_f32(matrix + 8)};
  float32x4_t translation = vld1q_f32(matrix + 12);
  uint32_t color = s->r[10] | s->r[11] << 8 | s->r[12] | s->r[17] << 8;
  uint8x8_t tint = vreinterpret_u8_u32(vdup_n_u32(color));
  uint32_t constant = stride == 48 ? modulate(mesh_u32((const void *)s->r[25], 0), tint) : 0;
  uint8x16_t a = vld1q_u8(scratch + 16), b = vld1q_u8(scratch + 32);
  while (vertices >= 4) {
    float32x4_t normals[4];
#pragma GCC unroll 4
    for (unsigned i = 0; i < 4; i++)
      normals[i] = transform(s->q, vld1q_f32((const float *)(src + i * stride + 12)));
    normalize_four(normals, s->q[4]);
#pragma GCC unroll 4
    for (unsigned i = 0; i < 4; i++)
      write_vertex(src + i * stride, dst + i * 76, stride, normals[i], m, translation, constant, tint, a, b);
    vertices -= 4;
    src += stride * 4;
    dst += 76 * 4;
  }
  for (uint32_t i = 0; i < vertices; i++, src += stride, dst += 76) {
    float32x4_t norm = vld1q_f32((const float *)(src + 12));
    float32x4_t n = unit_vector(transform(s->q, norm), s->q[4]);
    write_vertex(src, dst, stride, n, m, translation, constant, tint, a, b);
  }
}
#pragma GCC pop_options
