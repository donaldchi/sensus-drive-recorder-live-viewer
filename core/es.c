#include "es.h"
#include "pl.h"
#include "http.h"
#include "video.h"

#define AU_MOST (6u << 20)
int es_w, es_h;
u32 es_given;
int (*es_before)(void);
int (*es_keep)(const u8 *au, u32 n);
static int kind, need_key, slices, has_key, too_large;
static u8 *au; static u32 au_n, au_room;
static u8 sps[256], pps[256], now_sps[256], now_pps[256];
static u32 sps_n, pps_n, now_sps_n, now_pps_n;

/* ---- the size, out of the stream's settings ---- */
typedef struct { const u8 *p; u32 n, at; int zeros; u32 left; u8 cur; } bits;
static u32 bit(bits *b)
{
  if (!b->left) {
    if (b->at < b->n && b->zeros >= 2 && b->p[b->at] == 3) { b->at++; b->zeros = 0; }      /* put in so that no start code comes about */
    b->cur = b->at < b->n ? b->p[b->at] : 0;
    b->at++; b->left = 8;
    b->zeros = b->cur ? 0 : b->zeros + 1;
  }
  return b->cur >> --b->left & 1;
}
static u32 some(bits *b, int n) { u32 v = 0; while (n--) v = v << 1 | bit(b); return v; }
static u32 ue(bits *b) { int z = 0; while (!bit(b) && z < 31) z++; return (1u << z) - 1 + some(b, z); }
static int se(bits *b) { u32 v = ue(b); return v & 1 ? (int)(v / 2 + 1) : -(int)(v / 2); }

int es_size(const u8 *p, u32 n, int *w, int *h, int *x, int *y, int *cw, int *ch)
{
  bits b = { p + 1, n - 1, 0, 0, 0, 0 };
  if (n < 5) return 0;
  u32 profile = some(&b, 8), chroma = 1;
  some(&b, 16);
  ue(&b);
  if (profile == 100 || profile == 110 || profile == 122 || profile == 244 || profile == 44 || profile == 83 || profile == 86 || profile == 118 || profile == 128) {
    chroma = ue(&b);
    if (chroma == 3) bit(&b);
    ue(&b); ue(&b); bit(&b);
    if (bit(&b)) for (int i = 0; i < (chroma == 3 ? 12 : 8); i++) if (bit(&b)) {
      int last = 8, next = 8;
      for (int k = 0; k < (i < 6 ? 16 : 64); k++) { if (next) next = (last + se(&b)) & 255; if (next) last = next; }
    }
  }
  ue(&b);
  u32 order = ue(&b);
  if (order == 0) ue(&b);
  else if (order == 1) { bit(&b); se(&b); se(&b); u32 k = ue(&b); while (k-- && b.at < b.n) se(&b); }
  ue(&b); bit(&b);
  u32 mw = ue(&b) + 1, mh = ue(&b) + 1, frames = bit(&b), l = 0, r = 0, t = 0, u = 0;
  if (!frames) bit(&b);
  bit(&b);
  if (bit(&b)) { l = ue(&b); r = ue(&b); t = ue(&b); u = ue(&b); }
  if (b.at > b.n || chroma != 1 || mw > 512 || mh > 512) return 0;
  u32 step = 2 * (2 - frames);
  *w = (int)(mw * 16); *h = (int)(mh * 16 * (2 - frames));
  if ((l + r) * 2 >= (u32)*w || (t + u) * step >= (u32)*h) return 0;
  *x = (int)(l * 2); *y = (int)(t * step);
  *cw = *w - (int)(l + r) * 2; *ch = *h - (int)((t + u) * step);
  return 1;
}

/* ---- pictures ---- */
void es_reset(int k) { kind = k; es_w = es_h = 0; es_given = 0; sps_n = pps_n = now_sps_n = now_pps_n = 0; too_large = 0; es_jump(); }
void es_jump(void) { au_n = 0; slices = has_key = 0; need_key = 1; }
int es_waiting(void) { return slices; }

static int settings(void)                              /* the decoder is told, if they are new. 0: there are none yet */
{
  static const u8 code[4] = { 0, 0, 0, 1 };
  u8 both[sizeof sps + sizeof pps + 8];
  int w, h, x, y, cw, ch;
  if (!sps_n || !pps_n) return 0;
  if (sps_n == now_sps_n && pps_n == now_pps_n && !memcmp(sps, now_sps, sps_n) && !memcmp(pps, now_pps, pps_n)) return 1;
  if (sps_n != now_sps_n || memcmp(sps, now_sps, sps_n)) {
    if (!es_size(sps, sps_n, &w, &h, &x, &y, &cw, &ch)) { LOGE("[es] settings of the stream that cannot be read, %u bytes", sps_n); return 0; }
    LOG("[es] pictures of %dx%d, shown %dx%d", w, h, cw, ch);
    video_start(w, h, x, y, cw & ~3, ch & ~3);
    es_w = cw; es_h = ch;
  }
  memcpy(now_sps, sps, now_sps_n = sps_n); memcpy(now_pps, pps, now_pps_n = pps_n);
  memcpy(both, code, 4); memcpy(both + 4, sps, sps_n);
  memcpy(both + 4 + sps_n, code, 4); memcpy(both + 8 + sps_n, pps, pps_n);
  while (kind == ES_FILE && !video_room() && !(net_stop && net_stop())) pl_sleep(5);
  video_push(both, sps_n + pps_n + 8, pl_ticks(), 1);
  return 1;
}

void es_end(void)
{
  int key = has_key, any = slices;
  u32 n = au_n;
  au_n = 0; slices = has_key = 0;
  if (!any || too_large) { too_large = 0; if (any) need_key = 1; return; }
  if (need_key && !key) return;
  if (es_before && !es_before()) return;
  if (key && !settings()) return;
  if (es_keep) {                                       /* a store (pace.c) takes it, and gives it to the decoder when it is due */
    need_key = 0;
    while (!es_keep(au, n)) { if (net_stop && net_stop()) return; pl_sleep(5); }
    return;
  }
  if (kind == ES_LIVE && video_room() < 2) { if (!need_key) LOGD("[es] the decoder is behind: on to the next whole picture"); need_key = 1; return; }
  while (kind == ES_FILE && video_room() < 18) { if (net_stop && net_stop()) return; pl_sleep(3); }      /* a few are enough, and a jump is quick then */
  need_key = 0;
  video_push(au, n, pl_ticks(), 0);
  es_given++;
}

void es_unit(const u8 *p, u32 n)
{
  while (n && !p[n - 1]) n--;                          /* zeros behind it belong to the next start code */
  if (n < 2) return;
  int type = p[0] & 31;
  if (type > 5) for (u32 i = 1; i + 2 < n; i++) if (!p[i] && !p[i + 1] && p[i + 2] == 1) {      /* some cameras send the settings and the whole picture after them as one unit */
    es_unit(p, i); es_annex_b(p + i, n - i);
    return;
  }
  if (type == 7 || type == 8) {
    if (slices) es_end();
    if (n > sizeof sps) { LOGE("[es] settings of %u bytes", n); return; }
    if (type == 7) memcpy(sps, p, sps_n = n); else memcpy(pps, p, pps_n = n);
    return;
  }
  if (type != 1 && type != 5) { if (type == 9 && slices) es_end(); return; }
  if (slices && p[1] & 0x80) es_end();                 /* its first block is the picture's first: another picture */
  if (au_n + n + 4 > AU_MOST) { too_large = 1; slices = 1; return; }
  if (au_n + n + 4 > au_room) {
    u32 more = (au_n + n + 4) * 2 + 65536;
    u8 *q = pl_alloc(more);
    if (!q) { too_large = 1; slices = 1; return; }
    if (au_n) memcpy(q, au, au_n);
    if (au) pl_free(au);
    au = q; au_room = more;
  }
  au[au_n] = au[au_n + 1] = au[au_n + 2] = 0; au[au_n + 3] = 1;
  memcpy(au + au_n + 4, p, n);
  au_n += n + 4;
  slices++;
  if (type == 5) has_key = 1;
}

void es_annex_b(const u8 *p, u32 n)
{
  u32 begin = 0;
  int any = 0;
  for (u32 i = 0; i + 2 < n; i++) {
    if (p[i + 2] > 1) { i += 2; continue; }
    if (p[i] || p[i + 1] || p[i + 2] != 1) continue;
    if (any) es_unit(p + begin, i - begin);
    any = 1; begin = i + 3; i += 2;
  }
  if (any) es_unit(p + begin, n - begin);
}
