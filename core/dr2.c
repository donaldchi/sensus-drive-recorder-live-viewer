/* dr2.c - see dr2.h. The camera sends JSON objects one after the other, with nothing between them; answers carry the msg_id of the question,
 * and those to 2049 and 2050 also its "type". msg_id 7 is something it says by itself, such as "get_file_complete", or "shutdown" when it has
 * heard nothing for about 25 seconds: after that it answers rval -4 to everything. So something goes to it every 5 seconds, as the phone app does. */
#include "dr2.h"
#include "json.h"
#include "video.h"

static int sock = -1, data = -1, token, sub, dead, busy;
static u32 sent_at, asked_at, cam_ip;
static char in[24 * 1024]; static u32 have;
static char rec[24], why[200], self_[20];
static int last_id;
static u32 patience = 8000;                            /* ms for an answer */

static void fail(const char *f, ...)                   /* what went wrong last, for the page: there is no other way to see it in the car without a USB stick */
{
  va_list ap;
  va_start(ap, f); fmt_v(why, sizeof why, f, ap); va_end(ap);
  LOGE("[dr2] %s", why);
}
char *dr2_why(void) { return why; }
char *dr2_self(void) { return self_; }

int dr2_alive(void) { return sock >= 0 && !dead; }
int dr2_in_sub(void) { return sub; }
char *dr2_rec(void) { return rec; }

static int allowed(int id, const char *p)              /* what may be sent: nothing that changes how or whether the camera records */
{
  static const char *const SET[] = { "rtsp;on", "rtsp;off", "preview_front", "preview_rear" };
  if (id == 2049) { for (int i = 0; i < 4; i++) if (p && str_eq(p, SET[i])) return 1; return 0; }
  return id == 257 || id == 258 || id == 261 || id == 1285 || id == 2050 || id == 2051 || id == 2052 || id == 2054 || id == 2055;
}

static void close_all(void)
{
  if (sock >= 0) pl_close(sock);
  if (data >= 0) pl_close(data);
  sock = data = -1; have = 0; sub = 0; busy = 0;
}

static const char *pick(const char *param, const char *key)      /* param is [{"a":1},{"b":2}] or {"a":1,"b":2} */
{
  if (js_is(param, '{')) return js_get(param, key);
  for (const char *e = js_first(param); e; e = js_next(e)) { const char *v = js_get(e, key); if (v) return v; }
  return 0;
}

static u32 object_end(void)                            /* the length of the first whole object in `in`, after blanks are dropped; 0: none yet */
{
  u32 i = 0, deep = 0;
  while (i < have && in[i] != '{') i++;
  if (i) { have -= i; memmove(in, in + i, have); }
  for (i = 0; i < have; i++) {
    char c = in[i];
    if (c == '"') { for (i++; i < have && in[i] != '"'; i++) if (in[i] == '\\') i++; continue; }
    if (c == '{' || c == '[') deep++;
    else if ((c == '}' || c == ']') && !--deep) return i + 1;
  }
  if (have >= sizeof in - 1) { LOGE("[dr2] an answer larger than %u bytes: dropped", (u32)sizeof in); have = 0; }
  return 0;
}

static void heard(const char *o)                       /* each object that comes, also those that answer something */
{
  const char *p = js_get(o, "param"), *r;
  char t[32];
  if (js_int(js_get(o, "msg_id"), 0) == 7) {
    js_text(js_get(o, "type"), t, sizeof t);
    LOG("[dr2] the camera says: %s", t);
    if (str_eq(t, "shutdown")) { dead = 1; fail("ドラレコがセッションを終了（shutdown、直前の命令 %d）", last_id); }
    return;
  }
  if ((r = pick(p, "rec_status")) && js_text(r, t, sizeof t) > 0) {
    if (!str_eq(t, rec)) LOG("[dr2] rec_status %s", t);
    memcpy(rec, t, sizeof rec);
  }
}

/* one object out of `in` into o; 0: none came within ms */
static int next(char *o, int cap, u32 ms)
{
  for (u32 t = pl_ticks(); ; ) {
    u32 n = object_end();
    if (n) {
      u32 k = n < (u32)cap - 1 ? n : (u32)cap - 1;
      memcpy(o, in, k); o[k] = 0;
      have -= n; memmove(in, in + n, have);
      heard(o);
      return 1;
    }
    u32 gone = pl_ticks() - t;
    if (gone >= ms && ms) return 0;
    int r = pl_recv(sock, in + have, sizeof in - 1 - have, ms ? (ms - gone > 100 ? 100 : ms - gone) : 0);
    if (r == PL_LATER) { if (!ms) return 0; continue; }
    if (r <= 0) { fail("ドラレコが接続を閉じた（直前の命令 %d、%s）", last_id, r ? "エラー" : "相手が切断"); dead = 1; return 0; }
    have += (u32)r;
  }
}

static int send(int id, const char *param, const char *extra)
{
  char q[400];
  int n = fmt(q, sizeof q, "{\"msg_id\":%d,\"token\":%d", id, token);
  if (param) n += fmt(q + n, sizeof q - n, ",\"param\":\"%s\"", param);
  n += fmt(q + n, sizeof q - n, "%s}", extra ? extra : "");
  sent_at = pl_ticks();
  last_id = id;
  if (pl_send(sock, q, (u32)n)) { dead = 1; fail("命令 %d を送れない", id); return 0; }
  if (id != 2051) LOGD("[dr2] >> %s", q);
  return 1;
}

int dr2_ask(int id, const char *param, char *out, int cap)
{
  static char o[8192];
  char type[24] = "", t[24];
  if (!allowed(id, param)) { LOGE("[dr2] %d %s is never sent", id, param ? param : ""); return 0; }
  if (param) for (const char *c = param; *c; c++) if (*c == '"' || *c == '\\') return 0;
  if (!dr2_alive()) return 0;
  if ((id == 2049 || id == 2050) && param) { int i = 0; while (param[i] && param[i] != ';' && i < 23) { type[i] = param[i]; i++; } type[i] = 0; }
  busy = 1;
  const char *extra = id == 261 ? ",\"type\":\"TCP\"" : id == 1285 ? ",\"offset\":0,\"fetch_size\":0" : 0;
  int ok = 0;
  if (send(id, param, extra)) {
    for (u32 t0 = pl_ticks(); pl_ticks() - t0 < patience && !dead; ) {
      if (!next(o, sizeof o, patience - (pl_ticks() - t0))) break;
      if (js_int(js_get(o, "msg_id"), 0) != id) continue;
      if (type[0] && js_text(js_get(o, "type"), t, sizeof t) > 0 && !str_eq(t, type)) continue;
      int rval = js_int(js_get(o, "rval"), 0);
      if (out) fmt(out, cap, "%s", o);
      if (rval) fail("命令 %d %s に rval %d", id, param ? param : "", rval);
      ok = !rval;
      if (rval == -4) dead = 1;                        /* the session is over on the camera's side */
      break;
    }
    if (!ok && !why[0]) fail("命令 %d %s に答えがない", id, param ? param : "");
    else if (!ok) LOG("[dr2] %d %s: no good answer", id, param ? param : "");
  }
  busy = 0;
  return ok;
}

int dr2_status(const char *what, char *out, int cap)
{
  static char a[8192];
  if (!dr2_ask(2050, what, a, sizeof a)) return 0;
  const char *p = js_get(a, "param");
  if (!p) return 0;
  const char *e = p; int deep = 0, n = 0;              /* the param's text, as it is */
  for (; *e; e++) {
    if (*e == '{' || *e == '[') deep++;
    else if ((*e == '}' || *e == ']') && --deep <= 0) { e++; break; }
    else if (!deep && (*e == ',' || *e == '}')) break;
  }
  n = (int)(e - p) < cap - 1 ? (int)(e - p) : cap - 1;
  memcpy(out, p, (u32)n); out[n] = 0;
  return 1;
}

/* 261: the phone app says its own address. Is this unit on the camera's network itself, or behind the car's modem? Only an address of that
 * network is said: another one could make the camera send files to nobody */
static char seen_as[20];                               /* behind the modem: the address the camera sees this unit by, once found */
static void tell_self(void)
{
  if (!memcmp(self_, "192.168.42.", 11)) dr2_ask(261, self_, 0, 0);
  else if (seen_as[0] || (pl_recall(seen_as, sizeof seen_as) > 0 && !memcmp(seen_as, "192.168.42.", 11))) dr2_ask(261, seen_as, 0, 0);
  else LOG("[dr2] 261 left out: %s is not on the camera's network", self_);
}
char *dr2_seen_as(void) { return seen_as; }

int dr2_start(u32 ip, char *model, int cap)
{
  char a[600], self[20];
  int error = 0;
  close_all();
  dead = 0; token = 0; rec[0] = 0; cam_ip = ip; why[0] = 0;
  if ((sock = pl_connect(ip, DR2_PORT, 1500, &error)) < 0) { LOGD("[dr2] no port %d: error %d", DR2_PORT, error); sock = -1; return 0; }
  if (!dr2_ask(257, 0, a, sizeof a)) { close_all(); return 0; }
  token = js_int(js_get(a, "param"), 1);
  if (!dr2_ask(2052, 0, a, sizeof a)) { close_all(); return 0; }
  js_text(pick(js_get(a, "param"), "model"), model, cap);
  u32 me = pl_local_ip(sock);
  fmt(self, sizeof self, "%u.%u.%u.%u", me >> 24, me >> 16 & 255, me >> 8 & 255, me & 255);
  memcpy(self_, self, sizeof self_);
  LOG("[dr2] %s, session %d; this unit is %s to it", model, token, self);
  tell_self();
  asked_at = pl_ticks();
  return 1;
}

int dr2_sub(int on)
{
  if (on == sub) return 1;
  if (!dr2_ask(on ? 2055 : 2054, 0, 0, 0)) return 0;
  sub = on;
  LOG("[dr2] the mode for %s", on ? "files" : "recording");
  if (!on) { char s[400]; if (dr2_status("system", s, sizeof s)) LOG("[dr2] back: %s", s); asked_at = pl_ticks(); }      /* does it record again? */
  return 1;
}

int dr2_file(const char *path, char *out, int cap)
{
  char a[600];
  int error = 0, got = 0;
  if (data < 0 && (data = pl_connect(cam_ip, DR2_DATA, 2500, &error)) < 0) { fail("ポート %d に接続できない（エラー %d）", DR2_DATA, error); data = -1; return -1; }
  tell_self();                                         /* as the phone app does before each file */
  if (!dr2_ask(1285, path, a, sizeof a)) {
    /* In the car the unit is behind its modem (198.18.x.x), and the camera gives no file without the address it sees: that of the modem on its
     * network, which nobody tells us. 261 only says where files go, so the addresses it hands out are tried, the lowest first */
    if (!memcmp(self_, "192.168.42.", 11) || !dr2_alive()) return -1;
    static int next_try = 2;                           /* where the last search stopped: "もう一度つなぐ" goes on from there */
    char t[20];
    int ok = 0, tried = 0, deaf = 0;
    seen_as[0] = 0;
    for (; tried < 253 && !ok && dr2_alive() && deaf < 2; tried++) {
      fmt(t, sizeof t, "192.168.42.%d", next_try);
      LOG("[dr2] trying %s", t);
      send(2051, 0, 0);                                /* the camera ends a session that it thinks is idle */
      patience = 2500;                                 /* 261 is answered at once, when the camera answers at all */
      int said = dr2_ask(261, t, 0, 0);
      patience = 8000;                                 /* 1285 waits for the list to be made: a late answer would leave the camera stuck */
      if (!said) { deaf++; continue; }
      deaf = 0;
      why[0] = 0;
      ok = dr2_ask(1285, path, a, sizeof a);
      if (!ok) next_try = next_try >= 254 ? 2 : next_try + 1;
    }
    patience = 8000;
    if (!ok) { if (dr2_alive()) fail(deaf >= 2 ? "ドラレコが命令に答えなくなった（%s で）" : "1285：192.168.42.2-254 のどれでも受け取れない", t); return -1; }
    memcpy(seen_as, t, sizeof seen_as);
    pl_keep(seen_as);                                  /* the modem keeps its address: next time it is said at once */
    LOG("[dr2] the camera sees this unit as %s", seen_as);
  }
  int size = js_int(js_get(a, "size"), js_int(js_get(a, "rem_size"), 0));
  if (size <= 0) return 0;
  busy = 1;
  for (u32 t = pl_ticks(); got < size && got < cap - 1 && pl_ticks() - t < 15000; ) {
    int r = pl_recv(data, out + got, (u32)((size < cap - 1 ? size : cap - 1) - got), 200);
    if (r == PL_LATER) continue;
    if (r <= 0) { pl_close(data); data = -1; break; }
    got += r;
  }
  busy = 0;
  out[got] = 0;
  LOG("[dr2] %s: %d of %d bytes", path, got, size);
  if (got < size && got < cap - 1) fail("%s を %d / %d バイトしか受け取れない", path, got, size);
  if (size >= cap) LOGE("[dr2] %s is larger than the %d bytes kept", path, cap);
  return got;
}

void dr2_tick(void)
{
  static char o[2048];
  if (sock < 0 || busy || dead) return;
  busy = 1;
  while (next(o, sizeof o, 0)) ;                       /* answers to the ticks, and what it says by itself */
  if (!dead && pl_ticks() - sent_at >= 5000) send(2051, 0, 0);      /* "still here", answered or not: as the phone app does */
  busy = 0;
  if (!dead && !sub && pl_ticks() - asked_at >= 15000) { asked_at = pl_ticks(); char s[400]; dr2_status("system", s, sizeof s); }
}

void dr2_end(void)
{
  if (sock < 0) return;
  if (!dead) {
    if (sub) dr2_sub(0);
    char s[400];
    if (dr2_status("system", s, sizeof s)) LOG("[dr2] at the end: %s", s);
    dr2_ask(258, 0, 0, 0);
  }
  LOG("[dr2] the session ends");
  close_all();
}
