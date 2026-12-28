/* cam.c - dashcams that the app Viidure and its sisters (GoCam! is one: its ID is com.vidure.jhgocam) are made for. There are two kinds. Both give
 * the recordings out on port 80, and the live picture over RTSP.
 *   - GET /app/<command>, answered with JSON. What is known about them comes from people who wrote down what their cameras do: see README.md.
 *   - "numbered": GET /?custom=1&cmd=<number>, answered with XML, as cameras with a Novatek chip do. Made after a Philips 106S.
 *
 * Only questions are sent, with two exceptions: "enterrecorder", with which those apps too say that somebody wants to watch, and "switchcam", when the
 * other lens is asked for. A numbered camera stops recording when it is asked for its list, and starts again by itself only half a minute after the
 * Wi-Fi has gone: so it is told to record right after that. The mode for playback (/app/playback) is left alone, as cameras stop recording in it. */
#include "cam.h"
#include "clip.h"
#include "dr2.h"
#include "live.h"
#include "pace.h"
#include "es.h"
#include "http.h"
#include "json.h"
#include "rtsp.h"
#include "video.h"

#define MOST 1500
#define PAGE 100
typedef struct { char path[120]; char when[16]; int kb; u8 photo, rear, dir; } entry;      /* dir: which of the folders */
static entry list[MOST];
static volatile int listed, more, folder; static int unlisted;      /* unlisted: something else was wanted before the list was complete */
static const char *const FOLDERS[] = { "loop", "emr", "park", "event" };
volatile u32 cam_files_new;

/* how things stand */
static volatile int state, lenses, lens, shown = 1, other_kind, numbered, dr2;
static volatile int live_on, lens_asked, still_lens = -1, first_other; static u32 first_since;      /* the DR2 live: the lens it is asked to show; the lens of the small window's still */      /* dr2: Volvo's DR2, see dr2.h */
static volatile u32 where;                             /* the camera's address; 0: not found */
static u32 saved;                                      /* the one that the user typed */
static char note[600], model[60];                      /* note: Japanese, 3 bytes a letter */
static char live[2][160]; static int lives;

/* what is wanted: a new wish ends what is being done */
static struct { int what, value; } wish;
static volatile u32 wishes; static u32 served;
static void other_lens(void)                          /* while the DR2 is live: the stream stays, the camera is told which lens to send */
{
  int to = lens_asked;
  if (to == lens) return;
  video_keep_still(); still_lens = lens;
  dr2_ask(2049, to ? "preview_rear" : "preview_front", 0, 0);
  LOG("[cam] DR2 live: now the %s lens", to ? "rear" : "front");
  lens = to;
}
static void first_done(void)                         /* the other lens was seen (or not): over to the one that is wanted */
{
  first_other = 0;
  if (live_kept) still_lens = lens;
  else LOG("[cam] DR2 live: no picture of the other lens came");
  lens = lens_asked;
  dr2_ask(2049, lens ? "preview_rear" : "preview_front", 0, 0);
  live_show_at = pl_ticks() + 300;                     /* pictures of the other lens may still be on their way */
}
static int stop(void)
{
  if (dr2) {
    dr2_tick();
    if (live_on && first_other && (live_kept || pl_ticks() - first_since > 5000)) first_done();
    else if (live_on && !first_other && live_hide != 1 && lens_asked != lens) other_lens();
  }
  if (pace_on) pace_service();
  return wishes != served || !shown;
}      /* asked often: the DR2's session is kept alive here */

static void say(int s, const char *f, ...)
{
  char t[sizeof note];
  va_list ap;
  va_start(ap, f); fmt_v(t, sizeof t, f, ap); va_end(ap);
  if (s == CAM_FAILED) video_stop();                   /* the last picture would be on top of the note */
  pl_lock(); memcpy(note, t, sizeof note); state = s; pl_unlock();
  if (t[0]) LOG("[cam] state %d: %s", s, t); else LOG("[cam] state %d", s);
}

void cam_do(int what, int v)
{
  if (what == DO_PAUSE) { clip_pause = v; return; }
  if (what == DO_JUMP && state == CAM_CLIP) { clip_jump = v < 0 ? 0 : v; return; }
  if (what == DO_JUMP) return;
  if (what == DO_LIVE && dr2 && live_on) { lens_asked = v & 1; return; }      /* the other lens: no new stream */
  if (what == DO_SHOWN) { if (shown != v) LOG("[cam] the app is %s", v ? "on the screen" : "not on the screen"); shown = v; return; }
  pl_lock(); wish.what = what; wish.value = v; wishes++; pl_unlock();
}

/* ---- questions ---- */
static char answer[128 * 1024];
static const char *question(const char *what)          /* "info" of the answer; 0: none, or the camera says no */
{
  char path[200];
  fmt(path, sizeof path, "/app/%s", what);
  int n = http_text(where, 80, path, answer, sizeof answer);
  const char *a = answer;
  while (*a && *a != '{') a++;
  if (n <= 0 || js_int(js_get(a, "result"), -1)) { LOG("[cam] %s: %s", what, n <= 0 ? "no answer" : "refused"); return 0; }
  const char *info = js_get(a, "info");
  return info ? info : a;
}

/* the same for a numbered one: the whole answer; 0: none */
static const char *number(int cmd)
{
  char path[40];
  fmt(path, sizeof path, "/?custom=1&cmd=%d", cmd);
  int n = http_text(where, 80, path, answer, sizeof answer);
  if (n <= 0) LOG("[cam] %d: no answer", cmd);
  return n > 0 ? answer : 0;
}
static int must_record, all_listed;                    /* all_listed: a numbered camera's list is here, with all folders */
static void record(void)                               /* whatever else is wanted meanwhile */
{
  net_stop = 0;
  for (int i = 0; i < 3 && must_record; i++) {
    int n = http_text(where, 80, "/?custom=1&cmd=2001&par=1", answer, sizeof answer);
    if (n > 0) must_record = 0; else pl_sleep(400);
  }
  net_stop = stop;
  if (must_record) LOGE("[cam] could not tell the camera to go on recording"); else LOG("[cam] the camera was told to go on recording");
}
static const char *find(const char *t, const char *what)
{
  u32 n = (u32)strlen(what);
  for (; *t; t++) { u32 i = 0; while (i < n && t[i] == what[i]) i++; if (i == n) return t; }
  return 0;
}
static int tag(const char *t, const char *name, char *out, int cap)      /* what is between <name> and the next <: its length */
{
  char open[40];
  int n = 0;
  fmt(open, sizeof open, "<%s>", name);
  out[0] = 0;
  if (!t || !(t = find(t, open))) return 0;
  for (t += strlen(open); *t && *t != '<' && n < cap - 1; t++) out[n++] = *t;
  out[n] = 0;
  return n;
}

static const u32 USUAL[] = { 0xC0A82A01 /* 192.168.42.1: Ambarella, the DR2 */, 0xC0A8A901 /* 192.168.169.1 */, 0xC0A801FE /* .1.254 */, 0xC0A80001 /* .0.1 */, 0xC0A80101 /* .1.1 */, 0xC0A86401 /* .100.1 */, 0xC0A80A01 /* .10.1 */, 0xC0480101 /* 192.72.1.1 */ };

static int is_it(u32 ip)
{
  dr2 = 0;
  if (ip == 0xC0A82A01 || ip == saved) {             /* the DR2 has no web server: its commands are on port 7878 */
    char m[60];
    if (dr2_start(ip, m, sizeof m)) { pl_lock(); memcpy(model, m, sizeof model); pl_unlock(); LOG("[find] a DR2 kind of camera: %s", m); return dr2 = 1; }
    if (stop()) return 0;
  }
  int error = 0, s = pl_connect(ip, 80, 900, &error);
  if (s < 0) {
    LOGD("[find] %u.%u.%u.%u: error %d", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255, error);
    if (ip == 0xC0A86401 && !stop() && (s = pl_connect(ip, 8081, 900, &error)) >= 0) { pl_close(s); other_kind = 1; LOG("[find] a camera of the other kind, with port 8081"); }
    return 0;
  }
  pl_close(s);
  numbered = 0;
  static const char *const ASK[] = { "/app/getproductinfo", "/app/getdeviceattr" };
  for (int i = 0; i < 2 && !stop(); i++) {
    const char *a = answer;
    int n = http_text(ip, 80, ASK[i], answer, sizeof answer);
    while (*a && *a != '{') a++;
    if (n > 0 && js_get(a, "result")) return 1;
  }
  if (!stop() && http_text(ip, 80, "/?custom=1&cmd=3012", answer, sizeof answer) > 0 && find(answer, "<Cmd>3012<")) { LOG("[find] it has numbered commands"); return numbered = 1; }
  LOG("[find] %u.%u.%u.%u has a web server, but not this kind of camera", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
  return 0;
}

static void get_to_know(void)
{
  char v[60];
  const char *i;
  if (!dr2) model[0] = 0;
  lenses = 1; lens = 0; lives = 0; must_record = all_listed = 0;
  if (dr2) {
    static char d[1024];
    live[0][0] = 0;
    if (dr2_status("device", d, sizeof d)) {
      const char *p;
      for (p = js_first(d); p; p = js_next(p)) {
        if (js_get(p, "channel_num")) lenses = js_int(js_get(p, "channel_num"), 1);
        if (js_get(p, "liveview_url")) js_text(js_get(p, "liveview_url"), live[0], sizeof live[0]);
      }
      LOG("[cam] DR2: %s", d);
    }
    if (!live[0][0]) fmt(live[0], sizeof live[0], "rtsp://192.168.42.1/live");
    lives = 1;
    return;
  }
  if (numbered) {
    tag(number(3012), "String", v, sizeof v);          /* Philips-106S-1.1.1.3-202607301436 */
    LOG("[cam] software %s", v);
    for (int k = 1; v[k]; k++) if (v[k] == '-' && v[k + 1] >= '0' && v[k + 1] <= '9' && v[k + 2] == '.') { v[k] = 0; break; }
    pl_lock(); memcpy(model, v, sizeof model); pl_unlock();
    if (!tag(number(2019), "MovieLiveViewLink", live[0], sizeof live[0])) fmt(live[0], sizeof live[0], "rtsp://camera/xxx.mov");      /* its usual name */
    lives = 1;
    LOG("[cam] live at %s", live[0]);
    return;
  }
  if ((i = question("getproductinfo"))) js_text(js_get(i, "model"), v, sizeof v); else v[0] = 0;
  pl_lock(); memcpy(model, v, sizeof model); pl_unlock();
  if ((i = question("getdeviceattr"))) { lenses = js_int(js_get(i, "camnum"), 1); js_text(js_get(i, "softver"), v, sizeof v); LOG("[cam] model %s, software %s, %d lenses", model, v, lenses); }
  if ((i = question("getmediainfo"))) {
    const char *u = js_get(i, "rtsps");
    for (u = js_first(u); u && lives < 2; u = js_next(u)) if (js_text(u, live[lives], sizeof live[0]) > 0) lives++;
    if (!lives && js_text(js_get(i, "rtsp"), live[0], sizeof live[0]) > 0) lives = 1;
    js_text(js_get(i, "transport"), v, sizeof v);
    LOG("[cam] live at %s%s%s, transport %s", lives ? live[0] : "(not said)", lives > 1 ? " and " : "", lives > 1 ? live[1] : "", v);
  }
  if (!lives) { live[0][0] = 0; lives = 1; }           /* the root of port 554, where cameras have it that do not say */
}

static void find_it(void)
{
  if (state != CAM_LOOKING) say(CAM_LOOKING, "");
  where = 0;
  other_kind = 0;
  for (int i = -1; i < (int)(sizeof USUAL / sizeof *USUAL) && !stop(); i++) {
    u32 ip = i < 0 ? saved : USUAL[i];
    if (!ip || (i >= 0 && ip == saved) || !is_it(ip)) continue;
    if (stop()) return;
    LOG("[find] the camera is at %u.%u.%u.%u", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
    where = ip;
    get_to_know();
    say(CAM_READY, "");
    if (!stop()) { pl_lock(); if (wishes == served) { wish.what = DO_FOLDER; wish.value = 0; wishes++; } pl_unlock(); }
    return;
  }
  if (!stop() && other_kind) say(CAM_LOOKING, "ドラレコは見つかりましたが、このアプリが知らない通信方式です。");
}

/* ---- the recordings ---- */
static int digits(const char *p) { int n = 0; while (p[n] >= '0' && p[n] <= '9') n++; return n; }
static void when_of(entry *e, const char *said)        /* 20261228143000: from the file's name, which has the time that is in the picture; else as listed */
{
  char t[40];
  int o = 0;
  const char *name = e->path;
  for (const char *p = name; *p; p++) if (*p == '/') name = p + 1;
  for (const char *p = name; *p && !o; p += digits(p) ? digits(p) : 1) {
    int d = digits(p);
    if (d < 8 || p[0] != '2' || p[1] != '0') continue;
    while (*p && o < 14 && (digits(p) || *p == '_' || *p == '-')) { if (digits(p)) t[o++] = *p; p++; }
    if (o < 12) o = 0; else break;
  }
  while (o && o < 14) t[o++] = '0';
  t[o] = 0;
  if (!o && said) { js_text(said, t, sizeof t); if (digits(t) != 14) t[0] = 0; }
  memcpy(e->when, t, 14); e->when[t[0] ? 14 : 0] = 0;
}
static int has(const char *t, const char *what)        /* what: small letters */
{
  for (; *t; t++) { int i = 0; while (what[i] && (t[i] >= 'A' && t[i] <= 'Z' ? t[i] + 32 : t[i]) == what[i]) i++; if (!what[i]) return 1; }
  return 0;
}
static int rear(const char *p)                         /* Video_rear/, video_back/, or a name that ends in _R or _B */
{
  u32 dot = (u32)strlen(p);
  while (dot && p[dot] != '.' && p[dot] != '/') dot--;
  if (has(p, "rear") || has(p, "back")) return 1;
  return dot > 2 && p[dot] == '.' && p[dot - 2] == '_' && ((p[dot - 1] | 32) == 'r' || (p[dot - 1] | 32) == 'b');
}
static int add(const char *f)                          /* 1: added */
{
  entry *e = &list[listed];
  memset(e, 0, sizeof *e);
  if (js_text(js_get(f, "name"), e->path, sizeof e->path) <= 0 || !has(e->path, "/")) {
    char p[120];
    if (js_text(js_get(f, "path"), p, sizeof p) > 0) memcpy(e->path, p, sizeof p);
  }
  if (!e->path[0] || strlen(e->path) >= sizeof e->path - 1) return 0;
  for (int i = 0; i < listed; i++) if (str_eq(list[i].path, e->path)) return 0;      /* one has been recorded since the last page */
  e->kb = js_int(js_get(f, "size"), 0);
  e->photo = has(e->path, ".jp");
  e->rear = (u8)rear(e->path);
  e->dir = (u8)folder;
  when_of(e, js_get(f, "createtimestr"));
  return 1;
}

static void sort_list(void)                            /* the newest first, whatever the camera's order is */
{
  for (int a = 1; a < listed; a++) {
    static entry one;
    int b = a;
    if (memcmp(list[a - 1].when, list[a].when, 14) >= 0) continue;
    pl_lock();
    for (one = list[a]; b && memcmp(list[b - 1].when, one.when, 14) < 0; b--) list[b] = list[b - 1];
    list[b] = one;
    pl_unlock();
  }
}

static void add_numbered(const char *f)                /* one <File> */
{
  char p[120], t[40];
  int o = 0, photo;
  if (!tag(f, "FPATH", p, sizeof p) || strlen(p) >= sizeof p - 1) return;
  for (char *c = p; *c; c++) if (*c == '\\') *c = '/';
  const char *kind = p + strlen(p);
  while (kind > p && *kind != '.' && *kind != '/') kind--;
  photo = has(kind, ".jp");
  if (!photo && !has(kind, ".mp4") && !has(kind, ".mov") && !has(kind, ".ts") && !has(kind, ".avi")) return;
  entry *e = &list[listed];
  memset(e, 0, sizeof *e);
  memcpy(e->path, p, sizeof p);
  e->photo = (u8)photo;
  e->dir = photo ? 3 : has(p, "park") ? 2 : has(p, "event") || has(p, "emr") || has(p, "/ro/") ? 1 : 0;
  e->rear = (u8)rear(p);
  tag(f, "SIZE", t, sizeof t); e->kb = str_int(t, 0) / 1024;
  tag(f, "TIME", t, sizeof t);                         /* 2026/12/28 13:16:54 */
  for (const char *c = t; *c && o < 14; c++) if (*c >= '0' && *c <= '9') e->when[o++] = *c;
  if (o < 14) when_of(e, 0);
  listed++;
}
static int list_numbered(void)                         /* the camera has one list for everything: 330 bytes for each file, so it is read piece by piece */
{
  static http h;
  static char t[4096];
  int n = 0, r = 0, came = 0;
  http_patience = 15000;                               /* it looks through its card first */
  net_stop = 0;                                        /* to break it off would only mean to ask again */
  must_record = 1;
  if (http_open(&h, where, 80, "/?custom=1&cmd=3015", 0, TO_THE_END) != 200) came = -1;
  else while (listed < MOST && (r = http_read(&h, t + n, (u32)((int)sizeof t - 1 - n))) > 0) {
    char *b = t, *e;
    t[n += r] = 0;
    for (; (e = (char *)find(b, "</File>")); b = e + 7) { *e = 0; came++; pl_lock(); if (listed < MOST) add_numbered(b); pl_unlock(); }
    n -= (int)(b - t);
    if (n >= (int)sizeof t - 1) n = 0; else memmove(t, b, (u32)n);
  }
  http_close(&h);
  http_patience = 8000;
  record();
  if (r < 0) LOG("[cam] the list broke off after %d files", came);
  return r < 0 && !came ? -1 : came;
}

/* the DR2 has one list, /tmp/FL0/list.txt, of lines such as C:\cont_rec\REC_2026_12_28_17_42_21_F.MP4; it is read in the mode for files, in
 * which the DR2 does not record (rec_status "stopped", seen in the car): so it goes back to the usual mode at once. Right after 2054 the DR2
 * ends the session; the list stays, and a recording gets a new one */
static int resting;                                    /* the DR2's session has ended, the list is kept: a new session for the next recording */
static void add_dr2(const char *p)                     /* one recording, by its path for RTSP: /tmp/SD0/cont_rec/REC_2026_12_28_17_42_21_F.MP4 */
{
  if (listed >= MOST || strlen(p) >= sizeof list[0].path) return;
  pl_lock();
  entry *x = &list[listed];
  memset(x, 0, sizeof *x);
  memcpy(x->path, p, strlen(p) + 1);
  x->photo = (u8)has(p, ".jp");
  x->rear = (u8)rear(p);
  x->dir = (u8)(has(p, "park") ? 2 : has(p, "evt") || has(p, "event") || has(p, "manual") || has(p, "sos") ? 1 : 0);
  int o = 0;
  const char *name = p;
  for (const char *c = p; *c; c++) if (*c == '/') name = c + 1;
  for (const char *c = name; *c && o < 14; c++) if (*c >= '0' && *c <= '9') x->when[o++] = *c;      /* REC_2026_12_28_17_42_21: 20261228174221 */
  if (o < 14) x->when[0] = 0; else x->when[14] = 0;
  listed++;
  pl_unlock();
}
static int key_of(const char *e, char *name, int cap)  /* LS gives [{"name":"date"}, ...] or ["name", ...] */
{
  int k = 0;
  if (!js_is(e, '{')) return js_text(e, name, cap) > 0;
  const char *c = e + 1;
  while (*c == ' ') c++;
  if (*c++ != '"') return 0;
  while (*c && *c != '"' && k < cap - 1) name[k++] = *c++;
  name[k] = 0;
  return k > 0;
}
static int ls_folder(const char *dir)                  /* its recordings into the list: how many; -1: no answer */
{
  static char a[96 * 1024];
  char path[60], name[100], p[160];
  int came = 0;
  fmt(path, sizeof path, "/tmp/SD0/%s", dir);
  if (!dr2_ls(path, a, sizeof a)) return -1;
  for (const char *e = js_first(js_get(a, "listing")); e; e = js_next(e)) {
    if (!key_of(e, name, sizeof name) || (!has(name, ".mp4") && !has(name, ".jpg"))) continue;
    fmt(p, sizeof p, "%s/%s", path, name);
    add_dr2(p);
    came++;
  }
  LOG("[cam] DR2 %s: %d", dir, came);
  return came;
}
static int ls_dr2(void)                                /* the list by 1282 (LS), without the mode for files: -1: the DR2 has no such command */
{
  static char s[8192];
  char dirs[8][40], name[100];
  int n = 0, came = 0, any = 0;
  if (dr2_ls("/tmp/SD0", s, sizeof s))                 /* every folder whose name says recordings: cont_rec, and those of events and parking */
    for (const char *e = js_first(js_get(s, "listing")); e && n < 8; e = js_next(e)) {
      if (!key_of(e, name, sizeof name)) continue;
      int k = (int)strlen(name);
      if (k && name[k - 1] == '/') name[--k] = 0;
      if (k && k < 40 && !has(name, ".") && (has(name, "rec") || has(name, "evt") || has(name, "event") || has(name, "park"))) memcpy(dirs[n++], name, (u32)k + 1);
    }
  if (!n) { memcpy(dirs[0], "cont_rec", 9); n = 1; }
  for (int i = 0; i < n; i++) { int c = ls_folder(dirs[i]); if (c >= 0) { any = 1; came += c; } }
  return any ? came : -1;
}

static int list_dr2(void)
{
  static char t[96 * 1024], s[400];
  int n, came = 0;
  if (memcmp(dr2_self(), "192.168.42.", 11) && (came = ls_dr2()) >= 0) return came;      /* behind the car's modem no file comes on port 8787 */
  if (!dr2_sub(1)) return -1;
  if (dr2_status("system", s, sizeof s)) LOG("[cam] DR2 in the mode for files: %s", s);
  if (dr2_status("filelist;33", s, sizeof s)) LOG("[cam] DR2 says %s", s);
  n = dr2_file("/tmp/FL0/list.txt", t, sizeof t);
  if (dr2_alive()) dr2_sub(0);
  if (n < 0) return -1;
  for (char *l = t, *e; *l && listed < MOST; l = e) {
    for (e = l; *e && *e != '\n' && *e != '\r'; e++) ;
    if (*e) *e++ = 0;
    while (*l == ' ') l++;
    if (!*l) continue;
    came++;
    char p[120];
    const char *rest = l[1] == ':' && l[2] == '\\' ? l + 3 : l;
    if (fmt(p, sizeof p, "/tmp/SD0/%s", rest) >= (int)sizeof p - 1) continue;
    for (char *c = p; *c; c++) if (*c == '\\') *c = '/';
    add_dr2(p);
  }
  return came;
}

static void show_list(int from)
{
  char ask[90];
  unlisted = 1;
  if (!from) { pl_lock(); listed = 0; more = 0; cam_files_new++; pl_unlock(); }
  say(CAM_OPENING, "");
  if (dr2) {
    int all = list_dr2();
    all_listed = all >= 0;
    unlisted = 0;
    if (all < 0) { cam_files_new++; say(CAM_READY, "ドラレコから録画の一覧を受け取れませんでした。\n理由：%s\nSensus の IP：%s", dr2_why()[0] ? dr2_why() : "不明", dr2_self()); return; }
    sort_list();
    LOG("[cam] DR2: %d files, %d listed", all, listed);
    cam_files_new++;
    say(CAM_READY, "");
    return;
  }
  if (numbered) {
    int all = list_numbered();
    all_listed = all >= 0;
    unlisted = 0;
    if (all < 0) { cam_files_new++; say(CAM_READY, "ドラレコが録画の一覧を返しません。SD カードは入っていますか？"); return; }
    sort_list();
    LOG("[cam] %d files, %d listed", all, listed);
    cam_files_new++;
    say(CAM_READY, "");
    return;
  }
  fmt(ask, sizeof ask, "getfilelist?folder=%s&start=%d&end=%d", FOLDERS[folder], from, from + PAGE - 1);
  const char *i = question(ask), *part, *f;
  int came = 0;
  if (stop()) return;
  unlisted = 0;
  if (!i) { more = 0; cam_files_new++; say(CAM_READY, folder || from ? "" : "ドラレコが録画の一覧を返しません。SD カードは入っていますか？"); return; }
  part = js_is(i, '[') ? js_first(i) : i;              /* [{"folder":..,"files":[..]}], or without the list around it */
  for (; part; part = js_is(i, '[') ? js_next(part) : 0)
    for (f = js_first(js_get(part, "files")); f; f = js_next(f)) {
      came++;
      if (listed >= MOST) break;
      pl_lock(); if (add(f)) listed++; pl_unlock();
    }
  sort_list();
  more = came >= PAGE && listed < MOST ? from + PAGE : 0;
  LOG("[cam] folder %s from %d: %d came, %d listed", FOLDERS[folder], from, came, listed);
  cam_files_new++;
  say(CAM_READY, "");
}

/* ---- to watch ---- */
static int again(int ms) { for (; ms > 0 && !stop(); ms -= 50) pl_sleep(50); return !stop(); }

static void watch(void)
{
  int fails = 0, asked_lens = lens;
  say(CAM_OPENING, "");
  if (dr2) {                                           /* the DR2 sends H.265 live, which the car's decoder does not take: it is decoded on the processor (live.c) */
    if (resting || !dr2_alive()) {
      char m[60];
      if (!dr2_start(where, m, sizeof m)) { say(CAM_FAILED, "ドラレコにつなげませんでした。\n理由：%s", dr2_why()[0] ? dr2_why() : "不明"); return; }
      resting = 0;
    }
    dr2_sub(0);
    first_other = lenses > 1;                           /* the small window has the other lens from the start */
    live_hide = first_other ? 2 : 0; live_kept = 0; live_show_at = 0; first_since = pl_ticks();
    dr2_ask(2049, asked_lens ^ first_other ? "preview_rear" : "preview_front", 0, 0);
    dr2_ask(2049, "rtsp;on", 0, 0);
    if (!live_start()) { dr2_ask(2049, "rtsp;off", 0, 0); say(CAM_FAILED, "ライブ映像の解読を始められません（メモリ不足）。"); return; }
    dr2_live(1); rtsp_hevc_ok = 1; es_given = 0; lens = asked_lens ^ first_other; lens_asked = asked_lens; live_on = 1;
    int r = rtsp_run(where, live[0]);
    rtsp_hevc_ok = 0; dr2_live(0); live_on = 0; still_lens = -1; video_drop_still();
    int cam_rear = lens;                               /* the lens that the camera sends now */
    if (first_other) { first_other = 0; lens = lens_asked; }
    live_hide = 0;
    asked_lens = lens;
    u32 shown_n = live_pictures;
    live_stop();
    if (dr2_alive()) { dr2_ask(2049, "rtsp;off", 0, 0); if (cam_rear) dr2_ask(2049, "preview_front", 0, 0); }
    LOG("[cam] DR2 live ended: %d, %u pictures", r, shown_n);
    if (wishes != served || !shown) return;
    say(CAM_FAILED, r == RTSP_CODEC ? "ライブ映像は %s で届き、このアプリでは解読できません。" : shown_n ? "ライブ映像が途切れました。" : "ライブ映像が届きません。", rtsp_codec);
    return;
  }
  if (lives < 2 && lenses > 1) { char q[60]; fmt(q, sizeof q, "setparamvalue?param=switchcam&value=%d", asked_lens); question(q); }
  while (!stop()) {
    if (!numbered) question("enterrecorder");
    else if (fails || must_record) { must_record = 1; record(); }      /* it sends no more than a few pictures while it does not record */
    if (stop()) break;
    int r = rtsp_run(where, live[lives > 1 ? asked_lens : 0]);
    if (stop()) break;
    if (video_failed) { say(CAM_FAILED, "車のデコーダーがこの映像を受け付けません。"); return; }
    if (r == RTSP_CODEC) { say(CAM_FAILED, "ライブ映像は %s です。車で表示できるのは H.264 だけです。", rtsp_codec); return; }
    if (r == RTSP_PASSWORD) { say(CAM_FAILED, "ライブ映像にパスワードが必要です。"); return; }
    if (r == RTSP_NO_TCP) { say(CAM_FAILED, "ドラレコがこのアプリの知らない方式（UDP）で映像を送っています。"); return; }
    if (es_given > 50) fails = 0;
    if (++fails > 4) { say(CAM_FAILED, "ライブ映像が届きません。"); return; }
    say(CAM_OPENING, "");
    if (!again(700)) break;
  }
}

/* a DR2 recording comes over RTSP, as fast as it plays: no jumps, no pause. It is asked for in the mode for files, as the phone app does, and the
 * camera gives the same one only once in a row: so it ends with TEARDOWN */
/* The pictures come through the car's modem in bunches, about once a second (seen in the car): they are kept in a store (pace.c) and go to
 * the decoder at an even pace, about a second behind */
static int keep(const u8 *au, u32 n) { return pace_put(au, n, rtsp_stamp); }
static int run_paced(const char *url)
{
  pace_start(); es_keep = keep; rtsp_kind = ES_FILE;
  int r = rtsp_run(where, url);
  es_keep = 0; rtsp_kind = ES_LIVE;
  pace_end();
  while (pace_left() && wishes == served && shown) { pace_service(); pl_sleep(5); }
  pace_stop();
  return r;
}
static void play_dr2(const char *path)
{
  static char url[160];
  fmt(url, sizeof url, "rtsp://%u.%u.%u.%u%s", where >> 24, where >> 16 & 255, where >> 8 & 255, where & 255, path);
  clip_pause = 0; clip_begun = 0; clip_pos = 0; clip_len = 0;
  say(CAM_CLIP, "");
  if (resting || !dr2_alive()) {
    char m[60];
    LOG("[cam] DR2: a new session for the recording");
    if (!dr2_start(where, m, sizeof m)) { say(CAM_FAILED, "ドラレコにつなげませんでした。\n理由：%s", dr2_why()[0] ? dr2_why() : "不明"); return; }
    resting = 0;
  }
  /* the DR2 does not record in the mode for files: first without it. If it gives no recording so, the mode for files, and that is kept in mind */
  static int needs_sub;
  int r = RTSP_NONE;
  es_given = 0;                                        /* of this recording only */
  if (!needs_sub) {
    r = run_paced(url);
    LOG("[cam] DR2: a recording in the usual mode: %d, %u pictures", r, es_given);
    if ((r == RTSP_REFUSED || r == RTSP_NONE) && !es_given) needs_sub = 1;
  }
  if (needs_sub && !es_given && wishes == served && shown) {
    if (!dr2_alive()) { char m[60]; if (!dr2_start(where, m, sizeof m)) { say(CAM_FAILED, "ドラレコにつなげませんでした。\n理由：%s", dr2_why()[0] ? dr2_why() : "不明"); return; } }
    if (!dr2_sub(1)) { say(CAM_FAILED, "ドラレコが再生の準備に応じませんでした。\n理由：%s", dr2_why()[0] ? dr2_why() : "不明"); return; }
    r = run_paced(url);
  }
  if (dr2_alive()) dr2_sub(0);                         /* it records again at once */
  if (wishes != served || !shown) return;
  if (video_failed) say(CAM_FAILED, "この録画（%d x %d）は車のデコーダーで再生できません。", es_w, es_h);
  else if (r == RTSP_CODEC) say(CAM_FAILED, "この録画は %s で、車では H.264 しか再生できません。", rtsp_codec);
  else if (r == RTSP_REFUSED) say(CAM_FAILED, "ドラレコがこの録画を送りませんでした。続けて同じ録画は再生できないことがあります。別の録画を選んでから、もう一度お試しください。");
  else if (r == RTSP_NO_TCP) say(CAM_FAILED, "ドラレコが TCP での送信に応じませんでした。");
  else if (r < 0 || !es_given) say(CAM_FAILED, "録画が届きません。ドラレコの電源は入っていますか？");
  else say(CAM_ENDED, "");
}

static void play(int n)
{
  static char path[130];
  int r, at = 0;
  if (n < 0) return;
  for (r = 0; r < listed; r++) if (list[r].dir == folder && !n--) break;      /* n counts those of the folder */
  if (r == listed) return;
  n = r;
  if (dr2) { play_dr2(list[n].path); return; }
  fmt(path, sizeof path, "%s%s", list[n].path[0] == '/' ? "" : "/", list[n].path);
  clip_pause = 0; clip_begun = 0; clip_pos = 0; clip_len = 0;
  say(CAM_CLIP, "");
  for (;;) {
    r = clip_run(where, path, at);
    if (r == CLIP_MISSING && !memcmp(path, "/mnt/", 5)) {      /* some name a file as it is in the camera, and give it out from the card on */
      int i = 5;
      while (path[i] && path[i] != '/') i++;
      if (path[i]) { memmove(path, path + i, strlen(path + i) + 1); continue; }
    }
    if (r == CLIP_MISSING && path[2] == ':' && path[3] == '/') { memmove(path, path + 3, strlen(path + 3) + 1); continue; }      /* and numbered ones without the drive */
    if (shown || wishes != served) break;
    at = clip_pos; clip_pause = 1;                     /* the app was put away: goes on from here, when it is back and the user says so */
    video_stop();
    while (!shown && wishes == served) pl_sleep(100);
    if (wishes != served) break;
  }
  if (wishes != served) return;
  if (video_failed) say(CAM_FAILED, "この録画（%d x %d）は車のデコーダーで再生できません。", es_w, es_h);
  else if (r == CLIP_ENDED) say(CAM_ENDED, "");
  else if (r == CLIP_CODEC) say(CAM_FAILED, "この録画は %s で、車では H.264 しか再生できません。", clip_codec);
  else if (r == CLIP_KIND) say(CAM_FAILED, "この録画を読めません。まだ書き込み中かもしれません。");
  else if (r == CLIP_MISSING) say(CAM_FAILED, "この録画はもうドラレコにありません。");
  else say(CAM_FAILED, "録画が届きません。ドラレコの電源は入っていますか？");
}

static void worker(void)
{
  u32 seen = pl_ticks();
  char t[20];
  int fails = 0;
  if (pl_load(t, sizeof t)) parse_ip(t, &saved);
  net_stop = stop;
  u32 hidden = 0, touched = pl_ticks();                /* touched: the last tap */
  int halted = 0;                                      /* a DR2 session broke: wait for "もう一度つなぐ" */
  for (;;) {
    int what = 0, v = 0;
    if (!shown) {                                      /* a DR2 goes back to how it was when the app is put away: it is found again when it comes back */
      if (!hidden) hidden = pl_ticks();
      if (dr2 && where && pl_ticks() - hidden > 1500) { video_stop(); dr2_end(); where = 0; resting = 0; pl_lock(); listed = more = 0; cam_files_new++; pl_unlock(); say(CAM_LOOKING, ""); }
      else if (dr2 && where) dr2_tick();
      pl_sleep(100);
      continue;
    }
    hidden = 0;
    if (dr2 && where && !resting && !dr2_alive() && listed) {      /* the list is here: it stays, and a recording asks for a new session */
      LOG("[cam] DR2: the session has ended (%s); the list stays", dr2_why());
      dr2_end(); resting = 1;
      if (state == CAM_OPENING) say(CAM_READY, "");
    }
    if (dr2 && where && !resting && !dr2_alive()) {    /* not again by itself: the camera says each new session aloud, and each may close a recording file */
      dr2_end(); where = 0; halted = 1; pl_lock(); listed = more = 0; cam_files_new++; pl_unlock();
      say(CAM_LOOKING, "ドラレコとの接続が切れました。\n理由：%s\nSensus の IP：%s（ドラレコから見て %s）", dr2_why()[0] ? dr2_why() : "不明", dr2_self(), dr2_seen_as()[0] ? dr2_seen_as() : "?");
    }
    pl_lock();
    if (wishes != served) { what = wish.what; v = wish.value; served = wishes; }
    pl_unlock();
    if (what) { video_stop(); fails = 0; }
    if (what == DO_FIND || what == DO_ADDRESS) {
      halted = 0; resting = 0;
      if (dr2) dr2_end();
      if (what == DO_ADDRESS) {
        saved = (u32)v;
        fmt(t, sizeof t, "%u.%u.%u.%u", saved >> 24, saved >> 16 & 255, saved >> 8 & 255, saved & 255);
        pl_save(saved ? t : "");
      }
      where = 0; pl_lock(); listed = more = 0; cam_files_new++; pl_unlock();
      say(CAM_LOOKING, "");
    }
    if (!where) { if (halted) { pl_sleep(100); continue; } find_it(); if (!where) again(1500); seen = pl_ticks(); continue; }
    if (what == DO_LIVE) {
      for (lens = v & 1; ; ) {
        watch();
        if (shown || wishes != served) break;          /* the app was put away: the picture comes back with it */
        video_stop();
        while (!shown && wishes == served) pl_sleep(100);
      }
    }
    else if (what == DO_CLIP) play(v);
    else if (what == DO_STOP) say(CAM_READY, "");          /* a DR2 stays in the mode for files while its list is looked at */
    else if (what == DO_FOLDER) { int same = folder == (v & 3); folder = v & 3; if ((numbered || dr2) && all_listed && !same) { cam_files_new++; say(CAM_READY, ""); } else show_list(0); }
    else if (what == DO_MORE && more) show_list(more);
    else if (state == CAM_READY && unlisted) show_list(0);
    else if (dr2 && !resting && dr2_in_sub() && state != CAM_CLIP && pl_ticks() - touched > 120000) {      /* two minutes without a tap: it records as usual again */
      LOG("[cam] DR2: nothing for two minutes, back to the usual mode");
      dr2_end(); resting = 1;
    }
    else if ((state == CAM_READY || state == CAM_FAILED || state == CAM_ENDED) && pl_ticks() - seen > 8000) {      /* still there? */
      if (dr2 ? resting || dr2_alive() : numbered ? number(3016) != 0 : question("getdeviceattr") != 0) fails = 0;
      else if (!stop() && ++fails >= 3) { fails = 0; video_stop(); where = 0; pl_lock(); listed = more = 0; cam_files_new++; pl_unlock(); say(CAM_LOOKING, "ドラレコが見つからなくなりました。"); }
      seen = pl_ticks();
    }
    else { if (dr2) dr2_tick(); pl_sleep(50); }
    if (what) seen = touched = pl_ticks();
  }
}

/* ---- for the page ---- */
static int quoted(char *o, int cap, const char *t)
{
  int n = 0;
  if (cap < 4) return 0;
  o[n++] = '"';
  for (; *t && n < cap - 4; t++) {
    if (*t == '\n') { o[n++] = '\\'; o[n++] = 'n'; continue; }      /* the notes have lines */
    if (*t == '"' || *t == '\\') o[n++] = '\\';
    o[n++] = (u8)*t < 32 ? ' ' : *t;
  }
  o[n++] = '"'; o[n] = 0;
  return n;
}
int cam_status(char *o, int cap)
{
  int n, s;
  pl_lock();
  s = state == CAM_OPENING && rtsp_playing && es_given ? CAM_LIVE : state;
  n = fmt(o, cap, "{\"state\":%d,\"numbered\":%d,\"dr2\":%d,\"rec\":\"%s\",\"ip\":\"", s, numbered, dr2, dr2 ? dr2_rec() : "");
  if (where) n += fmt(o + n, cap - n, "%u.%u.%u.%u", where >> 24, where >> 16 & 255, where >> 8 & 255, where & 255);
  n += fmt(o + n, cap - n, "\",\"lenses\":%d,\"lens\":%d,\"still\":%d,\"folder\":%d,\"more\":%d,\"begun\":%d,\"paused\":%d,\"pos\":%d,\"len\":%d,\"w\":%d,\"h\":%d,\"model\":", lenses, first_other ? lens_asked : lens, still_lens, folder, more, clip_begun, clip_pause, clip_pos / 1000, clip_len / 1000, es_w, es_h);
  n += quoted(o + n, cap - n, model);
  n += fmt(o + n, cap - n, ",\"note\":");
  n += quoted(o + n, cap - n, note);
  n += fmt(o + n, cap - n, "}");
  pl_unlock();
  return n;
}
int cam_files(char *o, int cap)
{
  int n = fmt(o, cap, "[");
  pl_lock();
  for (int i = 0; i < listed && n < cap - 300; i++) {
    const entry *e = &list[i];
    if (e->dir != folder) continue;
    n += fmt(o + n, cap - n, n > 1 ? ",[" : "[");
    n += quoted(o + n, cap - n, e->path);
    n += fmt(o + n, cap - n, ",\"%s\",%d,%d,%d]", e->when, e->kb, e->photo, e->rear);
  }
  pl_unlock();
  n += fmt(o + n, cap - n, "]");
  return n;
}

void cam_start(void) { pl_thread(worker); }
