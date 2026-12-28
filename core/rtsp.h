/* rtsp.h - the live picture: RTSP, with the pictures in the same connection (RTP over TCP). */
#pragma once
#include "pl.h"
enum { RTSP_ENDED = 0, RTSP_NONE = -1, RTSP_REFUSED = -2, RTSP_CODEC = -3, RTSP_PASSWORD = -4, RTSP_NO_TCP = -5 };
extern char rtsp_codec[16];                            /* what the camera says that it sends, such as H264 */
extern volatile int rtsp_playing;                      /* 1: pictures come */
extern volatile u32 rtsp_stamp;                        /* the RTP time (90 kHz) of the picture that is being put together */
extern int rtsp_hevc_ok;                               /* 1: an H.265 stream goes to live.c instead of being refused */
extern int rtsp_kind;                                  /* ES_LIVE (the default): late pictures are left out; ES_FILE: a recording, nothing is left out */
int rtsp_run(u32 ip, const char *url);                 /* until net_stop, or until it ends: one of the above. Its host is not used, the camera's address is */
