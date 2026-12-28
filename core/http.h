/* http.h - the camera's little web server: one request for each connection. */
#pragma once
#include "pl.h"
#define TO_THE_END 0xFFFFFFFFu
typedef struct {
  int s;                                               /* the socket, -1: closed */
  int status;                                          /* 200, 206, 404, ...; 0: no answer */
  int error;                                           /* the system's number if the connection could not be made */
  u32 start, total;                                    /* of the whole file: where this answer begins, how large it is; 0: not said */
  u32 left; int sized, chunked;                        /* left: of the body, or of this piece of it */
  u8 buf[4096]; u32 at, have;                          /* what has been read already */
} http;
extern int (*volatile net_stop)(void);                 /* asked several times a second while something is waited for: 1: give up */
extern u32 http_patience;                              /* ms without a byte until it is given up */
int http_open(http *h, u32 ip, int port, const char *path, u32 from, u32 to);      /* bytes from to to; 0, TO_THE_END: the whole file. Gives the status */
int http_read(http *h, void *to, u32 n);               /* how many; 0: the end; PL_BAD: broken, or stopped */
void http_close(http *h);
int http_text(u32 ip, int port, const char *path, char *out, int cap);      /* a small answer as text: its length; PL_BAD: none. cap: what does not fit is left out */
int net_recv(int s, void *p, u32 n, u32 ms);           /* as pl_recv, but looks at net_stop meanwhile, and PL_BAD if nothing comes for ms */
int parse_ip(const char *t, u32 *ip);                  /* how many characters it was long; 0: it is none */
