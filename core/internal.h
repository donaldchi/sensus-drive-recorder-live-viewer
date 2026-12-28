/* internal.h - what the files for the unit share among themselves */
#pragma once
#include <ihu/ihu.h>
#include "util.h"
#include "video.h"
extern const core_app *core;
typedef struct { int cs[8]; } lock;                    /* CRITICAL_SECTION */
#define lock_init(l) InitializeCriticalSection(l)
#define lock_in(l) EnterCriticalSection(l)
#define lock_out(l) LeaveCriticalSection(l)
HANDLE thread_start(const char *name, DWORD (*fn)(void *), void *arg, DWORD stack, int priority);     /* 251: normal; smaller is more urgent */
void *dll_function(HANDLE dll, const char *name);      /* with a line in the log if it is not there */
HANDLE dll_load(const char *name);
extern void *(*copy_fast)(void *, const void *, size_t);    /* the unit's own memcpy */
void touch_stack(int pages);                           /* before a function with large frames runs on a thread */
void row_half(u8 *to, const u8 *from, u32 n), pairs_half(u8 *to, const u8 *from, u32 n);
void copy_large(u8 *to, const u8 *from, u32 n);        /* memory that is not cached, a multiple of 4 */
int video_rows(void);                                  /* of the picture as it was sent */
