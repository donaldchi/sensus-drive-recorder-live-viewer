/* convert.c - rows of a picture to half their width, with the processor's vector unit. Compiled with -mfpu=neon, this file alone. */
#include <arm_neon.h>
#include "internal.h"

/* n: bytes that come out, a multiple of 8. to may be from: it is always behind */
void row_half(u8 *to, const u8 *from, u32 n)
{
  for (; n >= 8; n -= 8, to += 8, from += 16) vst1_u8(to, vrshrn_n_u16(vpaddlq_u8(vld1q_u8(from)), 1));
}
void pairs_half(u8 *to, const u8 *from, u32 n)         /* u and v in turn */
{
  for (; n >= 8; n -= 8, to += 8, from += 16) {
    uint8x8x2_t c = vld2_u8(from);
    uint8x8_t u = vrshrn_n_u16(vcombine_u16(vpaddl_u8(c.val[0]), vdup_n_u16(0)), 1), v = vrshrn_n_u16(vcombine_u16(vpaddl_u8(c.val[1]), vdup_n_u16(0)), 1);
    vst1_u8(to, vzip_u8(u, v).val[0]);
  }
}
