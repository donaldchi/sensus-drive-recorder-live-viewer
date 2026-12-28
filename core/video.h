/* video.h - log.c, video.c and screen.c: the log, the unit's decoder, and the picture in Qt's window. */
#pragma once
#include "util.h"
#ifdef __cplusplus
extern "C" {
#endif
/* ---- the log: <data>out\view-NNNN.log, of the last three runs. %d %u %x %s %c, and %S for 16-bit text. Nothing private belongs into it ---- */
typedef struct {
  const wchar_t *data;                                 /* a folder that the app may write to, with a \ at its end */
  const wchar_t *stick_logs;                           /* the logs are copied to a USB stick that has a folder of this name */
} core_app;
void core_start(const core_app *app);
enum { LOG_ERROR, LOG_INFO, LOG_DETAIL };
void log_line(int level, const char *f, ...);
void log_sync(void);
int log_recent(char *out, int cap);                    /* the last lines that matter, for the page */
#define LOGE(...) log_line(LOG_ERROR, __VA_ARGS__)
#define LOG(...) log_line(LOG_INFO, __VA_ARGS__)
#define LOGD(...) log_line(LOG_DETAIL, __VA_ARGS__)

/* ---- the decoder ---- */
extern volatile int video_failed;                      /* 1: it cannot be had, or not for this stream */
extern volatile unsigned video_pictures;               /* decoded so far */
extern void (*volatile video_came)(void);              /* called for each, on the decoder's thread */
void video_start(int width, int height, int crop_x, int crop_y, int crop_w, int crop_h);     /* a new stream */
void video_push(const u8 *p, u32 n, u32 ts, int config);
int video_room(void);                                  /* how many more video_push takes now */
void video_stop(void);                                 /* the picture goes too */
/* pictures that the processor decodes (H.265, core/live.c) go into the same store, for the screen */
void video_soft_start(int w, int h);
void video_soft(const u8 *y, const u8 *u, const u8 *v, int y_row, int uv_row, int w, int h);
void video_soft_stop(void);
void video_keep_still(void);                           /* the newest picture is kept, for the small window */
void video_drop_still(void);
void video_soft_still(const u8 *y, const u8 *u, const u8 *v, int y_row, int uv_row, int w, int h);      /* straight into the still */
const u8 *video_take_still(const u8 **uv, int *w, int *h, int *fresh);      /* drawing thread only */
/* the newest picture: planes of w x h bytes and w/2 x h/2 pairs; 0: none. Drawing thread only; it stays valid until the next call */
const u8 *video_take(const u8 **uv, int *w, int *h, int *fresh);
void video_drawn(void);

/* ---- the drawing ---- */
extern volatile unsigned screen_drawn;
int screen_start(void);                                /* 0: OpenGL ES cannot be had */
void screen_place(int x, int y, int w, int h);         /* the picture goes into the middle of this, as large as it fits; w 0: nowhere */
void screen_draw(void);                                /* on the drawing thread, with Qt's context: draws over what Qt has drawn */
void screen_pip(int x, int y, int w, int h);           /* the small window with the still (video_keep_still); w 0: none */
#ifdef __cplusplus
}
#endif
