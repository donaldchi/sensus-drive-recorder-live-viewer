/* pl_pc.c - pl.h on a PC, and stand-ins for the log and the decoder: what the decoder is given goes into a file, which FFmpeg can then judge.
 *   host <out.h264> <commands>...     each: "what value ms": the command, and how long to go on after it */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "../core/pl.h"
#include "../core/cam.h"
#include "../core/video.h"
#include "../core/live.h"
#include "../core/es.h"

static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
u32 pl_ticks(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u32)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
void pl_sleep(u32 ms) { usleep(ms * 1000); }
void pl_lock(void) { pthread_mutex_lock(&m); }
void pl_unlock(void) { pthread_mutex_unlock(&m); }
void *pl_alloc(u32 n) { return calloc(1, n); }
void pl_free(void *p) { free(p); }
static void *go(void *fn) { ((void (*)(void))fn)(); return 0; }
void pl_thread(void (*fn)(void)) { pthread_t t; pthread_create(&t, 0, go, (void *)fn); }
static int moved(int port) { const char *by = getenv("PORTS"); return port < 1024 || port == 7878 || port == 8787 ? port + (by ? atoi(by) : 0) : port; }      /* a test may not have port 80; 7878, 8787: the DR2 */
int pl_connect(u32 ip, int port, u32 ms, int *error)
{
  const char *only = getenv("CAMERA_AT");              /* the address that the pretended camera has; nothing is at any other */
  struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((u16)moved(port)), .sin_addr.s_addr = htonl(0x7F000001) };
  if (only && ntohl(inet_addr(only)) != ip) { *error = 10060; return PL_BAD; }
  if (getenv("REAL")) a.sin_addr.s_addr = htonl(ip);     /* a real camera, whose Wi-Fi this PC is on */
  int s = socket(AF_INET, SOCK_STREAM, 0);
  (void)ms;
  if (connect(s, (void *)&a, sizeof a)) { *error = errno; close(s); return PL_BAD; }
  *error = 0;
  return s;
}
int pl_send(int s, const void *p, u32 n) { return send(s, p, n, MSG_NOSIGNAL) == (ssize_t)n ? 0 : PL_BAD; }
int pl_recv(int s, void *p, u32 n, u32 ms)
{
  struct pollfd f = { s, POLLIN, 0 };
  int r = poll(&f, 1, (int)ms);
  return r < 0 ? PL_BAD : !r ? PL_LATER : (r = (int)recv(s, p, n, 0)) < 0 ? PL_BAD : r;
}
void pl_close(int s) { close(s); }
u32 pl_local_ip(int s) { struct sockaddr_in a; socklen_t n = sizeof a; return getsockname(s, (void *)&a, &n) ? 0 : ntohl(a.sin_addr.s_addr); }
static char kept[40];
int pl_load(char *out, int cap) { snprintf(out, (size_t)cap, "%s", kept); return (int)strlen(out); }
void pl_save(const char *t) { snprintf(kept, sizeof kept, "%s", t); }
static char kept_as[40];
int pl_recall(char *out, int cap) { snprintf(out, (size_t)cap, "%s", getenv("SEEN_AS") ? getenv("SEEN_AS") : kept_as); return (int)strlen(out); }
void pl_keep(const char *t) { snprintf(kept_as, sizeof kept_as, "%s", t); }

void log_line(int level, const char *f, ...) { char t[1200]; va_list ap; va_start(ap, f); fmt_v(t, sizeof t, f, ap); va_end(ap); fprintf(stderr, "%u %s%s\n", pl_ticks(), level ? "" : "ERROR ", t); }
volatile int video_failed;
static FILE *out;
static int on, held;
void video_start(int w, int h, int x, int y, int cw, int ch) { on = 1; fprintf(stderr, "decoder: %dx%d from %d,%d %dx%d\n", w, h, x, y, cw, ch); }
void video_stop(void) { on = 0; }
int video_room(void) { return 24 - held; }
volatile u32 live_pictures;
static int live_on, live_any;
int live_start(void) { live_on = 1; live_any = 0; live_pictures = 0; fprintf(stderr, "live: started\n"); return 1; }
void live_nal(const u8 *p, u32 n) { static const u8 code[4] = { 0, 0, 0, 1 }; if (!live_on) return; fwrite(code, 1, 4, out); fwrite(p, 1, n, out); live_any = 1; }
volatile int live_hide, live_kept; volatile u32 live_show_at;      /* as live.c: the first picture is of the other lens, for the still */
void live_end(void)
{
  if (!live_on || !live_any) return;
  live_any = 0;
  if (live_hide == 2) { live_hide = 1; live_kept = 1; fprintf(stderr, "still of the other lens\n"); return; }
  if (live_hide == 1) { if (!live_show_at || (int)(pl_ticks() - live_show_at) < 0) return; live_hide = 0; }
  live_pictures++; es_given++; fprintf(stderr, "picture %u\n", pl_ticks());
}
void live_stop(void) { live_on = 0; }
int stills;
void video_keep_still(void) { stills++; fprintf(stderr, "still kept\n"); }
void video_drop_still(void) { }
void video_push(const u8 *p, u32 n, u32 ts, int config) { (void)ts; if (!on) fprintf(stderr, "ERROR a picture without a start\n"); fwrite(p, 1, n, out); if (!config) fprintf(stderr, "picture %u\n", pl_ticks()); }

int main(int argc, char **argv)
{
  static char t[200000];
  signal(SIGPIPE, SIG_IGN);
  out = fopen(argv[1], "wb");
  cam_start();
  for (int i = 2; i < argc; i++) {
    int what, v, ms;
    if (sscanf(argv[i], "%d %d %d", &what, &v, &ms) != 3) return 2;
    if (what) cam_do(what, v);
    pl_sleep((u32)ms);
    cam_status(t, sizeof t); printf("%s\n", t);
  }
  cam_files(t, sizeof t); printf("%s\n", t);
  fflush(stdout); fclose(out);
  _exit(0);
}
