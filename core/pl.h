/* pl.h - what differs between the unit (pl_ihu.c) and a PC (tests/pl_pc.c): sockets, time, threads, one small file.
 * Addresses are numbers with the first part on top: 192.168.0.1 is 0xC0A80001. */
#pragma once
#include "util.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { PL_LATER = -2, PL_BAD = -1 };
u32 pl_ticks(void);
void pl_sleep(u32 ms);
void pl_lock(void), pl_unlock(void);
void pl_thread(void (*fn)(void));
void *pl_alloc(u32 n);
void pl_free(void *p);
int pl_connect(u32 ip, int port, u32 ms, int *error);  /* a socket, or PL_BAD */
int pl_send(int s, const void *p, u32 n);              /* 0: all of it has gone */
int pl_recv(int s, void *p, u32 n, u32 ms);            /* how many; 0: the other side has closed; PL_LATER: nothing came within ms */
void pl_close(int s);
u32 pl_local_ip(int s);                                /* this unit's address on the connection; 0: not known */
int pl_load(char *out, int cap);                       /* the camera's address, as it was saved; 0: none */
void pl_save(const char *text);
int pl_recall(char *out, int cap);                     /* the address the DR2 knows this unit by, as it was kept; 0: none */
void pl_keep(const char *text);
#ifdef __cplusplus
}
#endif
