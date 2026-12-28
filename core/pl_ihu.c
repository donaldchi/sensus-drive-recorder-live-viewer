/* pl_ihu.c - sockets, files and the firewall of the unit (Windows CE 7). Every system function outside coredll is looked up while running, so that
 * a missing one gives a line in the log and not a program that does not start. */
#include "internal.h"
#include "pl.h"

typedef struct { u16 family, port; u32 ip; u8 zero[8]; } address;
typedef struct { u32 n; u32 s[64]; } sockets;
typedef struct { int s, us; } span;
static struct {
  int (*start)(WORD, void *); int (*error)(void); u32 (*socket)(int, int, int); int (*connect)(u32, const void *, int); int (*send)(u32, const void *, int, int);
  int (*recv)(u32, void *, int, int); int (*close)(u32); int (*select)(int, sockets *, sockets *, sockets *, const span *); int (*ioctl)(u32, long, u32 *); int (*option)(u32, int, int, void *, int *);
  int (*name)(u32, void *, int *);
} ws;
static int ws_state;                                   /* 0 not begun, 1 there, -1 it cannot be had */
static lock lk;

u32 pl_ticks(void) { return GetTickCount(); }
void pl_sleep(u32 ms) { Sleep(ms); }
void pl_lock(void) { lock_in(&lk); }
void pl_unlock(void) { lock_out(&lk); }
void *pl_alloc(u32 n) { return ihu_alloc(n); }
void pl_free(void *p) { ihu_free(p); }
static void (*thread_fn)(void);
static DWORD thread_go(void *unused) { (void)unused; touch_stack(16); thread_fn(); return 0; }
void pl_thread(void (*fn)(void)) { lock_init(&lk); thread_fn = fn; thread_start("camera", thread_go, 0, 256 * 1024, 250); }

/* ---- the firewall ----
 * The unit refuses a connection that no rule permits (error 10013). A rule of our own permits it: for one port of the other side, as a hard
 * permit (flag 8), which a block elsewhere does not overrule. The rules last as long as the session is open, so they end with the program.
 * The structures are those of fwpmtypes.h, 32 bits. */
typedef struct { u32 a; u16 b, c; u8 d[8]; } guid;
typedef struct { u32 type; union { u32 n; const void *p; } v; } fw_value;      /* 1: 8 bits, 2: 16 bits, 4: 64 bits, by address */
typedef struct { guid field; u32 match; fw_value value; } fw_condition;
typedef struct {
  guid key; const wchar_t *name, *text; u32 flags; const void *provider; u32 data[2]; guid layer, sublayer; fw_value weight; u32 conditions; fw_condition *condition;
  u32 action; guid callout; u32 pad, context[4]; void *reserved; u32 pad2, id[2]; fw_value effective;
} fw_filter;
typedef struct { guid key; const wchar_t *name, *text; u32 flags; const void *provider; u32 data[2]; u16 weight, pad; } fw_sublayer;
typedef struct { guid key; const wchar_t *name, *text; u32 flags, wait, process; const void *sid; const wchar_t *user; int kernel; } fw_session;
typedef char fw_check[sizeof(fw_condition) == 28 && sizeof(fw_filter) == 152 && sizeof(fw_sublayer) == 44 && sizeof(fw_session) == 48
                      && __builtin_offsetof(fw_filter, weight) == 72 && __builtin_offsetof(fw_filter, action) == 88 && __builtin_offsetof(fw_filter, id) == 136 ? 1 : -1];
static const guid CONNECT_V4 = { 0xC38D57D1, 0x05A7, 0x4C33, { 0x90, 0x4F, 0x7F, 0xBC, 0xEE, 0xE6, 0x0E, 0x82 } };
static const guid PROTOCOL = { 0x3971EF2B, 0x623E, 0x4F9A, { 0x8C, 0xB1, 0x6E, 0x79, 0xB8, 0x06, 0xB9, 0xA7 } };
static const guid REMOTE_PORT = { 0xC35A604D, 0xD22B, 0x4E1A, { 0x91, 0xB4, 0x68, 0xF6, 0x74, 0xEE, 0x67, 0x4B } };
static const guid OURS = { 0x7D0C5A3E, 0x91B4, 0x4C6F, { 0xA2, 0x18, 0x44, 0x41, 0x53, 0x48, 0x00, 0xC7 } };      /* the last byte is the app's PackageID: each app needs one of its own */

static void permit(int port)
{
  static HANDLE engine, dll;
  static int done[8], n, failed;
  static DWORD (*add)(HANDLE, const fw_filter *, void *, u32 *);
  static const u32 MOST[2] = { 0xFFFFFFFF, 0xFFFFFFFF };
  static wchar_t name[] = L"DR2Viewer";
  u32 id[2] = { 0, 0 };
  DWORD r;
  if (failed) return;
  for (int i = 0; i < n; i++) if (done[i] == port) return;
  if (n == 8) return;
  if (!engine) {
    DWORD (*open)(const wchar_t *, u32, void *, const fw_session *, HANDLE *);
    DWORD (*layer)(HANDLE, const fw_sublayer *, void *);
    fw_session s;
    fw_sublayer l;
    failed = 1;
    if (!(dll = dll_load("fwpuclnt.dll"))) return;
    open = dll_function(dll, "FwpmEngineOpen0"); layer = dll_function(dll, "FwpmSubLayerAdd0"); add = dll_function(dll, "FwpmFilterAdd0");
    if (!open || !layer || !add) return;
    memset(&s, 0, sizeof s); memset(&l, 0, sizeof l);
    s.name = s.text = name; s.flags = 1;               /* it ends with us */
    if ((r = open(0, 10, 0, &s, &engine))) { LOGE("[firewall] cannot be opened: %x", r); return; }
    l.key = OURS; l.name = l.text = name; l.weight = 0xFFFF;
    r = layer(engine, &l, 0);
    if (r && r != 0x80320009) { LOGE("[firewall] no place for rules: %x", r); return; }
    failed = 0;
  }
  fw_condition c[2];
  fw_filter f;
  memset(c, 0, sizeof c); memset(&f, 0, sizeof f);
  c[0].field = PROTOCOL; c[0].value.type = 1; c[0].value.v.n = 6;
  c[1].field = REMOTE_PORT; c[1].value.type = 2; c[1].value.v.n = (u32)port;
  f.name = f.text = name; f.flags = 8; f.layer = CONNECT_V4; f.sublayer = OURS; f.weight.type = 4; f.weight.v.p = MOST;
  f.conditions = 2; f.condition = c; f.action = 0x1002;
  r = add(engine, &f, 0, id);
  LOG("[firewall] port %d: %x", port, r);
  done[n++] = port;
}

/* ---- sockets ---- */
static int begin(void)
{
  static u8 data[512];
  if (ws_state) return ws_state > 0;
  ws_state = -1;
  HANDLE d = dll_load("ws2.dll");
  if (!d) return 0;
  ws.start = dll_function(d, "WSAStartup"); ws.error = dll_function(d, "WSAGetLastError"); ws.socket = dll_function(d, "socket"); ws.connect = dll_function(d, "connect");
  ws.send = dll_function(d, "send"); ws.recv = dll_function(d, "recv"); ws.close = dll_function(d, "closesocket"); ws.select = dll_function(d, "select");
  ws.ioctl = dll_function(d, "ioctlsocket"); ws.option = dll_function(d, "getsockopt"); ws.name = dll_function(d, "getsockname");
  if (!ws.start || !ws.error || !ws.socket || !ws.connect || !ws.send || !ws.recv || !ws.close || !ws.select || !ws.ioctl || !ws.option) return 0;
  int r = ws.start(0x0202, data);
  if (r) { LOGE("[net] WSAStartup: %d", r); return 0; }
  ws_state = 1;
  return 1;
}
static int ready(int s, int write, u32 ms)             /* 1; 0: not within ms; PL_BAD */
{
  sockets a = { 1, { (u32)s } }, bad = { 1, { (u32)s } };
  span t = { (int)(ms / 1000), (int)(ms % 1000 * 1000) };
  int r = ws.select(0, write ? 0 : &a, write ? &a : 0, write ? &bad : 0, &t);
  return r < 0 || (r > 0 && write && bad.n) ? PL_BAD : r > 0;
}

int pl_connect(u32 ip, int port, u32 ms, int *error)
{
  address a = { 2, (u16)((port & 255) << 8 | (port >> 8 & 255)), __builtin_bswap32(ip), { 0 } };
  u32 on = 1, off = 0;
  int e = 0;
  *error = -1;
  if (!begin()) return PL_BAD;
  permit(port);
  u32 s = ws.socket(2, 1, 6);
  if (s == ~0u) { *error = ws.error(); return PL_BAD; }
  ws.ioctl(s, (long)0x8004667E, &on);                  /* FIONBIO: connecting must not hold us for a minute */
  if (ws.connect(s, &a, sizeof a) && (e = ws.error()) == 10035) {
    int r = 0, n = sizeof r;
    e = 10060;
    for (u32 t = GetTickCount(); !r && GetTickCount() - t < ms; ) r = ready((int)s, 1, 100);
    if (r) { e = 0; ws.option(s, 0xFFFF, 0x1007, &e, &n); if (r < 0 && !e) e = 10061; }
  }
  if (e) { ws.close(s); *error = e; return PL_BAD; }
  ws.ioctl(s, (long)0x8004667E, &off);
  *error = 0;
  return (int)s;
}
int pl_send(int s, const void *p, u32 n)
{
  for (const u8 *b = p; n; ) { int r = ws.send((u32)s, b, (int)n, 0); if (r <= 0) return PL_BAD; b += r; n -= (u32)r; }
  return 0;
}
int pl_recv(int s, void *p, u32 n, u32 ms)
{
  int r = ready(s, 0, ms);
  if (r <= 0) return r ? PL_BAD : PL_LATER;
  r = ws.recv((u32)s, p, (int)n, 0);
  return r < 0 ? PL_BAD : r;
}
void pl_close(int s) { ws.close((u32)s); }
u32 pl_local_ip(int s)
{
  address a; int n = sizeof a;
  memset(&a, 0, sizeof a);
  return ws.name && !ws.name((u32)s, &a, &n) ? __builtin_bswap32(a.ip) : 0;
}

/* ---- the address that was typed ---- */
static const wchar_t *file_name = L"camera.txt";
static void name(wchar_t *path) { wsprintfW(path, L"%s%s", core->data, file_name); }
int pl_load(char *out, int cap)
{
  wchar_t path[320];
  DWORD n = 0;
  name(path);
  HANDLE f = CreateFileW(path, GENERIC_READ, 0, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  out[0] = 0;
  if (f == INVALID_HANDLE_VALUE) return 0;
  if (!ReadFile(f, out, (DWORD)cap - 1, &n, 0)) n = 0;
  CloseHandle(f);
  out[n] = 0;
  return (int)n;
}
void pl_save(const char *t)
{
  wchar_t path[320];
  DWORD n;
  name(path);
  HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  if (f == INVALID_HANDLE_VALUE) { LOGE("[cam] the address cannot be saved, error %u", GetLastError()); return; }
  WriteFile(f, t, (DWORD)strlen(t), &n, 0);
  CloseHandle(f);
}
/* the same for the address the DR2 sees this unit by: camera thread only, as pl_load and pl_save */
int pl_recall(char *out, int cap) { file_name = L"seen_as.txt"; int n = pl_load(out, cap); file_name = L"camera.txt"; return n; }
void pl_keep(const char *t) { file_name = L"seen_as.txt"; pl_save(t); file_name = L"camera.txt"; }
