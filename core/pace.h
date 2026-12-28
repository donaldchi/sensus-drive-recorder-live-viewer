/* pace.h - a recording that comes over the network in bunches (through the car's modem, about once a second) is kept in a store, and given to
 * the decoder one picture at a time, at an even pace, about a second behind. One thread: pace_service is called often while the network is
 * waited for (net_stop), and after the stream has ended until the store is empty. */
#pragma once
#include "util.h"
void pace_start(void);                                 /* a new recording */
int pace_put(const u8 *au, u32 n, u32 stamp);          /* a whole picture with its RTP time; 0: the store is full */
void pace_service(void);                               /* gives what is due to the decoder */
void pace_end(void);                                   /* nothing more comes: the rest goes out without waiting for a store */
void pace_stop(void);                                  /* the rest is dropped */
int pace_left(void);                                   /* pictures in the store */
extern int pace_on;                                    /* 1: between pace_start and pace_stop */
