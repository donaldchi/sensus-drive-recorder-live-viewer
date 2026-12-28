#include "rtsp.h"
#include "es.h"
#include "http.h"
#include "live.h"
#include "video.h"

char rtsp_codec[16];
volatile int rtsp_playing;
volatile u32 rtsp_stamp;
int rtsp_kind = ES_LIVE;
int rtsp_hevc_ok;
static int hevc;                                       /* this stream is H.265: it goes to live.c */
static int sock, cseq, state;                          /* state: the last answer's status */
static u8 in[65536 + 16]; static u32 have;
static char head[1500], body[4096], session[80], base[300], control[300];
static u8 *part; static u32 part_n, part_room; static int part_ok;      /* a unit that comes in pieces */
static u16 seq; static int seq_known, payload;

static const char *find(const char *t, const char *what)      /* capitals or not */
{
  for (; *t; t++) {
    int i = 0;
    while (what[i] && (t[i] | 32) == (what[i] | 32)) i++;
    if (!what[i]) return t;
  }
  return 0;
}
static void value(const char *t, const char *name, char *out, int cap)      /* a header's, up to the line's end or ; */
{
  int n = 0;
  const char *p = find(t, name);
  out[0] = 0;
  if (!p) return;
  for (p += strlen(name); *p == ' '; p++) ;
  while (*p && *p != '\r' && *p != '\n' && *p != ';' && n < cap - 1) out[n++] = *p++;
  out[n] = 0;
}

/* a unit that comes in pieces: room for n more bytes; 0: none */
static int part_more(u32 n)
{
  if (part_n + n + 1 <= part_room) return 1;
  u32 more = (part_n + n) * 2 + 65536;
  u8 *b = more < 8u << 20 ? pl_alloc(more) : 0;
  if (!b) return 0;
  if (part_n) memcpy(b, part, part_n);
  if (part) pl_free(part);
  part = b; part_room = more;
  return 1;
}

/* ---- RTP: H.265 as in RFC 7798, without DONL (the DR2 sends none): single units, 48 several in one, 49 one in pieces ---- */
static void rtp_hevc(const u8 *p, u32 n)
{
  int type = p[0] >> 1 & 63;
  if (type == 48) { for (u32 i = 2; i + 2 < n; ) { u32 k = (u32)(p[i] << 8 | p[i + 1]); i += 2; if (k > n - i) break; live_nal(p + i, k); i += k; } }
  else if (type == 49 && n > 3) {
    if (p[2] & 0x80) { part_n = 0; part_ok = 1; }
    if (part_ok && !part_more(n)) part_ok = 0;
    if (part_ok) {
      if (!part_n) { part[0] = (u8)((p[0] & 0x81) | (p[2] & 63) << 1); part[1] = p[1]; part_n = 2; }
      memcpy(part + part_n, p + 3, n - 3); part_n += n - 3;
      if (p[2] & 0x40) { live_nal(part, part_n); part_ok = 0; }
    }
  }
  else if (type < 48) live_nal(p, n);
}

/* ---- RTP: H.264 as in RFC 6184 ---- */
static void rtp(const u8 *p, u32 n)
{
  if (n < 13 || p[0] >> 6 != 2 || (p[1] & 127) != payload) return;
  u32 at = 12 + 4u * (p[0] & 15);
  int last = p[1] >> 7;
  u16 q = (u16)(p[2] << 8 | p[3]);
  rtsp_stamp = (u32)p[4] << 24 | (u32)p[5] << 16 | (u32)p[6] << 8 | p[7];
  if (p[0] & 16) { if (at + 4 > n) return; at += 4 + 4u * (u32)(p[at + 2] << 8 | p[at + 3]); }
  if (p[0] & 32) { if (p[n - 1] >= n) return; n -= p[n - 1]; }
  if (at + 2 > n) return;
  if (seq_known && q != (u16)(seq + 1)) { LOGD("[rtsp] a gap: on to the next whole picture"); part_ok = 0; es_jump(); }
  seq = q; seq_known = 1;
  p += at; n -= at;
  if (hevc) { rtp_hevc(p, n); if (last) live_end(); return; }
  int type = p[0] & 31;
  if (type < 24) es_unit(p, n);
  else if (type == 24) for (u32 i = 1; i + 2 < n; ) { u32 k = (u32)(p[i] << 8 | p[i + 1]); i += 2; if (k > n - i) break; es_unit(p + i, k); i += k; }
  else if (type == 28 && n > 2) {
    if (p[1] & 0x80) { part_n = 0; part_ok = 1; }
    if (part_ok && !part_more(n)) part_ok = 0;
    if (part_ok) {
      if (!part_n) part[part_n++] = (u8)((p[0] & 0xE0) | (p[1] & 31));
      memcpy(part + part_n, p + 2, n - 2); part_n += n - 2;
      if (p[1] & 0x40) { es_unit(part, part_n); part_ok = 0; }
    }
  }
  if (last) es_end();
}

/* ---- the connection: answers, and between them "$", a channel, a length and a packet ---- */
static void drop(u32 n) { have -= n; if (have) memmove(in, in + n, have); }
static int more(u32 ms)
{
  if (have >= sizeof in - 1) return PL_BAD;
  int r = net_recv(sock, in + have, (u32)sizeof in - 1 - have, ms);
  if (r > 0) { have += (u32)r; return 1; }
  return PL_BAD;
}
/* 1: an answer is in head and body; 2: there were packets only; PL_BAD: the end */
static int turn(int answer, u32 ms)
{
  u32 at = 0;
  for (;;) {
    while (have - at >= 4 && in[at] == '$') {
      u32 n = (u32)(in[at + 2] << 8 | in[at + 3]);
      if (have - at < n + 4) break;
      if (!in[at + 1] && rtsp_playing) rtp(in + at + 4, n);
      at += n + 4;
    }
    if (at) { drop(at); at = 0; if (!answer) return 2; }
    if (have && in[0] == 'R') {
      in[have] = 0;
      const char *end = find((const char *)in, "\r\n\r\n");
      if (end) {
        char v[20];
        u32 h = (u32)(end - (const char *)in) + 4, k;
        k = h < sizeof head ? h : sizeof head - 1;
        memcpy(head, in, k); head[k] = 0;
        value(head, "\nContent-Length:", v, sizeof v);
        u32 n = (u32)str_int(v, 0);
        if (n > 60000) return PL_BAD;
        if (have >= h + n) {
          k = n < sizeof body ? n : sizeof body - 1;
          memcpy(body, in + h, k); body[k] = 0;
          drop(h + n);
          state = str_int(head + 9, 0);
          if (answer) return 1;
          continue;
        }
      }
    } else if (have && in[0] != '$') {                 /* out of step: on to the next that could be a packet */
      u32 i = 1;
      while (i < have && !(in[i] == '$' && (i + 1 >= have || in[i + 1] < 4)) && in[i] != 'R') i++;
      drop(i);
      continue;
    }
    if (more(ms) < 0) return PL_BAD;
  }
}
static int ask(const char *what, const char *url, const char *extra, int wait)      /* the status; 0: no answer */
{
  char q[900];
  int n = fmt(q, sizeof q, "%s %s RTSP/1.0\r\nCSeq: %d\r\nUser-Agent: Dashcam\r\n%s%s%s%s\r\n", what, url, ++cseq, session[0] ? "Session: " : "", session, session[0] ? "\r\n" : "", extra);
  if (pl_send(sock, q, (u32)n)) return 0;
  if (!wait) return 1;
  state = 0;
  if (turn(1, 5000) != 1) return 0;
  LOG("[rtsp] %s: %d", what, state);
  return state;
}

static int sextet(char c) { return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1; }

static int describe(void)                              /* the picture's part of what the camera offers; 0: H.264 */
{
  char name[40];
  const char *v = find(body, "m=video"), *p;
  if (!v) return RTSP_NONE;
  for (p = v + 7; *p == ' '; p++) ;
  while (*p && *p != ' ') p++;                         /* the port */
  while (*p == ' ') p++;
  while (*p && *p != ' ') p++;                         /* RTP/AVP */
  payload = str_int(p, 96);
  char *next = (char *)find(v + 2, "\nm=");
  if (next) next[1] = 0;                               /* the sound's part is not looked at */
  value(v, "a=rtpmap:", name, sizeof name);
  int i = 0, o = 0;
  while (name[i] && name[i] != ' ') i++;
  while (name[i] == ' ') i++;
  while (name[i] && name[i] != '/' && o < 15) rtsp_codec[o++] = name[i++];
  rtsp_codec[o] = 0;
  if (!o) fmt(rtsp_codec, sizeof rtsp_codec, payload == 26 ? "JPEG" : "unknown");
  LOG("[rtsp] the camera offers %s, payload %d", rtsp_codec, payload);
  value(v, "a=control:", control, sizeof control);
  hevc = 0;
  if (rtsp_hevc_ok && (find(rtsp_codec, "H265") || find(rtsp_codec, "HEVC"))) {      /* the parameter sets of the SDP go first */
    static const char *const SETS[] = { "sprop-vps=", "sprop-sps=", "sprop-pps=" };
    hevc = 1;
    for (int k = 0; k < 3; k++) {
      u8 u[256];
      u32 un = 0, acc = 0, bits = 0;
      if (!(p = find(v, SETS[k]))) continue;
      for (p += strlen(SETS[k]); ; p++) {
        int s6 = sextet(*p);
        if (s6 >= 0) { acc = acc << 6 | (u32)s6; bits += 6; if (bits >= 8 && un < sizeof u) { bits -= 8; u[un++] = (u8)(acc >> bits); } continue; }
        if (*p == '=') continue;
        if (un) live_nal(u, un);
        un = acc = bits = 0;
        if (*p != ',') break;
      }
    }
    return 0;
  }
  if (!find(rtsp_codec, "H264")) return RTSP_CODEC;
  if ((p = find(v, "sprop-parameter-sets="))) {
    u8 u[256];
    u32 n = 0, acc = 0, k = 0;
    for (p += 21; ; p++) {
      int s = sextet(*p);
      if (s >= 0) { acc = acc << 6 | (u32)s; k += 6; if (k >= 8 && n < sizeof u) { k -= 8; u[n++] = (u8)(acc >> k); } continue; }
      if (*p == '=') continue;
      if (n) es_unit(u, n);
      n = acc = k = 0;
      if (*p != ',') break;
    }
  }
  return 0;
}

static int talk(u32 ip, const char *path, int port)
{
  char url[400], extra[120], t[160];
  int r;
  fmt(url, sizeof url, "rtsp://%u.%u.%u.%u:%d%s", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255, port, path);
  ask("OPTIONS", url, "", 1);
  r = ask("DESCRIBE", url, "Accept: application/sdp\r\n", 1);
  if (r == 401) return RTSP_PASSWORD;
  if (r != 200) return r ? RTSP_REFUSED : RTSP_NONE;
  value(head, "\nContent-Base:", base, sizeof base);
  if (!base[0]) fmt(base, sizeof base, "%s", url);
  if ((r = describe())) return r;
  if (find(control, "rtsp://") == control) fmt(url, sizeof url, "%s", control);
  else if (!control[0] || control[0] == '*') fmt(url, sizeof url, "%s", base);
  else fmt(url, sizeof url, "%s%s%s", base, base[strlen(base) - 1] == '/' || control[0] == '/' ? "" : "/", control);
  r = ask("SETUP", url, "Transport: RTP/AVP/TCP;unicast;interleaved=0-1\r\n", 1);
  if (r != 200) return r == 461 ? RTSP_NO_TCP : r ? RTSP_REFUSED : RTSP_NONE;
  value(head, "\nTransport:", t, sizeof t);
  if (!find(t, "TCP")) return RTSP_NO_TCP;
  value(head, "\nSession:", session, sizeof session);
  rtsp_playing = 1;                                    /* packets may come before the answer */
  fmt(extra, sizeof extra, "Range: npt=0.000-\r\n");
  r = ask("PLAY", base, extra, 1);
  if (r != 200) return r ? RTSP_REFUSED : RTSP_NONE;
  for (u32 told = pl_ticks(); turn(0, 6000) == 2; ) if (pl_ticks() - told > 20000) { told = pl_ticks(); ask("GET_PARAMETER", base, "", 0); }
  ask("TEARDOWN", base, "", 0);                       /* also at the end: a DR2 gives a recording out again only after it */
  return RTSP_ENDED;
}

int rtsp_run(u32 ip, const char *url)
{
  const char *p = find(url, "://"), *path;
  int port = 554, error = 0;
  p = p ? p + 3 : url;
  for (path = p; *path && *path != '/'; path++) if (*path == ':') port = str_int(path + 1, 554);
  have = 0; cseq = 0; session[0] = base[0] = control[0] = rtsp_codec[0] = 0; part_n = 0; part_ok = seq_known = 0; rtsp_playing = 0;
  if ((sock = pl_connect(ip, port, 2500, &error)) < 0) { LOGE("[rtsp] no connection to port %d, error %d", port, error); return RTSP_NONE; }
  es_reset(rtsp_kind);
  int r = talk(ip, path, port);
  rtsp_playing = 0;
  pl_close(sock);
  LOG("[rtsp] ended: %d, %u pictures", r, es_given);
  return r;
}
