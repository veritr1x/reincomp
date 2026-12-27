/* Material property lookup during render submission on this Unity build.
 * The two hot calls search the same ranges many times per draw. Compare
 * sixteen keys at a time and resolve a matching group in original order.
 * Unknown builds, call sites and encoded property IDs use Unity's search. */
#include <arm_neon.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <zlib.h>
#include "rd_a64.h"
#include "rd_modimage.h"
#include "util.h"
extern so_module unity_mod;

typedef struct {
  const uint8_t *data;
  uint32_t offset;
  uint32_t count;
  uint32_t source;
} Value;

typedef struct {
  int32_t ranges[12];
  const uint32_t *keys;
  uint64_t reserved38;
  uint64_t length;
  uint64_t reserved48;
  const uint32_t *entries;
  uint64_t reserved58[3];
  const uint8_t *bytes;
} Props;
typedef Value (*Lookup)(const Props *,const Props *,uint32_t);
static Lookup engine[2];
static const uint8_t *volatile *missing;
static const uint8_t *zero;

static inline __attribute__((always_inline)) int index_for(const Props *p, const int k, uint32_t id) {
  if(!p->length) return -1;
  int i=p->ranges[k], end=p->ranges[k+1];
  const uint32_t *q=p->keys;
  uint32x4_t test = vdupq_n_u32(id);
  for(;i+16<=end;i+=16) {
    uint32x4_t a=vceqq_u32(test,vld1q_u32(q+i)),b=vceqq_u32(test,vld1q_u32(q+i+4));
    uint32x4_t c=vceqq_u32(test,vld1q_u32(q+i+8)),d=vceqq_u32(test,vld1q_u32(q+i+12));
    uint64x2_t r=vreinterpretq_u64_u32(vorrq_u32(vorrq_u32(a,b),vorrq_u32(c,d)));
    if(vgetq_lane_u64(r,0)|vgetq_lane_u64(r,1))break;
  }
  for(;i<end;i++) if(q[i]==id)return i;
  return -1;
}
static inline __attribute__((always_inline)) Value query(const Props *a,const Props *b,uint32_t id,int kind) {
  if (id >> 30) return engine[kind](a,b,id);
  int i=index_for(a,kind+4,id);
  unsigned from=0;
  if(i<0){from=1;i=index_for(b,kind+4,id);}
  Value val;
  if (i<0) val=(Value){kind?*missing:zero,0xffffffff,1,4};
  else{
    const Props *p=from?b:a;
    uint32_t e=p->entries[i], base=e&0xfffff;
    val=(Value){p->bytes+base,base,(e>>20)&1023,from};
  }
  return val;
}
static Value query0(const Props *a,const Props *b,uint32_t id) {return query(a,b,id,0);}
static Value query1(const Props *a,const Props *b,uint32_t id) {return query(a,b,id,1);}

int rd_install_material_lookup(uintptr_t ub);
int rd_install_material_lookup(uintptr_t ub) {
  rd_image image;
  if (rd_image_from_module(&unity_mod,&image)||image.vaddr||image.nwords*4!=0x11e7c94 || unity_mod.load_size<=0x123db38) return 0;
  uint64_t dest[2]={0x35c9d0,0x35cbac},calls[2]={0x5f44f4,0x5f4608};
  uint32_t sig[2]={0xdea6a25f,0x524c384c};
  uint64_t pad=0x11e7cc0;
  uint32_t code[8],bl[2];
  missing=(const uint8_t **)(ub+0x123db30);
  zero=(const uint8_t *)(ub+0xecbdb0);
  for(int i=0;i<8;i++)if(((uint32_t *)(ub+pad))[i])return 0;
  for(int i=0;i<2;i++){
    engine[i]=(Lookup)(ub+dest[i]);
    if(crc32(0,(void*)engine[i],476)!=sig[i] || *(uint32_t*)(ub+calls[i])!=rd_a64_bl(calls[i],dest[i]))return 0;
    bl[i]=rd_a64_bl(calls[i],pad+i*16);
    rd_a64_abs_jump(code+i*4,(uintptr_t)(i?query1:query0));
    if(!bl[i])return 0;
  }
  if(so_patch_code((void *)(ub+pad),code,sizeof code))return 0;
  for(int i=0;i<2;i++) if(so_patch_code((void *)(ub+calls[i]),bl+i,4))return 0;
  return 1;
}
