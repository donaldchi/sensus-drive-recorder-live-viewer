/* live.c - see live.h */
#include "live.h"
#include "es.h"
#include "pl.h"
#include "video.h"
#include "hevc.h"

volatile u32 live_pictures;
static u8 *au; static u32 au_n, au_room;
static int open_, started, failed;
static struct { u32 n, ms, most, bad; } took;

int live_start(void)
{
  live_stop();
  au_n = 0; started = failed = 0; live_pictures = 0; memset(&took, 0, sizeof took);
  open_ = hevc_open();
  if (!open_) LOGE("[live] the H.265 decoder cannot be opened");
  return open_;
}

void live_nal(const u8 *p, u32 n)
{
  if (!open_ || n < 2) return;
  if (au_n + n + 4 + HEVC_PADDING > au_room) {
    u32 room = (au_n + n + 4 + HEVC_PADDING) * 2 + 65536;
    if (room > (4u << 20)) { au_n = 0; return; }       /* nothing of the DR2 is that large: a broken stream */
    u8 *q = pl_alloc(room);
    if (!q) { au_n = 0; return; }
    if (au_n) memcpy(q, au, au_n);
    if (au) pl_free(au);
    au = q; au_room = room;
  }
  au[au_n] = au[au_n + 1] = au[au_n + 2] = 0; au[au_n + 3] = 1;
  memcpy(au + au_n + 4, p, n);
  au_n += n + 4;
}

void live_end(void)
{
  hevc_picture pic;
  if (!open_ || !au_n) return;
  memset(au + au_n, 0, HEVC_PADDING);
  u32 t = pl_ticks();
  int r = hevc_decode(au, (int)au_n, &pic);
  t = pl_ticks() - t;
  au_n = 0;
  if (r < 0) { if (took.bad++ < 3) LOG("[live] an access unit could not be decoded: %d", r); return; }
  if (r != 1) return;
  if (!started) { started = 1; video_soft_start(pic.w, pic.h); LOG("[live] pictures of %dx%d, decoded on the processor", pic.w, pic.h); }
  video_soft(pic.y, pic.u, pic.v, pic.y_row, pic.uv_row, pic.w, pic.h);
  live_pictures++; es_given++;
  took.n++; took.ms += t; if (t > took.most) took.most = t;
  if (took.n == 150) {
    LOG("[live] decoding takes %u ms on average, %u at most; %u broken; memory %u kB at most", took.ms / took.n, took.most, took.bad, hevc_most / 1024);
    memset(&took, 0, sizeof took);
  }
}

void live_stop(void)
{
  if (open_) { hevc_close(); video_soft_stop(); }
  open_ = 0; au_n = 0;
  if (au) { pl_free(au); au = 0; au_room = 0; }
}
