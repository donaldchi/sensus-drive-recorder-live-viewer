/* live.c - see live.h. If the processor falls behind the camera, pictures are left out up to the next key picture (an IRAP: H.265's other
 * pictures need those before them), so that what is shown stays near the camera's present. */
#include "live.h"
#include "es.h"
#include "pl.h"
#include "rtsp.h"
#include "video.h"
#include "hevc.h"

#define BEHIND 800                                     /* ms behind the camera's own time: from there on, on to the next key picture */

volatile u32 live_pictures;
volatile int live_hide, live_kept;
volatile u32 live_show_at;
static u8 *au; static u32 au_n, au_room;
static int open_, started, key, skipping, timed;
static u32 base_tick, base_stamp;
static struct { u32 n, ms, most, bad, left_out, behind_most, gaps, gap_most, key_ms; } took;
static u32 last_shown, gaps_told;

int live_start(void)
{
  live_stop();
  au_n = 0; started = key = skipping = timed = 0; live_pictures = 0; memset(&took, 0, sizeof took); last_shown = 0; gaps_told = 0;
  open_ = hevc_open();
  if (!open_) LOGE("[live] the H.265 decoder cannot be opened");
  return open_;
}

void live_nal(const u8 *p, u32 n)
{
  if (!open_ || n < 2) return;
  int type = p[0] >> 1 & 63;
  if (type >= 16 && type <= 21) key = 1;               /* IRAP: a picture that needs none before it */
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

/* how far behind the camera this access unit is, in ms, by its RTP time (90 kHz) against this unit's clock */
static int behind(u32 now)
{
  u32 stamp = rtsp_stamp;
  if (!timed) { timed = 1; base_tick = now; base_stamp = stamp; return 0; }
  int late = (int)(now - base_tick) - (int)((stamp - base_stamp) / 90);
  if (late < -500 || late > 60000) { base_tick = now; base_stamp = stamp; return 0; }      /* the camera was late, or its times jumped */
  return late;
}

void live_end(void)
{
  hevc_picture pic;
  int was_key = key;
  key = 0;
  if (!open_ || !au_n) return;
  u32 now = pl_ticks();
  int late = behind(now);
  if ((u32)(late > 0 ? late : 0) > took.behind_most) took.behind_most = (u32)late;
  if (skipping && !was_key) { au_n = 0; took.left_out++; return; }
  if (skipping) { skipping = 0; base_tick = now; base_stamp = rtsp_stamp; LOG("[live] a key picture: on from here"); }
  else if (late > BEHIND && !was_key) {
    skipping = 1; au_n = 0; took.left_out++;
    LOG("[live] %d ms behind the camera: pictures are left out up to the next key picture", late);
    return;
  }
  memset(au + au_n, 0, HEVC_PADDING);
  u32 t = pl_ticks();
  int r = hevc_decode(au, (int)au_n, &pic);
  t = pl_ticks() - t;
  au_n = 0;
  if (r < 0) { if (took.bad++ < 3) LOG("[live] an access unit could not be decoded: %d", r); return; }
  if (r != 1) return;
  if (!started) { started = 1; video_soft_start(pic.w, pic.h); LOG("[live] pictures of %dx%d, decoded on the processor", pic.w, pic.h); }
  if (live_hide == 2) { video_soft_still(pic.y, pic.u, pic.v, pic.y_row, pic.uv_row, pic.w, pic.h); live_kept = 1; live_hide = 1; return; }
  if (live_hide == 1) {
    u32 now2 = pl_ticks();
    if (!live_show_at || (int)(now2 - live_show_at) < 0 || (!was_key && now2 - live_show_at < 3000)) return;
    live_hide = 0; last_shown = 0;
    LOG("[live] shown from here (%s)", was_key ? "a key picture" : "none came");
  }
  video_soft(pic.y, pic.u, pic.v, pic.y_row, pic.uv_row, pic.w, pic.h);
  live_pictures++; es_given++;
  u32 done = pl_ticks(), gap = last_shown ? done - last_shown : 0;
  last_shown = done;
  if (was_key && t > took.key_ms) took.key_ms = t;
  if (gap > 100) {                                     /* a stop that can be seen: what came before it */
    took.gaps++; if (gap > took.gap_most) took.gap_most = gap;
    if (gaps_told++ < 12) LOG("[live] a gap of %u ms before picture %u: decoding %u ms%s, %d ms behind", gap, live_pictures, t, was_key ? " (key)" : "", late);
  }
  took.n++; took.ms += t; if (t > took.most) took.most = t;
  if (took.n == 150) {
    LOG("[live] decoding takes %u ms on average, %u at most, key %u; %u left out, %u broken; at most %u ms behind; %u gaps, %u ms at most; memory %u kB at most",
        took.ms / took.n, took.most, took.key_ms, took.left_out, took.bad, took.behind_most, took.gaps, took.gap_most, hevc_most / 1024);
    memset(&took, 0, sizeof took);
  }
}

void live_stop(void)
{
  if (open_) { hevc_close(); video_soft_stop(); }
  open_ = 0; au_n = 0;
  if (au) { pl_free(au); au = 0; au_room = 0; }
}
