/* cam.h - the dashcam: found, listed, watched. One thread does it all; the page gives commands and reads two texts. */
#pragma once
#include "util.h"
#ifdef __cplusplus
extern "C" {
#endif
enum {                                                 /* the same numbers are in qml/main.qml */
  CAM_LOOKING, CAM_READY, CAM_OPENING, CAM_LIVE, CAM_CLIP, CAM_ENDED, CAM_FAILED
};
enum { DO_FIND = 1, DO_LIVE, DO_CLIP, DO_STOP, DO_PAUSE, DO_JUMP, DO_FOLDER, DO_MORE, DO_ADDRESS, DO_SHOWN };
void cam_start(void);
void cam_do(int what, int value);                      /* from any thread; never waits */
int cam_status(char *out, int cap);                    /* JSON: how things stand */
int cam_files(char *out, int cap);                     /* JSON: the recordings listed so far */
extern volatile u32 cam_files_new;                     /* goes up when they change */
#ifdef __cplusplus
}
#endif
