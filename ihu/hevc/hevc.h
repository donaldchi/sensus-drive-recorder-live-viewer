/* hevc.h - FFmpeg 7.1.6's HEVC (H.265) decoder (third_party/ffmpeg) on the unit's processor, without the rest of FFmpeg: hevc.c stands in for it.
 * For the DR2's live picture, which the unit's own decoder does not take. One decoder, one thread. Memory comes from ihu_alloc and goes back
 * to ihu_free; never more than HEVC_ROOM is in use, and hevc_close gives back all of it, also after a picture that broke off. */
#pragma once
enum { HEVC_ROOM = 48 << 20, HEVC_WIDEST = 1920, HEVC_HIGHEST = 1088, HEVC_PADDING = 64 };
typedef struct { const unsigned char *y, *u, *v; int y_row, uv_row, w, h; } hevc_picture;      /* 4:2:0, 8 bits; what is to be shown */
int hevc_open(void);                                   /* 1: ready */
/* one access unit: NAL units with start codes, HEVC_PADDING bytes after them that may be read. 1: out has a picture, valid until the next
 * call; 0: none yet; < 0: this unit could not be decoded (the next key picture puts it right) */
int hevc_decode(const unsigned char *p, int n, hevc_picture *out);
void hevc_close(void);
extern unsigned hevc_used, hevc_most;                  /* bytes: in use now, and the most there were */
