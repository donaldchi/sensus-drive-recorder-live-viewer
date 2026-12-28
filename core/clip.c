#include "clip.h"
#include "es.h"
#include "http.h"
#include "video.h"

volatile int clip_pos, clip_len, clip_pause, clip_jump = -1, clip_begun;
char clip_codec[16];
static u32 host, size;
static const char *file;
static http h;
static u8 piece[64 * 1024];

static int stopped(void) { return net_stop && net_stop(); }
static void codec(const char *name) { fmt(clip_codec, sizeof clip_codec, "%s", name); }

/* ---- the time: pictures go out when they are due ---- */
static int due, clock_on, base_ms, held_open, show_one;          /* due: the time of the picture that is about to go out */
static u32 base_tick;
static int before(void)
{
  if (!clip_begun) { clip_begun = 1; LOG("[clip] begins, %d ms long", clip_len); }
  if (!clock_on) { clock_on = 1; base_ms = due; base_tick = pl_ticks(); }
  for (;;) {
    if (stopped() || clip_jump >= 0) return 0;
    if (clip_pause && !show_one) { pl_sleep(30); held_open = 1; clock_on = 0; continue; }
    if (!clock_on) { clock_on = 1; base_ms = due; base_tick = pl_ticks(); }
    int wait = due - base_ms - (int)(pl_ticks() - base_tick);
    if (wait > 3000 || wait < -400) { base_ms = due; base_tick = pl_ticks(); wait = 0; }      /* a gap in the recording, or the car is too slow for it */
    if (wait <= 0) break;
    pl_sleep((u32)(wait > 30 ? 30 : wait));
  }
  show_one = 0;                                        /* after a jump the picture there is shown, also while it is paused */
  clip_pos = due;
  return 1;
}

static int load(u32 at, u8 *to, u32 n)                 /* n bytes from there: how many there were */
{
  u32 got = 0;
  int r = http_open(&h, host, 80, file, at, at + n - 1);
  if (r != 206 && !(r == 200 && !at)) { http_close(&h); return PL_BAD; }
  if (h.total) size = h.total;
  while (got < n && (r = http_read(&h, to + got, n - got)) > 0) got += (u32)r;
  http_close(&h);
  return (int)got;
}

/* ---- MPEG-TS ---- */
static struct { int pmt, video, type; u8 *pes; u32 n, room; int open, ms; u32 at, begun; } ts;
static int first_ms, probing, probe_first, probe_last;
#define NO_TIME (-0x7FFFFFFF)

static int pes_time(const u8 *p, u32 n)                /* ms of the picture, by the time of decoding if there is one */
{
  if (n < 14 || !(p[7] & 0x80)) return NO_TIME;
  const u8 *t = p + 9 + ((p[7] & 0x40) && n >= 19 ? 5 : 0);
  u32 half = (u32)(t[0] >> 1 & 7) << 29 | (u32)t[1] << 21 | (u32)(t[2] >> 1) << 14 | (u32)t[3] << 6 | (u32)t[4] >> 2;      /* of 33 bits all but the last */
  return (int)(half / 45);
}
static void pes_done(void)
{
  if (!ts.open || ts.n < 9) { ts.open = 0; return; }
  ts.open = 0;
  u32 skip = 9u + ts.pes[8];
  if (ts.ms != NO_TIME) { if (first_ms == NO_TIME) first_ms = ts.ms; due = ts.ms - first_ms; }
  if (skip < ts.n) { es_annex_b(ts.pes + skip, ts.n - skip); es_end(); }
}
static void packet(const u8 *p, u32 at)
{
  int pid = (p[1] & 31) << 8 | p[2], begins = p[1] & 0x40;
  u32 i = 4;
  if (p[1] & 0x80 || !(p[3] & 0x10)) return;
  if (p[3] & 0x20) i += 1u + p[4];
  if (i >= 188) return;
  if (pid == 0 || (ts.pmt && pid == ts.pmt)) {
    if (!begins) return;
    i += 1u + p[i];
    if (i + 12 > 188) return;
    const u8 *t = p + i;
    u32 end = 3 + ((u32)(t[1] & 15) << 8 | t[2]);
    if (i + end > 188) end = 188 - i;
    if (pid == 0) { for (u32 k = 8; k + 8 <= end; k += 4) if (t[k] | t[k + 1]) { ts.pmt = (t[k + 2] & 31) << 8 | t[k + 3]; break; } return; }
    for (u32 k = 12 + ((u32)(t[10] & 15) << 8 | t[11]); k + 9 <= end; k += 5 + ((u32)(t[k + 3] & 15) << 8 | t[k + 4]))
      if (t[k] == 0x1B || t[k] == 0x24 || t[k] == 0x02 || t[k] == 0x10) { ts.type = t[k]; ts.video = (t[k + 1] & 31) << 8 | t[k + 2]; break; }
    return;
  }
  if (!ts.video || pid != ts.video) return;
  if (probing) {
    if (begins && !p[i] && !p[i + 1] && p[i + 2] == 1) { int m = pes_time(p + i, 188 - i); if (m != NO_TIME) { if (probe_first == NO_TIME) probe_first = m; if (probe_last == NO_TIME || m > probe_last) probe_last = m; } }
    return;
  }
  if (begins) {
    pes_done();
    ts.open = 1; ts.n = 0; ts.at = at; ts.ms = pes_time(p + i, 188 - i);
  }
  if (!ts.open) return;
  if (ts.n + 188 > ts.room) {
    u32 more = ts.room * 2 + 256 * 1024;
    u8 *q = more < 12u << 20 ? pl_alloc(more) : 0;
    if (!q) { ts.open = 0; return; }
    if (ts.n) memcpy(q, ts.pes, ts.n);
    if (ts.pes) pl_free(ts.pes);
    ts.pes = q; ts.room = more;
  }
  memcpy(ts.pes + ts.n, p + i, 188 - i); ts.n += 188 - i;
}
/* all whole packets in p; gives how much of it is dealt with. The camera's own additions between and behind them are left out */
static u32 packets(const u8 *p, u32 n, u32 at)
{
  static u32 next;                                     /* where a packet has to begin, as one has just ended there */
  u32 i = 0;
  while (i + 188 <= n) {
    if (p[i] != 0x47 || (at + i != next && i + 188 < n && p[i + 188] != 0x47)) { i++; continue; }
    next = at + i + 188;
    packet(p + i, at + i);
    if (!probing && (stopped() || clip_jump >= 0)) return i;
    i += 188;
  }
  return i;
}

static int ts_play(int from)
{
  u32 at = 0, keep = 0, n;
  int tries = 0, r;
  /* how long it is: the times at its beginning and at its end */
  first_ms = NO_TIME; probing = 1; probe_first = probe_last = NO_TIME;
  if ((r = load(0, piece, sizeof piece)) <= 0) return CLIP_NONE;
  packets(piece, (u32)r, 0);
  int begins = probe_first;
  if (ts.type == 0x24) { codec("H.265"); return CLIP_CODEC; }
  if (ts.type && ts.type != 0x1B) { codec("MPEG"); return CLIP_CODEC; }
  probe_first = probe_last = NO_TIME;
  for (u32 back = sizeof piece; begins != NO_TIME && size > 2 * sizeof piece && back <= 8 * sizeof piece && probe_last == NO_TIME; back *= 2) {      /* in a large file one picture may be longer than a piece */
    if (size <= back || (r = load(size - back, piece, sizeof piece)) <= 0) break;
    packets(piece, (u32)r, 0);
  }
  probing = 0;
  if (begins != NO_TIME && probe_last != NO_TIME && probe_last > begins) { first_ms = begins; clip_len = probe_last - begins + 33; }
  if (from && clip_len) clip_jump = from;
  for (;;) {
    int jump = clip_jump;
    if (stopped()) return CLIP_STOPPED;
    if (jump >= 0) {
      clip_jump = -1;
      if (clip_len) {                                  /* the place in the file goes with the time, about. A little before it, for the next whole picture */
        jump = jump > clip_len - 1500 ? clip_len - 1500 : jump;
        if (jump < 0) jump = 0;
        at = size / 1024 * (u32)(jump / (clip_len / 1024 + 1));
        at -= at % 188;
        if (at >= size) at = 0;
      }
      es_jump(); ts.open = 0; clock_on = 0; show_one = 1; keep = 0; tries = 0;
    }
    r = http_open(&h, host, 80, file, at, TO_THE_END);
    if (r != 206 && !(r == 200 && !at)) {
      http_close(&h);
      LOGE("[clip] the camera answers %d at %u", r, at);
      if (r == 200) { clip_len = 0; at = 0; tries++; }      /* it cannot begin in the middle */
      else if (++tries > 3) return CLIP_NONE; else pl_sleep(500);
      if (tries > 3) return CLIP_NONE;
      continue;
    }
    if (h.total) size = h.total;
    held_open = 0;
    u32 given = es_given;
    while ((r = http_read(&h, piece + keep, (u32)sizeof piece - keep)) > 0) {
      n = keep + (u32)r;
      u32 done = packets(piece, n, at);
      if (stopped() || clip_jump >= 0) break;
      at += done; keep = n - done;
      if (keep) memmove(piece, piece + done, keep);
      if (es_given != given) tries = 0;
      if (video_failed) break;
    }
    http_close(&h);
    if (stopped()) return CLIP_STOPPED;
    if (video_failed) return CLIP_CODEC;
    if (clip_jump >= 0) continue;
    if (r == 0) {
      pes_done();
      if (clip_jump >= 0) continue;
      return ts.type ? CLIP_ENDED : CLIP_KIND;
    }
    LOG("[clip] the connection broke at %u of %u%s", at, size, held_open ? ", after a pause" : "");
    if (++tries > 3) return CLIP_NONE;
    keep = 0; ts.open = 0; es_jump();                  /* goes on with the next whole picture */
    pl_sleep(300);
  }
}

/* ---- MP4 ---- */
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u32 kind4(const char *t) { return be32((const u8 *)t); }
typedef struct { const u8 *p; u32 n; } box;
static box inside(box b, const char *path)             /* "mdia.minf": the first box of each name; p 0: not there */
{
  box none = { 0, 0 };
  while (*path) {
    u32 at = 0, want = kind4(path);
    box f = none;
    while (b.p && at + 8 <= b.n) {
      u32 n = be32(b.p + at);
      if (n < 8 || n > b.n - at) break;
      if (be32(b.p + at + 4) == want) { f.p = b.p + at + 8; f.n = n - 8; break; }
      at += n;
    }
    if (!(b = f).p) return none;
    path += path[4] == '.' ? 5 : 4;
  }
  return b;
}
static u32 part_of(u64 v, u32 by)                      /* v / by, without the compiler's 64-bit division, which is not to be had here */
{
  u64 rest = 0;
  u32 q = 0;
  for (int i = 63; i >= 0; i--) { rest = rest << 1 | (v >> i & 1); q <<= 1; if (rest >= by) { rest -= by; q |= 1; } }
  return q;
}

typedef struct { u32 at, n; int ms; int key; } sample;
static sample *samples; static u32 count;
static u32 nal_size;

static int table(box stbl, u32 scale)                  /* where each picture is, and when */
{
  box stsz = inside(stbl, "stsz"), stsc = inside(stbl, "stsc"), stco = inside(stbl, "stco"), stts = inside(stbl, "stts"), stss = inside(stbl, "stss");
  int wide = 0;
  if (!stco.p) { stco = inside(stbl, "co64"); wide = 1; }
  if (!stsz.p || !stsc.p || !stco.p || !stts.p || stsz.n < 12 || stsc.n < 20 || stco.n < 8 || stts.n < 16 || !scale) return 0;
  u32 same = be32(stsz.p + 4), chunks = be32(stco.p + 4), runs = be32(stsc.p + 4), times = be32(stts.p + 4), keys = stss.p && stss.n >= 8 ? be32(stss.p + 4) : 0;
  count = be32(stsz.p + 8);
  if (!count || count > 400000 || (!same && count > (stsz.n - 12) / 4) || chunks > (stco.n - 8) / (wide ? 8 : 4) || runs > (stsc.n - 8) / 12 || times > (stts.n - 8) / 8 || (stss.p && stss.n >= 8 && keys > (stss.n - 8) / 4)) return 0;
  if (samples) pl_free(samples);
  if (!(samples = pl_alloc(count * (u32)sizeof *samples))) return 0;
  u32 s = 0, run = 0, t_run = 0, t_left = times ? be32(stts.p + 8) : 0, k = 0;
  u64 t = 0;
  for (u32 c = 0; c < chunks && s < count; c++) {
    while (run + 1 < runs && be32(stsc.p + 8 + 12 * (run + 1)) <= c + 1) run++;
    if (wide && be32(stco.p + 8 + 8 * c)) return 0;    /* beyond 4 GB */
    u32 at = be32(stco.p + 8 + (wide ? 8 * c + 4 : 4 * c)), per = be32(stsc.p + 8 + 12 * run + 4);
    for (u32 i = 0; i < per && s < count; i++, s++) {
      samples[s].at = at; samples[s].n = same ? same : be32(stsz.p + 12 + 4 * s);
      samples[s].ms = (int)part_of(t * 1000, scale);
      while (k < keys && be32(stss.p + 8 + 4 * k) < s + 1) k++;
      samples[s].key = !stss.p || (k < keys && be32(stss.p + 8 + 4 * k) == s + 1);
      at += samples[s].n;
      while (!t_left && t_run + 1 < times) t_left = be32(stts.p + 8 + 8 * ++t_run);
      t += be32(stts.p + 8 + 8 * t_run + 4);
      if (t_left) t_left--;
    }
  }
  count = s;
  clip_len = (int)part_of(t * 1000, scale);
  return count > 0;
}

static int movie(u8 *moov, u32 n)
{
  u32 at = 0;
  while (at + 8 <= n) {
    u32 k = be32(moov + at);
    box trak = { moov + at + 8, k - 8 };
    if (k < 8 || k > n - at) break;
    if (be32(moov + at + 4) == kind4("trak")) {
      box hdlr = inside(trak, "mdia.hdlr"), mdhd = inside(trak, "mdia.mdhd"), stbl = inside(trak, "mdia.minf.stbl"), stsd = inside(stbl, "stsd");
      if (hdlr.n >= 12 && be32(hdlr.p + 8) == kind4("vide") && mdhd.n >= 24 && stsd.n >= 8 + 86) {
        u32 form = be32(stsd.p + 12);
        if (form == kind4("hvc1") || form == kind4("hev1")) { codec("H.265"); return CLIP_CODEC; }
        if (form != kind4("avc1") && form != kind4("avc3")) { char c[5] = { (char)(form >> 24), (char)(form >> 16), (char)(form >> 8), (char)form, 0 }; codec(c); return CLIP_CODEC; }
        box entry = { stsd.p + 8 + 86, stsd.n - 8 - 86 }, avcc = inside(entry, "avcC");
        if (avcc.n < 8) return CLIP_KIND;
        nal_size = (avcc.p[4] & 3) + 1u;
        u32 i = 5;
        for (int set = 0; set < 2; set++) {
          int many = i < avcc.n ? avcc.p[i++] & (set ? 255 : 31) : 0;
          while (many--) { if (i + 2 > avcc.n) return CLIP_KIND; u32 l = (u32)(avcc.p[i] << 8 | avcc.p[i + 1]); i += 2; if (l > avcc.n - i) return CLIP_KIND; es_unit(avcc.p + i, l); i += l; }
        }
        return table(stbl, be32(mdhd.p + (mdhd.p[0] == 1 ? 20 : 12))) ? 0 : CLIP_KIND;
      }
    }
    at += k;
  }
  return CLIP_KIND;
}

static int mp4_play(int from)
{
  u8 head[16], *moov = 0;
  u32 at = 0, n = 0;
  int r = CLIP_KIND;
  for (int i = 0; i < 40 && (!size || at + 8 <= size); i++) {
    if (load(at, head, 16) < 8) return stopped() ? CLIP_STOPPED : CLIP_NONE;
    n = be32(head);
    if (n == 1) { if (be32(head + 8)) return CLIP_KIND; n = be32(head + 12); }
    if (be32(head + 4) == kind4("moov")) break;
    if (n < 8 || at + n < at) return CLIP_KIND;        /* 0: up to the end, so nothing follows: it was never finished */
    at += n; n = 0;
  }
  if (n < 16 || n > 8u << 20 || !(moov = pl_alloc(n))) return CLIP_KIND;
  if (load(at, moov, n) == (int)n) r = movie(moov + 8, n - 8); else r = CLIP_NONE;
  pl_free(moov);
  if (r) return stopped() ? CLIP_STOPPED : r;
  if (from) clip_jump = from;
  u32 s = 0, pos = 0, room = 0;
  u8 *one = 0;
  int tries = 0;
  h.s = -1;
  while (s < count) {
    if (stopped()) { r = CLIP_STOPPED; break; }
    if (video_failed) { r = CLIP_CODEC; break; }
    int jump = clip_jump;
    if (jump >= 0) {
      clip_jump = -1;
      if (jump > clip_len - 1500) jump = clip_len > 1500 ? clip_len - 1500 : 0;
      for (s = 0; s + 1 < count && samples[s + 1].ms <= jump; s++) ;
      while (s && !samples[s].key) s--;
      es_jump(); clock_on = 0; show_one = 1; http_close(&h);
    }
    sample *q = &samples[s];
    if (q->n > 6u << 20) { r = CLIP_KIND; break; }
    if (q->n > room) { if (one) pl_free(one); room = q->n * 2 + 65536; if (!(one = pl_alloc(room))) { room = 0; r = CLIP_KIND; break; } }
    if (h.s >= 0 && (q->at < pos || q->at - pos > 1u << 20)) http_close(&h);
    if (h.s < 0) {
      r = http_open(&h, host, 80, file, q->at, TO_THE_END);
      if (r == 206) pos = q->at;
      else { http_close(&h); LOGE("[clip] the camera answers %d at %u", r, q->at); if (++tries > 3 || r == 200) { r = CLIP_NONE; break; } pl_sleep(400); continue; }
    }
    int bad = 0;
    while (pos < q->at && !bad) { u32 k = q->at - pos; int g = http_read(&h, piece, k > sizeof piece ? (u32)sizeof piece : k); if (g > 0) pos += (u32)g; else bad = 1; }      /* the sound in between */
    for (u32 got = 0; got < q->n && !bad; ) { int g = http_read(&h, one + got, q->n - got); if (g > 0) { got += (u32)g; pos += (u32)g; } else bad = 1; }
    if (bad) {
      http_close(&h);
      if (++tries > 3) { r = CLIP_NONE; break; }
      while (s && !samples[s].key) s--;                /* the pictures from the last whole one on again */
      es_jump(); clock_on = 0;
      pl_sleep(stopped() ? 0 : 300);
      continue;
    }
    due = q->ms;
    for (u32 i = 0; i + nal_size < q->n; ) {
      u32 l = 0;
      for (u32 k = 0; k < nal_size; k++) l = l << 8 | one[i++];
      if (l > q->n - i) break;
      es_unit(one + i, l); i += l;
    }
    es_end();
    if (clip_jump < 0) { s++; if (es_given > 30) tries = 0; }
    r = 0;
    if (s == count && clip_jump >= 0) s = 0;
  }
  http_close(&h);
  if (one) pl_free(one);
  return r;
}

int clip_run(u32 ip, const char *path, int from)
{
  int r;
  host = ip; file = path; size = 0;
  clip_pos = from; show_one = 0; clip_len = 0; clip_jump = -1; clip_begun = 0; clip_codec[0] = 0; clock_on = 0; due = 0;
  ts.pmt = ts.video = ts.type = ts.open = 0;
  es_reset(ES_FILE);
  es_before = before;
  r = http_open(&h, ip, 80, path, 0, sizeof piece - 1);
  u32 n = 0;
  if (r == 200 || r == 206) { int g; if (h.total) size = h.total; while (n < 1024 && (g = http_read(&h, piece + n, 1024 - n)) > 0) n += (u32)g; }
  http_close(&h);
  LOG("[clip] the camera answers %d, %u bytes", r, size);
  if (stopped()) r = CLIP_STOPPED;
  else if (r == 404 || r == 403) r = CLIP_MISSING;
  else if (n < 400) r = CLIP_NONE;
  else if (be32(piece + 4) == kind4("ftyp")) r = mp4_play(from);
  else if (be32(piece) == kind4("RIFF")) { codec("AVI"); r = CLIP_CODEC; }
  else r = ts_play(from);
  http_close(&h);
  es_before = 0;
  LOG("[clip] ended: %d, %u pictures, at %d of %d ms", r, es_given, clip_pos, clip_len);
  return r;
}
