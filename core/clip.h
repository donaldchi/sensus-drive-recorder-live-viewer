/* clip.h - a recording, played while it is loaded: MPEG-TS or MP4 with H.264. */
#pragma once
#include "pl.h"
enum { CLIP_ENDED = 0, CLIP_NONE = -1, CLIP_MISSING = -2, CLIP_CODEC = -3, CLIP_KIND = -4, CLIP_STOPPED = -5 };
extern volatile int clip_pos, clip_len;                /* ms; clip_len 0: not known, and no jumps then */
extern volatile int clip_pause, clip_jump;             /* clip_jump: where to, in ms; -1: nowhere */
extern volatile int clip_begun;                        /* pictures come */
extern char clip_codec[16];
int clip_run(u32 ip, const char *path, int from);      /* until net_stop or its end: one of the above. from: ms */
