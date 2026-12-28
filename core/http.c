#include "http.h"
#include "pace.h"

int (*volatile net_stop)(void);
u32 http_patience = 8000;

int net_recv(int s, void *p, u32 n, u32 ms)
{
  for (u32 t = pl_ticks(); pl_ticks() - t < ms; ) {
    if (net_stop && net_stop()) return PL_BAD;
    int r = pl_recv(s, p, n, pace_on ? 10 : 100);      /* with a store, pictures go out between */
    if (r != PL_LATER) return r;
  }
  return PL_BAD;
}

int parse_ip(const char *t, u32 *ip)
{
  const char *p = t;
  u32 v = 0;
  for (int i = 0; i < 4; i++) {
    int x = 0, n = 0;
    while (*p >= '0' && *p <= '9' && n < 3) { x = x * 10 + *p++ - '0'; n++; }
    if (!n || x > 255 || (i < 3 && *p++ != '.')) return 0;
    v = v << 8 | (u32)x;
  }
  *ip = v;
  return (int)(p - t);
}

void http_close(http *h) { if (h->s >= 0) pl_close(h->s); h->s = -1; }

static int fill(http *h)                               /* 1: there is something to read */
{
  if (h->at < h->have) return 1;
  int r = net_recv(h->s, h->buf, sizeof h->buf, http_patience);
  h->at = 0; h->have = r > 0 ? (u32)r : 0;
  return r > 0 ? 1 : r;
}
static int line(http *h, char *out, int cap)           /* without its end; PL_BAD: there is none */
{
  int n = 0;
  for (;;) {
    if (fill(h) <= 0) return PL_BAD;
    char c = (char)h->buf[h->at++];
    if (c == '\n') break;
    if (c != '\r' && n < cap - 1) out[n++] = c;
  }
  out[n] = 0;
  return n;
}
static const char *named(const char *l, const char *name)      /* the value of a header line, if it is that one */
{
  for (; *name; l++, name++) if ((*l | 32) != *name) return 0;
  if (*l != ':') return 0;
  for (l++; *l == ' '; l++) ;
  return l;
}
static u32 number(const char **p, u32 base)
{
  u32 v = 0;
  for (;; ++*p) {
    char c = **p;
    u32 d = c >= '0' && c <= '9' ? (u32)(c - '0') : (c | 32) >= 'a' && (c | 32) <= 'f' ? (u32)((c | 32) - 'a' + 10) : 99;
    if (d >= base) return v;
    v = v * base + d;
  }
}

int http_open(http *h, u32 ip, int port, const char *path, u32 from, u32 to)
{
  static const char HEX[] = "0123456789ABCDEF";
  char q[900], l[300];
  int n;
  memset(h, 0, sizeof *h);
  h->s = pl_connect(ip, port, 2500, &h->error);
  if (h->s < 0) return 0;
  n = fmt(q, sizeof q, "GET ");
  for (; *path && n < 600; path++) {
    if ((u8)*path > ' ' && (u8)*path < 127 && *path != '"' && *path != '#') q[n++] = *path;
    else { q[n++] = '%'; q[n++] = HEX[(u8)*path >> 4]; q[n++] = HEX[*path & 15]; }
  }
  n += fmt(q + n, (int)sizeof q - n, " HTTP/1.1\r\nHost: %u.%u.%u.%u\r\nConnection: close\r\nAccept: */*\r\n", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
  if (from || to != TO_THE_END) {
    n += fmt(q + n, (int)sizeof q - n, "Range: bytes=%u-", from);
    if (to != TO_THE_END) n += fmt(q + n, (int)sizeof q - n, "%u", to);
    n += fmt(q + n, (int)sizeof q - n, "\r\n");
  }
  n += fmt(q + n, (int)sizeof q - n, "\r\n");
  if (pl_send(h->s, q, (u32)n) || line(h, l, sizeof l) < 12 || l[0] != 'H' || l[4] != '/') { http_close(h); return 0; }
  h->status = str_int(l + 8 + (l[8] != ' '), 0);
  while ((n = line(h, l, sizeof l)) > 0) {
    const char *v;
    if ((v = named(l, "content-length"))) { h->left = number(&v, 10); h->sized = 1; }
    else if ((v = named(l, "transfer-encoding"))) h->chunked = (*v | 32) == 'c';
    else if ((v = named(l, "content-range"))) {       /* bytes 5-9/20 */
      while (*v && (*v < '0' || *v > '9')) v++;
      h->start = number(&v, 10);
      while (*v && *v != '/') v++;
      if (*v) { v++; h->total = number(&v, 10); }
    }
  }
  if (n < 0) { http_close(h); return h->status = 0; }
  if (h->status == 200) h->total = h->left;
  if (h->chunked) { h->sized = 1; h->left = 0; }
  return h->status;
}

int http_read(http *h, void *to, u32 n)
{
  if (h->s < 0) return PL_BAD;
  if (h->chunked && !h->left) {                        /* the next piece: its length in a line, and the end of the last one before that */
    char l[80];
    const char *p = l;
    int r = line(h, l, sizeof l);
    if (r == 0) r = line(h, l, sizeof l);
    if (r <= 0) return PL_BAD;
    if (!(h->left = number(&p, 16))) { h->chunked = 0; return 0; }
  }
  if (h->sized && !h->left) return 0;
  if (h->sized && n > h->left) n = h->left;
  if (h->at < h->have || n < sizeof h->buf) {
    int r = fill(h);
    if (r <= 0) return h->sized ? PL_BAD : r;
    if (n > h->have - h->at) n = h->have - h->at;
    memcpy(to, h->buf + h->at, n);
    h->at += n;
  } else {
    int r = net_recv(h->s, to, n, 8000);
    if (r <= 0) return h->sized ? PL_BAD : r;
    n = (u32)r;
  }
  if (h->sized) h->left -= n;
  return (int)n;
}

int http_text(u32 ip, int port, const char *path, char *out, int cap)
{
  static http h;                                       /* the camera's thread only */
  int n = 0, r = 0;
  out[0] = 0;
  if (http_open(&h, ip, port, path, 0, TO_THE_END) != 200) { http_close(&h); return PL_BAD; }
  while (n < cap - 1 && (r = http_read(&h, out + n, (u32)(cap - 1 - n))) > 0) n += r;
  http_close(&h);
  out[n] = 0;
  return r < 0 && !n ? PL_BAD : n;
}
