# Volvo DR2: what it understands

Volvo's "Drive Recorder Advance DR2" is a Thinkware DR2-F with an Ambarella chip (firmware v1.01.04 here). This is what Volvo's own phone app
(`com.thinkwaresys.volvoviewer` 0.0.38) sends it, as seen on 2026-12-28, and what a MacBook then got from it with the same commands.

## Network

* Its Wi-Fi is `Volvo_XX`; the camera is **192.168.42.1** and hands out 192.168.42.x. **One client at a time**: a second one cannot join.
* No web server (port 80 does not answer).
* Commands: JSON on TCP **7878**. Files: TCP **8787**. Pictures: RTSP on **554**, RTP over UDP or **interleaved over TCP** (both work).

## Commands (port 7878)

JSON objects one after the other, without anything between them. Each question has `msg_id` and `token` (0 for the first, then what 257
answered), and may have `param`. Answers have `rval` (0: good) and the same `msg_id`; those to 2049 and 2050 also a `type`.

| msg_id | name in the phone app | param | answer, or what it does |
|---|---|---|---|
| 257 | START_SESSION | | `param`: the token (1) |
| 2052 | TW_APP_CONNECT | | `[{"model":"DR2-F"},{"uuid":""}]` |
| 261 | SET_CLNT_INFO | the client's own address, with `"type":"TCP"` | sent after 2052, and again before each file |
| 2050 | TW_GET_STATUS | `device` | `liveview_url` rtsp://192.168.42.1/live, `channel_num` 2, `preview_ch` |
| | | `system` | `power`, `sdcard`, `rec_status` (`recording`), `rtsp`, `lang` |
| | | `space` | `free`, `total` in kB |
| | | `liveview` | `rec_status` (`continuous`); the phone app asks it every second during live view |
| | | `filelist;33` | `list_cnt` |
| 2049 | TW_SET_STATUS | `rtsp;on`, `rtsp;off` | the live stream |
| | | `preview_front`, `preview_rear` | which camera the live stream shows |
| 2051 | ALIVE_TICK | | every 5 s, answer not waited for |
| 2055 | SWITCH_TO_SUB | | the mode for files: before the list and recordings |
| 2054 | SWITCH_TO_MAIN | | the usual mode again |
| 1285 | GET_FILE | path, `"offset":0,"fetch_size":0` | `size`; the bytes come on port 8787, then msg 7 `get_file_complete` |
| 258 | STOP_SESSION | | |
| 7 | (from the camera) | | `get_file_complete`, or `shutdown` |

**Never sent by this app**: 513/514 (start/stop recording), 8 (firmware), 1286 (put a file), 1537/1538/2056 (Wi-Fi), and any setting.
2050 `wifi_info` would return the Wi-Fi password: this app does not ask for it.

* **In the mode for files (2055) the DR2 does not record**: `rec_status` is `stopped` there (seen in the car, 2026-12-28). After 2054 it
  records again, and ends the session right away (msg 7 `shutdown`).
* **About 25 s without any command**, the camera sends msg 7 `shutdown` and answers rval -4 from then on. It goes back to normal recording by itself.
* Changing modes (live on/off, the mode for files) closes the current recording file: a new `REC_…` begins.

## From a Sensus app

The head unit's apps are not on the Wi-Fi themselves: the car's modem (TCAM) is, and the app's address is 198.18.34.1 here. The DR2 sees the
modem, as **192.168.42.2** in this car. **GET_FILE (1285) is refused with rval -25 unless SET_CLNT_INFO (261) has named that address**, and
after such a refusal the DR2 answered no further 261 in that session. RTSP and the commands themselves work through the modem.

## Files

`/tmp/FL0/list.txt` (after `2050 filelist;33`): one line per file, such as `C:\cont_rec\REC_2026_12_28_17_42_21_F.MP4`; `_F` front, `_R` rear.
The recording is `rtsp://192.168.42.1/tmp/SD0/cont_rec/REC_2026_12_28_17_42_21_F.MP4`.

## Pictures

| | codec | size | rate |
|---|---|---|---|
| live (`rtsp://192.168.42.1/live`) | **H.265** | 1024x576, 29 fps | about 0.6 Mbit/s |
| recordings | **H.264** High@4.0 + AAC 48 kHz mono | 1920x1080, 29 fps | about 4 Mbit/s, 1-minute files |

The same recording is given out only once in a row: a second DESCRIBE answers 404 (seen with ffmpeg, which ended without TEARDOWN).
