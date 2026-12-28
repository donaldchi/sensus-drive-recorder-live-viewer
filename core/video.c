/* video.c - the unit's own H.264 decoder (Renesas OpenMAX IL, libomxr_core.dll), used the way the unit's DecoderFilterH264.dll
 * uses it, and the pictures it makes. From CarPlay Core (core/video.c there), and SensusAuto before that.
 *
 *   es.c -> queue -> [decoder thread] -> OMX -> [picture thread]: copy, smaller if it is large -> one of four pictures -> the drawing thread
 *
 * Changed for this app: a picture that is much wider than the screen is taken over at a half or a quarter of its size, because the decoder's memory
 * is slow to read and a recording has four times the dots that can be shown.
 *
 * The parameter numbers and structures were read out of the unit's DLLs. Structures are arrays of 32-bit words here. */
#include "internal.h"

enum { STATE_LOADED = 1, STATE_IDLE = 2, STATE_RUN = 3, CMD_STATE = 0 };
enum { P_VIDEO_INIT = 0x01000004, P_PORT = 0x02000001, P_FORMAT = 0x06000001, P_STORE_UNIT = 0x7F005000 };
enum { FLAG_EOS = 1, FLAG_END_OF_FRAME = 0x10, NV12 = 0x15, TRY_LATER = (int)0x80001011 };

typedef struct {                                       /* OMX_BUFFERHEADERTYPE */
  u32 size, version; u8 *data; u32 room, filled, offset; void *app, *platform, *in_private, *out_private, *mark, *mark_data;
  u32 ticks, pad, time_lo, time_hi, flags, out_port, in_port;
} omx_buffer;
typedef char buffer_check[__builtin_offsetof(omx_buffer, flags) == 0x40 && __builtin_offsetof(omx_buffer, ticks) == 0x30 ? 1 : -1];
typedef struct omx {                                   /* OMX_COMPONENTTYPE */
  u32 size, version; void *component, *app; void *get_version;
  int (*command)(struct omx *, u32, u32, void *);
  int (*get)(struct omx *, u32, void *); int (*set)(struct omx *, u32, void *);
  void *get_config, *set_config, *extension; int (*state)(struct omx *, u32 *); void *tunnel, *use;
  int (*allocate)(struct omx *, omx_buffer **, u32, void *, u32); int (*release)(struct omx *, u32, omx_buffer *);
  int (*empty)(struct omx *, omx_buffer *); int (*fill)(struct omx *, omx_buffer *);
} omx;
typedef char omx_check[__builtin_offsetof(omx, command) == 0x14 && __builtin_offsetof(omx, allocate) == 0x38 && __builtin_offsetof(omx, empty) == 0x40 ? 1 : -1];

/* ---- what is asked for ---- */
static struct { int w, h, x, y, cw, ch; } want, now;       /* now: what the open decoder was opened for */
static volatile int asked, wanted;                     /* asked: counts video_start and video_stop; wanted: 1 after a start */
static lock lk;
static HANDLE work, room, state_event, filled_event;
volatile unsigned video_pictures;
void (*volatile video_came)(void);
volatile int video_failed;

/* ---- the queue from carplay.c ---- */
#define SLOTS 24
static struct { u8 *p; u32 n, cap, ts; int config; } slot[SLOTS];
static u32 slot_in, slot_out, slots_full;

/* ---- the pictures ---- */
static u8 *picture[4];
static u32 picture_room;
static u32 pic_ready[4];                               /* when each was copied out of the decoder */
static u32 pic_came[4];                                /* when each came from the phone */
static int pic_w, pic_h, newest = -1, showing = -1, looking = -1, is_fresh, picture_mode;

void video_push(const u8 *p, u32 n, u32 ts, int config)
{
  lock_in(&lk);
  if (slot_in - slot_out >= SLOTS || !wanted) {
    if (slots_full++ < 5) LOGE("[video] a picture is lost: %s", wanted ? "the decoder does not keep up" : "nothing is started");
    lock_out(&lk);
    return;
  }
  u32 i = slot_in % SLOTS;
  if (slot[i].cap < n) {
    u32 cap = (n + 65536) & ~65535u;
    if (slot[i].p) ihu_free(slot[i].p);
    slot[i].p = ihu_alloc(cap);
    slot[i].cap = slot[i].p ? cap : 0;
  }
  if (slot[i].cap >= n) { copy_fast(slot[i].p, p, n); slot[i].n = n; slot[i].ts = ts; slot[i].config = config; slot_in++; }
  else LOGE("[video] no memory for a picture of %u bytes", n);
  lock_out(&lk);
  SetEvent(work);
}

int video_rows(void) { return now.ch; }
int video_room(void) { return SLOTS - (int)(slot_in - slot_out); }

/* ---- the decoder ---- */
static struct {
  HANDLE dll; int (*init)(void), (*deinit)(void), (*get)(omx **, const char *, void *, void *), (*release)(omx *), (*log_mode)(u32);
} lib;
int omx_open;                                          /* decoders of both copies of this file: OMX_Deinit ends it for all of them */
static omx *dec;
static volatile u32 at_state;
static volatile int broken;                            /* errors since the last picture */
#define PORT_WORDS 24
static u32 port[2][PORT_WORDS];
static u32 first_port;
#define MOST 32
static omx_buffer *in_all[MOST], *out_all[MOST];
static omx_buffer *in_free[MOST], *out_full[64];
static volatile u32 in_put, in_got, out_put, out_got;
static u32 fed, fed_bytes, ready_told;

static int on_omx_event(omx *h, void *app, u32 event, u32 a, u32 b, void *p)
{
  (void)h; (void)app; (void)p;
  if (event == 0) { LOGD("[video] done: command %u, %u", a, b); if (a == CMD_STATE) { at_state = b; SetEvent(state_event); } }
  else if (event == 1) { LOGE("[video] the decoder reports error %x (%u)", a, b); if (a != 0x80001005u) broken++; }
  else if (event == 3) LOG("[video] the decoder has new settings for port %u (%x)", a, b);
  else LOGD("[video] decoder event %u: %x %x", event, a, b);
  return 0;
}
static int on_emptied(omx *h, void *app, omx_buffer *b) { (void)h; (void)app; lock_in(&lk); in_free[in_put++ % MOST] = b; lock_out(&lk); SetEvent(room); return 0; }
static int on_filled(omx *h, void *app, omx_buffer *b) { (void)h; (void)app; lock_in(&lk); out_full[out_put++ % 64] = b; lock_out(&lk); SetEvent(filled_event); return 0; }
static void *const callbacks[3] = { (void *)on_omx_event, (void *)on_emptied, (void *)on_filled };

static int go_to(u32 state, const char *name)
{
  ResetEvent(state_event);
  int e = dec->command(dec, CMD_STATE, state, 0);
  LOGD("[video] to state %s: %x", name, e);
  return e;
}
static int reached(u32 state, const char *name)
{
  for (u32 t = GetTickCount(); GetTickCount() - t < 2000; ) { if (at_state == state) return 1; WaitForSingleObject(state_event, 50); }
  LOGE("[video] the decoder does not reach the state %s", name);
  return 0;
}


static void show_port(const char *when, const u32 *p)
{
  LOG("[video] port %u, %s: %u buffers (at least %u) of %u bytes, %ux%u, row %d, rows %u, coding %x, colour %x", p[2], when, p[4], p[5], p[6], p[12], p[13], (int)p[14], p[15], p[19], p[20]);
}

static int shut(void)
{
  if (!dec) return 0;
  LOG("[video] closing the decoder, %u pictures were given to it, %u kB", fed, fed_bytes >> 10);
  if (at_state == STATE_RUN && !go_to(STATE_IDLE, "idle")) reached(STATE_IDLE, "idle");
  if (at_state == STATE_IDLE) go_to(STATE_LOADED, "loaded");
  lock_in(&lk); picture_mode = 0; lock_out(&lk);
  for (int i = 0; i < MOST; i++) {
    if (in_all[i]) dec->release(dec, first_port, in_all[i]);
    if (out_all[i]) dec->release(dec, first_port + 1, out_all[i]);
    in_all[i] = out_all[i] = 0;
  }
  reached(STATE_LOADED, "loaded");
  int e = lib.release(dec), f = __sync_sub_and_fetch(&omx_open, 1) == 0 && lib.deinit ? lib.deinit() : 0;
  LOGD("[video] released: %x %x", e, f);
  dec = 0;
  return 0;
}

#define TRY(what, call) do { int e_ = (call); LOGD("[video] " what ": %x", e_); if (e_) { LOGE("[video] " what " failed: %x", e_); return 0; } } while (0)

static int open_decoder(int w, int h)
{
  u32 init[4] = { 16, 0 }, unit[4] = { 16, 0 };
  if (!lib.dll) {
    if (!(lib.dll = dll_load("libomxr_core.dll"))) return 0;
    lib.init = dll_function(lib.dll, "OMX_Init"); lib.deinit = dll_function(lib.dll, "OMX_Deinit");
    lib.get = dll_function(lib.dll, "OMX_GetHandle"); lib.release = dll_function(lib.dll, "OMX_FreeHandle"); lib.log_mode = dll_function(lib.dll, "OMXR_SetLogMode");
    if (!lib.init || !lib.get || !lib.release) { lib.dll = 0; return 0; }
  }
  if (lib.log_mode) lib.log_mode(0);
  broken = 0; at_state = STATE_LOADED;
  in_put = in_got = out_put = out_got = 0; fed = fed_bytes = ready_told = 0;
  TRY("OMX_Init", lib.init());
  TRY("OMX_GetHandle", lib.get(&dec, "OMX.RENESAS.VIDEO.DECODER.H264", 0, (void *)callbacks));
  if (!dec) return 0;
  __sync_add_and_fetch(&omx_open, 1);
  TRY("video ports", dec->get(dec, P_VIDEO_INIT, init));
  first_port = init[3];
  LOGD("[video] %u ports from %u", init[2], init[3]);
  for (u32 i = 0; i < 2; i++) {
    u32 *p = port[i];
    memset(p, 0, sizeof port[i]);
    p[0] = 0x60; p[2] = first_port + i;
    TRY("port settings", dec->get(dec, P_PORT, p));
    show_port("as it was", p);
    p[12] = (u32)w; p[13] = (u32)h;
    if (i) { p[14] = (u32)((w + 31) & ~31); p[15] = (u32)((h + 31) & ~31); p[20] = NV12; }
    TRY("port settings wanted", dec->set(dec, P_PORT, p));
  }
  u32 f[7] = { 0x1C, 0, first_port + 1, 0, 0, NV12, 0 };
  int e = dec->set(dec, P_FORMAT, f);
  LOGD("[video] output colour NV12: %x", e);
  unit[2] = first_port;
  e = dec->get(dec, P_STORE_UNIT, unit);
  if (!e) { unit[3] = 0; e = dec->set(dec, P_STORE_UNIT, unit); }
  LOGD("[video] whole pictures at a time: %x", e);
  for (u32 i = 0; i < 2; i++) { port[i][0] = 0x60; port[i][2] = first_port + i; TRY("port settings read back", dec->get(dec, P_PORT, port[i])); show_port("now", port[i]); }
  if (port[0][4] > MOST || port[1][4] > MOST || !port[0][4] || !port[1][4]) { LOGE("[video] a number of buffers that cannot be"); return 0; }

  if (go_to(STATE_IDLE, "idle")) return 0;
  for (u32 k = 0; k < 2; k++) for (u32 i = 0; i < port[k][4]; i++) {
    omx_buffer *b = 0;
    int r = dec->allocate(dec, &b, first_port + k, 0, port[k][6]);
    if (r || !b) { LOGE("[video] buffer %u of port %u: %x", i, first_port + k, r); return 0; }
    if (!i) LOGD("[video] buffers of port %u: header size %x version %x, %u bytes at %x", first_port + k, b->size, b->version, b->room, (u32)b->data);
    if (k && b->size >= 0x50 && b->size < 0x100) {     /* does it say where the picture is for other chips? */
      const u32 *q = (const u32 *)(const void *)b;
      LOGD("[video] output buffer %u: %x %x %x %x, %x %x %x %x, %x %x %x %x, %x %x %x %x, %x %x %x %x", i, q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7], q[8], q[9], q[10], q[11], q[12], q[13], q[14], q[15], q[16], q[17], q[18], q[19]);
    }
    (k ? out_all : in_all)[i] = b;
    if (!k) { lock_in(&lk); in_free[in_put++ % MOST] = b; lock_out(&lk); }
  }
  if (!reached(STATE_IDLE, "idle")) return 0;
  if (go_to(STATE_RUN, "running") || !reached(STATE_RUN, "running")) return 0;
  lock_in(&lk); picture_mode = 1; lock_out(&lk);
  for (u32 i = 0; i < port[1][4]; i++) {
    int r = dec->fill(dec, out_all[i]);
    if (r) { LOGE("[video] giving output buffer %u: %x", i, r); return 0; }
  }
  LOG("[video] the decoder runs");
  return 1;
}

static omx_buffer *free_input(void)
{
  for (u32 t = GetTickCount(); GetTickCount() - t < 1000; ) {
    omx_buffer *b = 0;
    lock_in(&lk); if (in_got != in_put) b = in_free[in_got++ % MOST]; lock_out(&lk);
    if (b) return b;
    WaitForSingleObject(room, 50);
  }
  LOGE("[video] the decoder has not taken a picture for a second");
  return 0;
}

/* one picture, or the stream's settings and the picture after them: in pieces if it is larger than a buffer */
static int give(const u8 *a, u32 an, const u8 *b, u32 bn, u32 ts)
{
  u32 at = 0, all = an + bn;
  u64 us = (u64)ts * 1000u;
  while (at < all) {
    omx_buffer *q = free_input();
    if (!q) return 0;
    u32 n = 0;
    while (n < q->room && at < all) {
      const u8 *from = at < an ? a + at : b + (at - an);
      u32 k = at < an ? an - at : all - at;
      if (k > q->room - n) k = q->room - n;
      copy_fast(q->data + n, from, k);
      n += k; at += k;
    }
    q->filled = n; q->offset = 0; q->ticks = 0;
    q->time_lo = (u32)us; q->time_hi = (u32)(us >> 32);
    q->flags = at == all ? FLAG_END_OF_FRAME : 0;
    int e;
    for (int i = 0; (e = dec->empty(dec, q)) == TRY_LATER && i < 100; i++) Sleep(5);
    if (e) {
      LOGE("[video] the decoder does not take %u bytes: %x", n, e);
      lock_in(&lk); in_free[in_put++ % MOST] = q; lock_out(&lk);
      return 0;
    }
  }
  fed++; fed_bytes += all;
  return 1;
}

/* ---- the thread that feeds the decoder ---- */
static DWORD decoder(void *unused)
{
  static u8 config[1024];
  u32 config_n = 0, config_all = 0;
  int seen = 0, open = 0, bad = 0;
  (void)unused;
  touch_stack(16);
  for (;;) {
    WaitForSingleObject(work, 250);
    if (seen != asked) {
      seen = asked;
      shut();
      config_n = config_all = 0; open = 0; bad = 0;
      lock_in(&lk);
      if (!wanted) { newest = showing = -1; slot_out = slot_in; }
      lock_out(&lk);
    }
    while (wanted && seen == asked) {
      u32 i, have;
      lock_in(&lk); have = slot_in - slot_out; i = slot_out % SLOTS; lock_out(&lk);
      if (!have) break;
      /* the slot is ours until slot_out moves on */
      if (!open) {
        lock_in(&lk); now = want; lock_out(&lk);
        open = open_decoder(now.w, now.h) ? 1 : -1;
        if (open < 0) { LOGE("[video] there will be no picture"); video_failed = 1; shut(); }
      }
      if (slot[i].config) {
        char h[200];
        LOG("[video] the stream's settings, %u bytes: %s", slot[i].n, hex_text(h, sizeof h, slot[i].p, slot[i].n, 48));
        if (slot[i].n <= sizeof config) { memcpy(config, slot[i].p, slot[i].n); config_n = config_all = slot[i].n; } else LOGE("[video] settings too large");
      } else if (open > 0) {
        if (fed < 3 || slot[i].n > 200000) { char h[80]; LOGD("[video] picture %u, %u bytes, time %u: %s", fed, slot[i].n, slot[i].ts, hex_text(h, sizeof h, slot[i].p, slot[i].n, 16)); }
        if (give(config, config_n, slot[i].p, slot[i].n, slot[i].ts)) { config_n = 0; bad = 0; } else bad++;
        if (bad > 3 || broken > 20) {
          LOGE("[video] the decoder is started anew");
          shut(); open = 0; bad = 0; config_n = config_all;
        }
      }
      lock_in(&lk); if (seen == asked) slot_out++; lock_out(&lk);
    }
  }
  return 0;
}

/* ---- the thread that takes the pictures ---- */

/* 64 bytes with each access. The decoder's memory is slow to read, in small pieces most of all. n: a multiple of 4 */
void copy_large(u8 *to, const u8 *from, u32 n)
{
  u32 left = n / 64;
  if (left) __asm__ volatile("1: vldmia %1!, {d0-d7}\n vstmia %0!, {d0-d7}\n subs %2, %2, #1\n bne 1b"
    : "+r"(to), "+r"(from), "+r"(left) : : "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "cc", "memory");
  if (n % 64) copy_fast(to, from, n % 64);
}

/* how old the pictures are, counted from when they came from the phone */
static struct { u32 n, decoded, most; } age;
static struct { u32 n, drawn, most; } age_drawn;
static u32 skipped;
void video_drawn(void)
{
  u32 a;
  lock_in(&lk); a = showing >= 0 ? GetTickCount() - pic_came[showing] : 99999; lock_out(&lk);
  if (a > 5000) return;
  age_drawn.drawn += a; age_drawn.n++;
  if (a > age_drawn.most) age_drawn.most = a;
  if (age_drawn.n < 200) return;
  LOG("[delay] a picture is decoded %u ms after it came (at most %u), and drawn after %u ms (at most %u); %u were left out for newer ones", age.n ? age.decoded / age.n : 0, age.most, age_drawn.drawn / age_drawn.n, age_drawn.most, skipped);
  memset(&age, 0, sizeof age); memset(&age_drawn, 0, sizeof age_drawn); skipped = 0;
}
u32 video_waited(void) { lock_in(&lk); u32 a = showing >= 0 ? GetTickCount() - pic_ready[showing] : 0; lock_out(&lk); return a; }
static u32 came_at(const omx_buffer *b)               /* give() has put it there, and the decoder hands it on */
{
  u32 now = GetTickCount();
  u64 us = (u64)now * 1000u - ((u64)b->time_hi << 32 | b->time_lo);
  return us >> 32 ? 0 : now - (u32)us / 1000u;         /* a division of 64 bits is not to be had here */
}

static int to_fill(u32 need)                           /* one of the four that nobody looks at; -1: no memory */
{
  int to;
  if (picture_room < need) {
    lock_in(&lk);
    newest = showing = looking = -1;
    for (int i = 0; i < 4; i++) picture[i] = ihu_alloc(need);     /* the old ones are left: one may be on its way to the screen */
    picture_room = picture[0] && picture[1] && picture[2] && picture[3] ? need : 0;
    lock_out(&lk);
    if (!picture_room) { LOGE("[video] no memory for pictures"); return -1; }
  }
  lock_in(&lk);
  for (to = 0; to == newest || to == showing || to == looking; to++) ;
  lock_out(&lk);
  return to;
}


static int smaller(int w) { return w > 2800 ? 4 : w > 1100 ? 2 : 1; }      /* the place on the screen is 748 wide */

static void keep(const omx_buffer *b)
{
  static u8 line[8192] __attribute__((aligned(16)));   /* the decoder's memory is read once, in large pieces */
  const u32 *p = port[1];
  u32 row = p[14], rows = p[15] ? p[15] : p[13], f = (u32)smaller(now.cw), all = (u32)now.cw & ~(8 * f - 1), w = all / f, h = (u32)now.ch / f & ~1u, t = GetTickCount();
  static u32 slow, most, sum, count;
  int to;
  if (!row) row = (u32)((now.w + 31) & ~31);
  if (row > sizeof line || (b->room && row * rows + row * (u32)now.h / 2 > b->room)) { LOGE("[video] a picture smaller than it should be: %u bytes, row %u, rows %u", b->room, row, rows); return; }
  if ((to = to_fill(w * h * 3 / 2)) < 0) return;
  const u8 *y = b->data + b->offset + row * (u32)now.y + (u32)now.x, *uv = b->data + b->offset + row * rows + row * (u32)(now.y / 2) + (u32)now.x;
  u8 *o = picture[to];
  for (u32 i = 0; i < h + h / 2; i++, o += w) {
    const u8 *from = i < h ? y + i * f * row : uv + (i - h) * f * row;
    if (f == 1) { if ((u32)from & 3) copy_fast(o, from, w); else copy_large(o, from, w); continue; }
    if ((u32)from & 3) copy_fast(line, from, all); else copy_large(line, from, all);
    if (i < h) { row_half(line, line, all / 2); if (f == 4) row_half(line, line, all / 4); }
    else { pairs_half(line, line, all / 2); if (f == 4) pairs_half(line, line, all / 4); }
    copy_fast(o, line, w);
  }
  lock_in(&lk);
  pic_w = (int)w; pic_h = (int)h; newest = to; is_fresh = 1; pic_came[to] = came_at(b); pic_ready[to] = GetTickCount();
  lock_out(&lk);
  video_pictures++;
  if (video_came) video_came();
  t = GetTickCount() - t;
  if (t > most) most = t;
  sum += t;
  if (t > 30) slow++;
  if (++count == 300) { LOG("[video] taking a picture of %dx%d over at 1/%u: %u ms on average, %u at most, %u of 300 over 30 ms", now.cw, now.ch, f, sum / 300, most, slow); count = sum = most = slow = 0; }
}

static DWORD taker(void *unused)
{
  (void)unused;
  touch_stack(8);
  for (;;) {
    WaitForSingleObject(filled_event, 250);
    for (;;) {
      omx_buffer *b = 0;
      int run;
      lock_in(&lk); run = picture_mode; if (out_got != out_put) b = out_full[out_got++ % 64]; lock_out(&lk);
      if (!b) break;
      if (!run) continue;
      if (b->filled) {
        if (!ready_told) { ready_told = 1; LOG("[video] the first picture has come out: %u bytes, flags %x, brightness of its middle %u", b->filled, b->flags, b->data[b->offset + port[1][14] * (u32)(now.h / 2) + (u32)now.w / 2]); }
        broken = 0;                                    /* it copes */
        u32 a = GetTickCount() - came_at(b);
        if (a < 5000) { age.decoded += a; age.n++; if (a > age.most) age.most = a; }
        int newer;
        lock_in(&lk); newer = out_got != out_put; lock_out(&lk);
        if (newer) { skipped++; video_pictures++; } else keep(b);
      } else LOGD("[video] an empty buffer has come out, flags %x", b->flags);
      b->filled = 0; b->offset = 0; b->flags = 0;
      int e = dec ? dec->fill(dec, b) : -1;
      if (e && picture_mode) LOGE("[video] giving an output buffer back: %x", e);
    }
  }
  return 0;
}


const u8 *video_take(const u8 **uv, int *w, int *h, int *fresh)
{
  const u8 *r = 0;
  if (!work) return 0;
  lock_in(&lk);
  if (newest >= 0) { *fresh = is_fresh || showing != newest; is_fresh = 0; showing = newest; r = picture[newest]; *w = pic_w; *h = pic_h; *uv = r + pic_w * pic_h; }
  lock_out(&lk);
  return r;
}

static void threads(void)
{
  if (work) return;
  lock_init(&lk);
  room = CreateEventW(0, 0, 0, 0); state_event = CreateEventW(0, 0, 0, 0); filled_event = CreateEventW(0, 0, 0, 0); work = CreateEventW(0, 0, 0, 0);
  thread_start("decoder", decoder, 0, 256 * 1024, 246);
  thread_start("pictures", taker, 0, 128 * 1024, 250);   /* after carplay.c's thread (249): Lysview's author saw copying at 246, 60 times a second, keep that one from the ring until the stream was lost */
}

/* a picture that the processor has decoded (core/live.c, H.265): 4:2:0 in three planes, into the same store as the decoder's, as luma and
 * pairs of colour. On the camera's thread. Added for DR2 Viewer */
void video_soft(const u8 *y, const u8 *u, const u8 *v, int y_row, int uv_row, int w, int h)
{
  int to;
  w &= ~7; h &= ~1;
  if (w <= 0 || h <= 0 || (to = to_fill((u32)(w * h * 3 / 2))) < 0) return;
  u8 *o = picture[to];
  for (int i = 0; i < h; i++, o += w) { const u8 *from = y + i * y_row; if ((u32)from & 3) copy_fast(o, from, (u32)w); else copy_large(o, from, (u32)w); }
  for (int i = 0; i < h / 2; i++) {
    const u8 *a = u + i * uv_row, *b = v + i * uv_row;
    u8 *p = o + i * w;
    for (int k = 0; k < w / 2; k++) { p[2 * k] = a[k]; p[2 * k + 1] = b[k]; }
  }
  lock_in(&lk);
  pic_w = w; pic_h = h; newest = to; is_fresh = 1; pic_came[to] = pic_ready[to] = GetTickCount();
  lock_out(&lk);
  video_pictures++;
  if (video_came) video_came();
}
void video_soft_start(int w, int h)                    /* the screen's shader is chosen by the rows; the unit's decoder is not used */
{
  threads();
  lock_in(&lk); now.w = now.cw = w; now.h = now.ch = h; now.x = now.y = 0; newest = showing = looking = -1; video_failed = 0; lock_out(&lk);
}
void video_soft_stop(void) { if (!work) return; lock_in(&lk); newest = showing = looking = -1; lock_out(&lk); }

/* the still: the newest picture, kept when the live picture goes over to the other lens, for the small window (screen_pip) */
static u8 *still; static u32 still_room; static int still_w, still_h, still_fresh;
void video_keep_still(void)
{
  if (!work) { LOGE("[video] no still: nothing started"); return; }
  lock_in(&lk);
  int from = newest;
  u32 n = from >= 0 ? (u32)(pic_w * pic_h * 3 / 2) : 0;
  if (n && n > still_room) { u8 *p = ihu_alloc(n); if (p) { if (still) ihu_free(still); still = p; still_room = n; } }
  int kept = n && n <= still_room;
  if (kept) { copy_fast(still, picture[from], n); still_w = pic_w; still_h = pic_h; still_fresh = 1; }
  lock_out(&lk);
  if (kept) LOG("[video] still kept: %dx%d", still_w, still_h); else LOGE("[video] no still: picture %d, %u bytes, room %u", from, n, still_room);
}
void video_soft_still(const u8 *y, const u8 *u, const u8 *v, int y_row, int uv_row, int w, int h)      /* a picture that is not shown: the still */
{
  w &= ~7; h &= ~1;
  u32 n = (u32)(w * h * 3 / 2);
  if (!work || w <= 0 || h <= 0) return;
  lock_in(&lk);
  still_w = 0;                                         /* not drawn while it is filled */
  if (n > still_room) { u8 *p = ihu_alloc(n); if (p) { if (still) ihu_free(still); still = p; still_room = n; } }
  int room = n <= still_room;
  lock_out(&lk);
  if (!room) { LOGE("[video] no memory for the still"); return; }
  u8 *o = still;
  for (int i = 0; i < h; i++, o += w) copy_fast(o, y + i * y_row, (u32)w);
  for (int i = 0; i < h / 2; i++) {
    const u8 *a = u + i * uv_row, *b = v + i * uv_row;
    u8 *p = o + i * w;
    for (int k = 0; k < w / 2; k++) { p[2 * k] = a[k]; p[2 * k + 1] = b[k]; }
  }
  lock_in(&lk); still_w = w; still_h = h; still_fresh = 1; lock_out(&lk);
  LOG("[video] still of the other lens: %dx%d", w, h);
}
void video_drop_still(void) { if (!work) return; lock_in(&lk); still_w = 0; lock_out(&lk); }
const u8 *video_take_still(const u8 **uv, int *w, int *h, int *fresh)
{
  const u8 *r = 0;
  if (!work) return 0;
  lock_in(&lk);
  if (still && still_w > 0) { r = still; *w = still_w; *h = still_h; *uv = still + still_w * still_h; *fresh = still_fresh; still_fresh = 0; }
  lock_out(&lk);
  return r;
}

void video_start(int w, int h, int x, int y, int cw, int ch)
{
  threads();
  lock_in(&lk);
  want.w = w; want.h = h; want.x = x; want.y = y; want.cw = cw; want.ch = ch;
  slot_out = slot_in; slots_full = 0; video_failed = 0; wanted = 1; asked++;
  lock_out(&lk);
  SetEvent(work);
}

void video_stop(void)
{
  if (!work) return;
  lock_in(&lk); wanted = 0; asked++; lock_out(&lk);
  SetEvent(work);
}
