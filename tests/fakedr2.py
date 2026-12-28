#!/usr/bin/env python3
"""A pretended Volvo DR2 (Thinkware DR2-F): JSON commands on port 7878, files on 8787, pictures over RTSP, as the real one answered on 2026-12-28.
Recordings are H.264 and play once to their end; the live picture is H.265. After `idle` seconds without a command it says "shutdown" and
answers rval -4 from then on, as the real one does after about 25 s.

  python tests/fakedr2.py CLIP.h264 [--offset 0]"""
import argparse
import json
import socketserver
import threading
import time

import fakecam

NAMES = ["REC_2026_12_28_17_42_21_F.MP4", "REC_2026_12_28_17_42_21_R.MP4", "REC_2026_12_28_17_41_21_F.MP4", "REC_2026_12_28_17_43_21_F.MP4"]
SAFE = {257, 258, 261, 1282, 1285, 2049, 2050, 2051, 2052, 2054, 2055}


class Dr2:
    def __init__(self, clip, offset=0, idle=25.0, names=NAMES, client=None, ls=False, play_in_sub=False, bursty=False, live=None):
        self.recording_clip, self.live_clip = clip, live         # live: an H.265 file for the live picture
        self.ls, self.names = ls, names                  # ls: it answers 1282 (LS); unknown to the real one so far
        self.client, self.told = client, None             # client: files only after 261 has said this address (the car's modem, seen from the camera)
        self.asked, self.mode, self.rtsp_on, self.preview, self.shut, self.bad = [], "main", False, "front", False, []
        self.lines = "".join("C:\\cont_rec\\%s\n" % n for n in names).encode()
        self.idle, self.last = idle, time.time()
        self.cam = fakecam.Camera(fakecam.__file__, 0, offset + 554, live=clip, once=True)
        self.cam.entered = True
        self.cam.bursty = bursty
        if play_in_sub: self.cam.refuse = lambda: self.mode != "sub"      # recordings only in the mode for files                          # it answers DESCRIBE without anything before
        self.data = []
        dr2 = self

        class Control(socketserver.BaseRequestHandler):
            def handle(self): dr2.control(self.request)

        class Data(socketserver.BaseRequestHandler):
            def handle(self):
                dr2.data.append(self.request)
                while True:
                    try:
                        if not self.request.recv(100): break
                    except OSError: break
                dr2.data.remove(self.request)            # closed: a new session makes another

        socketserver.ThreadingTCPServer.allow_reuse_address = True
        self.servers = [socketserver.ThreadingTCPServer(("127.0.0.1", offset + p), h) for p, h in ((7878, Control), (8787, Data))]
        for s in self.servers:
            s.daemon_threads = True
            threading.Thread(target=s.serve_forever, daemon=True).start()

    def close(self):
        for s in self.servers: s.shutdown(); s.server_close()
        self.cam.close()

    def control(self, s):
        dec, buf, token = json.JSONDecoder(), "", 0
        self.shut, self.last = False, time.time()        # each session starts afresh, as with the real one
        send = lambda o: s.sendall(json.dumps(o).encode())

        def watch():                                     # "shutdown" when nothing comes for a while
            while not self.shut:
                time.sleep(0.2)
                if time.time() - self.last > self.idle:
                    self.shut = True
                    try: send({"token": token, "msg_id": 7, "type": "shutdown"})
                    except OSError: pass
        threading.Thread(target=watch, daemon=True).start()
        while True:
            try: d = s.recv(4096)
            except OSError: return
            if not d: return
            buf += d.decode()
            while buf.strip():
                try: m, e = dec.raw_decode(buf.lstrip())
                except ValueError: break
                buf = buf.lstrip()[e:]
                self.last = time.time()
                i, p = m["msg_id"], m.get("param")
                self.asked.append((i, p))
                if i not in SAFE: self.bad.append(m)
                if self.shut: send({"rval": -4, "msg_id": i}); continue
                if i == 257: token = 1; send({"rval": 0, "msg_id": 257, "param": 1})
                elif i == 2052: send({"rval": 0, "msg_id": 2052, "param": [{"model": "DR2-F"}, {"uuid": ""}]})
                elif i in (261, 2051, 258):
                    if i == 261: self.told = p
                    send({"rval": 0, "msg_id": i})
                elif i == 2050:
                    kind = p.split(";")[0]
                    param = {"device": [{"liveview_url": "rtsp://192.168.42.1/live"}, {"micom_ver": 48}, {"channel_num": 2}, {"preview_ch": "preview_" + self.preview}],
                             "system": [{"power": "normal"}, {"sdcard": "inserted"}, {"rec_status": "recording" if self.mode == "main" else "stop"}, {"rtsp": "on" if self.rtsp_on else "off"}],
                             "liveview": [{"rec_status": "continuous"}], "filelist": {"list_cnt": len(self.lines.splitlines())}}.get(kind)
                    send({"rval": 0 if param is not None else -1, "msg_id": 2050, "type": kind, "param": param})
                elif i == 2049:
                    if p == "rtsp;on": self.rtsp_on = True
                    elif p == "rtsp;off": self.rtsp_on = False
                    elif p.startswith("preview_"): self.preview = p[8:]
                    self.cam.codec = "H265" if self.rtsp_on else "H264"
                    self.cam.live = self.live_clip if self.rtsp_on and self.live_clip else self.recording_clip
                    send({"rval": 0, "msg_id": 2049, "type": p.split(";")[0], "param": 0})
                elif i in (2054, 2055):
                    self.mode = "sub" if i == 2055 else "main"
                    send({"rval": 0, "msg_id": i, "type": self.mode, "param": 0})
                elif i == 1282:
                    if not self.ls: send({"rval": -13, "msg_id": 1282}); continue
                    if p == "/tmp/SD0": send({"rval": 0, "msg_id": 1282, "listing": [{"cont_rec/": "2026-12-28 17:00:00"}, {"evt_rec/": "2026-12-28 17:00:00"}]}); continue
                    if p.endswith("/evt_rec"): send({"rval": 0, "msg_id": 1282, "listing": [{"EVT_2026_12_28_17_40_00_F.MP4": "2026-12-28 17:40:00"}]}); continue
                    send({"rval": 0, "msg_id": 1282, "listing": [{n: "2026-12-28 17:42:21"} for n in self.names]})
                elif i == 1285:
                    for _ in range(50):                  # the connection to 8787 may still be on its way
                        if self.data: break
                        time.sleep(0.02)
                    if self.client and self.told != self.client: send({"rval": -25, "msg_id": 1285}); continue
                    ok = p == "/tmp/FL0/list.txt" and self.data
                    send({"rval": 0 if ok else -26, "msg_id": 1285, "rem_size": len(self.lines) if ok else 0, "size": len(self.lines) if ok else 0})
                    if ok:
                        self.data[-1].sendall(self.lines)
                        send({"token": token, "msg_id": 7, "type": "get_file_complete", "param": [{"bytes sent": len(self.lines)}]})


if __name__ == "__main__":
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("clip"); a.add_argument("--offset", type=int, default=0)
    a = a.parse_args(); Dr2(a.clip, a.offset); print("on port", a.offset + 7878)
    while True: time.sleep(1)
