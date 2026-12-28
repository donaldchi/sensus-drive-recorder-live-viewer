/* dr2.h - Volvo's "Drive Recorder Advance DR2" (a Thinkware DR2-F with an Ambarella chip): JSON commands on port 7878, files on port 8787,
 * pictures over RTSP. Learned from what Volvo's own phone app (com.thinkwaresys.volvoviewer) sends, see docs/DR2.md.
 * Only questions are sent, and the two modes the phone app switches between. Recording, settings, Wi-Fi and firmware are never touched:
 * dr2_ask refuses every other command. All of it runs on the camera's thread. */
#pragma once
#include "pl.h"
#define DR2_PORT 7878
#define DR2_DATA 8787
int dr2_start(u32 ip, char *model, int cap);           /* 1: it answers as such a camera does; the session stays open */
int dr2_ask(int id, const char *param, char *out, int cap);      /* the whole answer as JSON text; 0: none, or rval is not 0 */
int dr2_status(const char *what, char *out, int cap);  /* 2050: "device", "system", "liveview", "filelist;33": the answer's param */
int dr2_sub(int on);                                   /* the mode for files (2055) or the usual one (2054). 1: done */
int dr2_ls(const char *path, char *out, int cap);       /* 1282: a folder's listing, the whole answer as JSON; 0: none */
int dr2_file(const char *path, char *out, int cap);    /* a small file from the camera, such as /tmp/FL0/list.txt: its length; -1: none */
void dr2_live(int on);                                 /* 1: live view, which is kept alive by asking "liveview" every second */
void dr2_tick(void);                                   /* often: keeps the session alive, and reads what the camera says by itself */
int dr2_alive(void);                                   /* 0: the camera has ended the session, or the connection broke */
int dr2_in_sub(void);
char *dr2_rec(void);                                   /* the last rec_status that was heard, such as "recording" */
char *dr2_why(void);                                   /* what went wrong last, in Japanese; "": nothing */
char *dr2_seen_as(void);                               /* the address the camera knows this unit by, if it had to be searched for */
char *dr2_self(void);                                  /* this unit's address, as the connection to the camera has it */
void dr2_end(void);                                    /* back to the usual mode, and the session ends */
