/* hevc_unit.c - ihu/hevc as a program of its own for the unit's processor, without an operating system, for tests/test_hevc.py: it runs in
 * an emulator, which counts the instructions of each picture. Its entry gives a table of the functions; memory comes from LocalAlloc. */
#include <stddef.h>
#include <stdint.h>
#include "hevc.h"

void *LocalAlloc(unsigned flags, unsigned n);                 /* through the thunk of the import library */
void *LocalFree(void *p);
void *ihu_alloc(size_t n) { return LocalAlloc(0x40, (unsigned)n); }
void ihu_free(void *p) { if (p) LocalFree(p); }

/* the C library that FFmpeg's decoder calls; words at a time where both sides allow it */
void *memcpy(void *d, const void *s, size_t n)
{
  uint8_t *p = d; const uint8_t *q = s;
  if (!(((uintptr_t)p | (uintptr_t)q) & 3)) { for (; n >= 16; n -= 16, p += 16, q += 16) { uint32_t a = ((const uint32_t *)q)[0], b = ((const uint32_t *)q)[1], c = ((const uint32_t *)q)[2], e = ((const uint32_t *)q)[3]; ((uint32_t *)p)[0] = a; ((uint32_t *)p)[1] = b; ((uint32_t *)p)[2] = c; ((uint32_t *)p)[3] = e; } }
  while (n--) *p++ = *q++;
  return d;
}
void *memmove(void *d, const void *s, size_t n)
{
  uint8_t *p = d; const uint8_t *q = s;
  if (p <= q || p >= q + n) return memcpy(d, s, n);
  while (n--) p[n] = q[n];
  return d;
}
void *memset(void *d, int c, size_t n)
{
  uint8_t *p = d;
  if (!((uintptr_t)p & 3)) { uint32_t w = (uint8_t)c * 0x01010101u; for (; n >= 4; n -= 4, p += 4) *(uint32_t *)p = w; }
  while (n--) *p++ = (uint8_t)c;
  return d;
}
int memcmp(const void *a, const void *b, size_t n) { const uint8_t *p = a, *q = b; for (; n; n--, p++, q++) if (*p != *q) return *p - *q; return 0; }
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }

static int push(const unsigned char *p, int n, int *o)
{
  hevc_picture pic;
  int r = hevc_decode(p, n, &pic);
  if (r == 1) { o[0] = (int)(uintptr_t)pic.y; o[1] = (int)(uintptr_t)pic.u; o[2] = (int)(uintptr_t)pic.v; o[3] = pic.y_row; o[4] = pic.uv_row; o[5] = pic.w; o[6] = pic.h; }
  return r;
}
static const void *table[] = { (const void *)hevc_open, (const void *)push, (const void *)hevc_close, &hevc_most, &hevc_used };
const void *hevc_entry(void) { return table; }
