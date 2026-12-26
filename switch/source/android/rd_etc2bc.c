/* rd_etc2bc.c -- see rd_etc2bc.h. The only file that compiles the vendored codecs.
 * MIT (see LICENSE). */
#include <stddef.h>
#include <string.h>   /* stb_dxt: memcpy, memset */
#include "rd_etc2bc.h"

#define ETCDEC_STATIC
#define ETCDEC_IMPLEMENTATION
#define STB_DXT_STATIC
#define STB_DXT_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wmissing-prototypes"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "third_party/etcdec.h"
#include "third_party/stb_dxt.h"
#pragma GCC diagnostic pop

/* GL format codes (GLES 3.0, OES_compressed_ETC1_RGB8_texture, EXT_texture_compression_s3tc,
 * EXT_texture_compression_s3tc_srgb). */
#define ETC1_RGB8            0x8D64u
#define ETC2_RGB8            0x9274u
#define ETC2_SRGB8           0x9275u
#define ETC2_RGBA8_EAC       0x9278u
#define ETC2_SRGB8_ALPHA8    0x9279u
#define DXT1_RGB             0x83F0u
#define DXT5_RGBA            0x83F3u
#define DXT1_SRGB            0x8C4Cu
#define DXT5_SRGB_ALPHA      0x8C4Fu

uint32_t rd_etc2bc_target(uint32_t fmt) {
  switch (fmt) {
    case ETC1_RGB8: case ETC2_RGB8: return DXT1_RGB;
    case ETC2_SRGB8:                return DXT1_SRGB;
    case ETC2_RGBA8_EAC:            return DXT5_RGBA;
    case ETC2_SRGB8_ALPHA8:         return DXT5_SRGB_ALPHA;
    default:                        return 0;
  }
}

/* 1 for the formats with an EAC alpha half (-> DXT5). */
static int has_alpha(uint32_t fmt) {
  return fmt == ETC2_RGBA8_EAC || fmt == ETC2_SRGB8_ALPHA8;
}

int rd_etc2bc_block_bytes(uint32_t fmt) {
  if (!rd_etc2bc_target(fmt)) return 0;
  return has_alpha(fmt) ? 16 : 8;
}

void rd_etc2bc_blocks(int w, int h, int *blocks_w, int *blocks_h) {
  *blocks_w = w > 0 ? (w + 3) / 4 : 0;
  *blocks_h = h > 0 ? (h + 3) / 4 : 0;
}

void rd_etc2bc_rows(uint32_t fmt, const uint8_t *src, uint8_t *dst, int blocks_w, int row0,
                    int row1) {
  const int alpha = has_alpha(fmt);
  const size_t bb = alpha ? 16 : 8;
  unsigned char rgba[4 * 4 * 4];
  for (int row = row0; row < row1; row++) {
    const size_t first = (size_t)row * (size_t)blocks_w * bb;
    for (int x = 0; x < blocks_w; x++) {
      const size_t off = first + (size_t)x * bb;
      if (alpha) etcdec_eac_rgba(src + off, rgba, 4 * 4);
      else       etcdec_etc_rgb(src + off, rgba, 4 * 4);
      stb_compress_dxt_block(dst + off, rgba, alpha, STB_DXT_NORMAL);
    }
  }
}

int rd_etc2bc_astc_block(uint32_t fmt, int *block_w, int *block_h) {
  static const unsigned char dims[14][2] = { {4,4}, {5,4}, {5,5}, {6,5}, {6,6}, {8,5}, {8,6},
    {8,8}, {10,5}, {10,6}, {10,8}, {10,10}, {12,10}, {12,12} };
  uint32_t i;
  if (fmt >= 0x93B0u && fmt <= 0x93BDu) i = fmt - 0x93B0u;        /* RGBA */
  else if (fmt >= 0x93D0u && fmt <= 0x93DDu) i = fmt - 0x93D0u;   /* SRGB8_ALPHA8 */
  else return 0;
  *block_w = dims[i][0];
  *block_h = dims[i][1];
  return 1;
}

uint32_t rd_etc2bc_astc_target(uint32_t fmt) {
  int w, h;
  if (!rd_etc2bc_astc_block(fmt, &w, &h)) return 0;
  return fmt >= 0x93D0u ? DXT5_SRGB_ALPHA : DXT5_RGBA;
}

void rd_etc2bc_rgba_rows(const uint8_t *rgba, int w, int h, uint8_t *dst, int row0, int row1) {
  const int blocks_w = (w + 3) / 4;
  unsigned char px[4 * 4 * 4];
  for (int row = row0; row < row1; row++) {
    for (int x = 0; x < blocks_w; x++) {
      for (int j = 0; j < 4; j++) {
        const int sy = row * 4 + j < h ? row * 4 + j : h - 1;
        for (int i = 0; i < 4; i++) {
          const int sx = x * 4 + i < w ? x * 4 + i : w - 1;
          memcpy(px + (j * 4 + i) * 4, rgba + ((size_t)sy * (size_t)w + (size_t)sx) * 4, 4);
        }
      }
      stb_compress_dxt_block(dst + ((size_t)row * (size_t)blocks_w + (size_t)x) * 16, px, 1,
                             STB_DXT_NORMAL);
    }
  }
}

void rd_etc2bc_split(int total, int parts, int i, int *lo, int *hi) {
  if (parts <= 0 || i < 0 || i >= parts || total <= 0) { *lo = *hi = 0; return; }
  *lo = (int)((long long)total * i / parts);
  *hi = (int)((long long)total * (i + 1) / parts);
}
