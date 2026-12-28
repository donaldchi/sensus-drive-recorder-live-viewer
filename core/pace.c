/* pace.c - see pace.h. The store is one ring of bytes with a list of the pictures in it. */
#include "pace.h"
#include "clip.h"
#include "es.h"
#include "pl.h"
#include "video.h"

#define ROOM (8u << 20)                                /* about 15 s of a DR2 recording */
#define MOST 1024
#define START 30                                       /* pictures in store before the first goes out: about a second */
#define AGAIN 15                                       /* after the store ran dry */

int pace_on;
static u8 *ring;
static struct { u32 at, n; } pic[MOST];
static u32 head, tail, used, write_at;                 /* pictures: [tail, head); bytes in use */
static int going, ended;
static u32 next, last_stamp, have_stamp, given;
static u32 step_x16;                                   /* ms per picture, times 16, from the RTP times */

int pace_left(void) { return (int)(head - tail); }

void pace_start(void)
{
  if (!ring) ring = pl_alloc(ROOM);
  head = tail = used = write_at = 0;
  going = ended = 0; have_stamp = 0; given = 0;
  step_x16 = 16 * 1000 * 1000 / 29970;                 /* 29.97 a second until the times say otherwise */
  pace_on = ring != 0;
  if (!ring) LOGE("[pace] no memory for the store");
}

void pace_stop(void) { pace_on = 0; head = tail = used = 0; }
void pace_end(void) { ended = 1; }

int pace_put(const u8 *au, u32 n, u32 stamp)
{
  if (!pace_on || n > ROOM / 4) return 1;              /* nothing to keep it in: dropped */
  if (head - tail >= MOST) return 0;
  u32 at = write_at;
  if (at + n > ROOM) at = 0;                           /* not across the end */
  u32 first = tail != head ? pic[tail % MOST].at : at;
  if (tail != head && ((at <= first && at + n > first) || used + n > ROOM - 65536)) return 0;
  memcpy(ring + at, au, n);
  pic[head % MOST].at = at; pic[head % MOST].n = n; head++;
  used += n; write_at = at + n;
  if (have_stamp) {                                    /* the pace from the times: 90 000 a second */
    u32 d = (stamp - last_stamp) / 90;
    if (d >= 15 && d <= 120) step_x16 = (step_x16 * 7 + d * 16) / 8;
  }
  last_stamp = stamp; have_stamp = 1;
  return 1;
}

void pace_service(void)
{
  if (!pace_on) return;
  int left = (int)(head - tail);
  if (!going) {
    if (left < (given ? AGAIN : START) && !(ended && left)) return;
    going = 1; next = pl_ticks();
    LOG("[pace] %s with %d pictures in store, %u.%02u ms each", given ? "on again" : "begins", left, step_x16 / 16, step_x16 % 16 * 100 / 16);
  }
  for (int n = 0; n < 4 && head != tail; n++) {
    u32 now = pl_ticks();
    if ((int)(now - next) < 0) return;
    if (video_room() < 3) return;                      /* the decoder is behind: it is waited for */
    u32 step = step_x16;                               /* a store far from a second's worth is put right slowly */
    if (left > 3 * START) step = step * 9 / 10; else if (left > 2 * START) step = step * 19 / 20; else if (left < START / 3) step = step * 21 / 20;
    u32 i = tail % MOST;
    video_push(ring + pic[i].at, pic[i].n, now, 0);
    used -= pic[i].n; tail++; left--;
    es_given++; given++;
    if (!clip_begun) clip_begun = 1;
    clip_pos += (int)(step / 16);
    next += step / 16 + ((given & 15) < step % 16 ? 1 : 0);
    if ((int)(now - next) > 500) next = now;           /* far behind: not all at once */
  }
  if (head == tail && !ended) { going = 0; LOG("[pace] the store ran dry after %u pictures", given); }
}
