/* es.h - H.264 on its way to the decoder: units come in from a stream or a file, whole pictures go out to video.c. */
#pragma once
#include "util.h"
enum { ES_LIVE, ES_FILE };                             /* what to do when the decoder is behind: leave out up to the next whole picture, or wait */
extern int es_w, es_h;                                 /* of the picture; 0: not known yet */
extern u32 es_given;                                   /* pictures given to the decoder since es_reset */
void es_reset(int kind);                               /* a new stream */
void es_jump(void);                                    /* the same one, from another place: what is begun is dropped, up to the next whole picture */
void es_unit(const u8 *p, u32 n);                      /* a unit without start code */
void es_annex_b(const u8 *p, u32 n);                   /* units with start codes between them */
int es_waiting(void);                                  /* 1: a picture has been begun */
void es_end(void);                                     /* the picture is complete */
extern int (*es_keep)(const u8 *au, u32 n);           /* set: whole pictures go here, not to the decoder; 0: no room yet, it is asked again */
extern int (*es_before)(void);                         /* before each picture goes out: waits until it is due. 0: drop it */
int es_size(const u8 *sps, u32 n, int *w, int *h, int *x, int *y, int *cw, int *ch);      /* coded size, and the part to show; 0: cannot be read */
