/* live.h - the DR2's live picture: H.265, which the unit's own decoder does not take. rtsp.c hands over its NAL units; each access unit is
 * decoded on the processor (FFmpeg's decoder, ihu/hevc) and goes to the screen through video.c's store. On the camera's thread. */
#pragma once
#include "util.h"
int live_start(void);                                  /* 1: the decoder is there */
void live_nal(const u8 *p, u32 n);                     /* one NAL unit, without its start code */
void live_end(void);                                   /* the access unit is whole: it is decoded and shown */
void live_stop(void);
extern volatile u32 live_pictures;                     /* shown since live_start */
