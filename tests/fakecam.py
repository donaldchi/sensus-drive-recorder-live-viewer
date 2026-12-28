#!/usr/bin/env python3
"""A dashcam to test against, made after what is written down about cameras of this kind (see README.md). Not a real one.

  python tests/fakecam.py FOLDER [--http 8080] [--rtsp 1554] [--style sd|mnt|numbered] [--live live.h264] [--codec H265] [--break N] [--no-range]

numbered: as a real Philips 106S answered: XML, a range's end is not looked at, and a whole picture with its settings comes as one unit.

FOLDER has the recordings, as clips.py makes them. --break: every connection for a file ends after N bytes, once for each file."""
import argparse
import base64
import json
import os
import re
import socketserver
import struct
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, unquote, urlsplit


class Camera:
    def __init__(self, folder, http=8080, rtsp=1554, style="sd", live=None, codec="H264", cut=0, ranges=True, lenses=2, slow=0, many=0, deaf=0, once=False):
        self.deaf, self.once = deaf, once                 # once: a recording over RTSP, which ends
        self.slow, self.many, self.recording, self.stopped = slow, many, True, 0
        self.folder, self.style, self.live, self.codec, self.cut, self.ranges, self.lenses = folder, style, live, codec, cut, ranges, lenses
        self.asked, self.broken, self.entered, self.sessions = [], set(), False, 0
        cam = self

        class Web(BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"
            def log_message(self, *a): pass
            def do_GET(self): cam.get(self)

        class Live(socketserver.BaseRequestHandler):
            def handle(self):
                try: cam.rtsp(self.request)
                except OSError: pass
        ThreadingHTTPServer.allow_reuse_address = socketserver.ThreadingTCPServer.allow_reuse_address = True
        self.web = ThreadingHTTPServer(("127.0.0.1", http), Web)
        self.stream = socketserver.ThreadingTCPServer(("127.0.0.1", rtsp), Live)
        self.web.daemon_threads = self.stream.daemon_threads = True
        self.rtsp_port = self.stream.server_address[1]
        for s in (self.web, self.stream): threading.Thread(target=s.serve_forever, daemon=True).start()

    def close(self):
        for s in (self.web, self.stream): s.shutdown(); s.server_close()

    # ---- the numbered commands ----
    DIRS = {"loop": "1_VIDEO/1_NORMAL", "emr": "1_VIDEO/2_EVENT", "event": "2_PHOTO"}
    def numbered(self, q, cmd):
        xml = lambda t: self.send(q, ('<?xml version="1.0" encoding="UTF-8"?>\n' + t).encode())
        if cmd == "3012": return xml("<Function>\n<Cmd>3012</Cmd>\n<Status>0</Status>\n<String>Pretend-1S-1.1.1.3-202607301436</String>\n</Function>\n")
        if cmd == "2019": return xml("<LIST>\n<MovieLiveViewLink>rtsp://192.168.1.254:%d/xxxx.mov</MovieLiveViewLink>\n<PhotoLiveViewLink>http://192.168.1.254:8192</PhotoLiveViewLink>\n<Over>TCP</Over>\n</LIST>\n" % self.rtsp_port)
        if cmd == "2001":
            if self.deaf: self.deaf -= 1
            else: self.recording = q.path.endswith("&par=1")
        if cmd == "3015": self.recording = False; self.stopped += 1
        if cmd != "3015": return xml("<Function>\n<Cmd>%s</Cmd>\n<Status>0</Status>\n</Function>\n" % cmd)
        time.sleep(self.slow); out = "<LIST>\n"
        for d in ("emr", "loop", "event"):
            for n in sorted(os.listdir(os.path.join(self.folder, d)), reverse=True):
                p = "A:/CAR_DVR/%s/%s/%s_%s" % (self.DIRS[d], "2_rear" if "_R" in n else "1_front", n[:4], n[4:])
                out += "<ALLFile>\n<File>\n<NAME>%s</NAME>\n<FPATH>%s</FPATH>\n<THUMBNAIL>%s.THM</THUMBNAIL>\n<SIZE>%d</SIZE>\n<TIMECODE>0</TIMECODE>\n<TIME>%s/%s/%s %s:%s:%s</TIME>\n<ATTR>32</ATTR>\n</File>\n</ALLFile>\n" % (p.split("/")[-1], p, p.rsplit(".", 1)[0], os.path.getsize(os.path.join(self.folder, d, n)), n[:4], n[4:6], n[6:8], n[9:11], n[11:13], n[13:15])
                if d == "loop": out += self.many * ("<ALLFile>\n<File>\n<NAME>x</NAME>\n<FPATH>A:/CAR_DVR/x/%s.TXT</FPATH>\n</File>\n</ALLFile>\n" % n)
        xml(out + "<ID>-1</ID>\n</LIST>\n")

    # ---- the commands ----
    def files(self, folder):
        d = os.path.join(self.folder, folder)
        names = sorted(os.listdir(d), reverse=True) if os.path.isdir(d) else []
        out = []
        for n in names:
            at = "sd//%s/%s" % (folder, n) if self.style == "sd" else "/mnt/card/%s/%s" % (folder, n)
            when = re.sub(r"\D", "", n)[:14]
            out.append({"name": at, "duration": -1, "type": 1 if n.lower().endswith("jpg") else 2, "size": os.path.getsize(os.path.join(d, n)) // 1024, "createtimestr": when})
        return out

    def get(self, q):
        u = urlsplit(q.path)
        a = {k: v[0] for k, v in parse_qs(u.query).items()}
        self.asked.append(q.path)
        if self.style == "numbered":
            if u.path == "/" and "cmd" in a: return self.numbered(q, a["cmd"])
            m = re.fullmatch(r"/A:/CAR_DVR/(\d_\w+(?:/\d_[A-Z]+)?)/\d_\w+/(\d{4})_([^/]+)", unquote(u.path))
            d = m and next((k for k, v in self.DIRS.items() if v == m[1]), None)
            return self.file(q, os.path.join(self.folder, d, m[2] + m[3]) if d else "")
        say = lambda info, result=0: self.send(q, json.dumps({"result": result, "info": info}, separators=(",", ":")).encode(), chunked="getfilelist" in u.path)
        if u.path == "/app/getproductinfo": return say({"model": "PRETEND \"1\"", "company": "nobody", "soc": "none", "sp": "x"})
        if u.path == "/app/getdeviceattr": return say({"softver": "1.0", "hwver": "1", "camnum": self.lenses, "uuid": "secret-uuid", "ssid": "secret-ssid"})
        if u.path == "/app/getmediainfo": return say({"rtsp": "rtsp://192.168.169.1:%d/live" % self.rtsp_port, "transport": "tcp", "port": 5000})
        if u.path == "/app/enterrecorder": self.entered = True; return say("")
        if u.path == "/app/setparamvalue": return say("")
        if u.path == "/app/getfilelist":
            f = self.files(a["folder"])
            if not f and a["folder"] != "loop": return say("get list failed", -1)
            page = f[int(a["start"]):int(a["end"]) + 1]
            return say([{"folder": a["folder"], "count": len(page), "files": page}])
        if u.path == "/app/getthumbnail": return self.send(q, b"\xff\xd8\xff\xd9")
        path = unquote(u.path).replace("//", "/")
        m = re.fullmatch(r"/sd/(.*)" if self.style == "sd" else r"/((?:loop|emr|event)/.*)", path)
        self.file(q, os.path.join(self.folder, m.group(1)) if m and ".." not in path else "")

    def file(self, q, real):
        if not os.path.isfile(real): return self.send(q, b"<html>404", 404)
        size, r = os.path.getsize(real), re.fullmatch(r"bytes=(\d+)-(\d*)", q.headers.get("Range", ""))
        start, end = (int(r.group(1)), min(int(r.group(2) or size - 1), size - 1)) if r and self.ranges else (0, size - 1)
        if self.style == "numbered": end = size - 1
        q.send_response(206 if r and self.ranges else 200)
        if r and self.ranges: q.send_header("Content-Range", "bytes %d-%d/%d" % (start, end, size))
        q.send_header("Content-Length", str(end - start + 1)); q.send_header("Connection", "close"); q.end_headers()
        left = end - start + 1
        if self.cut and left > self.cut and real not in self.broken: self.broken.add(real); left = self.cut
        with open(real, "rb") as f:
            f.seek(start)
            while left:
                b = f.read(min(65536, left)); left -= len(b)
                try: q.wfile.write(b)
                except OSError: break
        q.close_connection = True

    def send(self, q, b, status=200, chunked=False):
        q.send_response(status); q.send_header("Content-Type", "text/plain"); q.send_header("Connection", "close")
        if chunked:
            q.send_header("Transfer-Encoding", "chunked"); q.end_headers()
            for i in range(0, len(b), 1000): p = b[i:i + 1000]; q.wfile.write(b"%x\r\n" % len(p) + p + b"\r\n")
            q.wfile.write(b"0\r\n\r\n")
        else: q.send_header("Content-Length", str(len(b))); q.end_headers(); q.wfile.write(b)
        q.close_connection = True

    # ---- the live picture ----
    def rtsp(self, s):
        self.sessions += 1
        units = [u for u in re.split(b"\0\0\0?\1", open(self.live, "rb").read()) if u] if self.live else []
        sets = [next((u for u in units if u[0] & 31 == t), b"") for t in (7, 8)]
        go, lock, b = threading.Event(), threading.Lock(), b""

        hevc = bool(self.live) and self.live.endswith(".hevc")
        if hevc:                                         # H.265: parameter sets 32-34, the type in bits 1-6 of the first byte
            units = [u for u in re.split(b"\0\0\0?\1", open(self.live, "rb").read()) if u]
            sets = [next((u for u in units if u[0] >> 1 & 63 == t), b"") for t in (32, 33, 34)]

        def pictures_hevc():
            seq, stamp = 100, 0
            def packet(p, last):
                nonlocal seq
                head = struct.pack(">BBHII", 0x80, 98 | (0x80 if last else 0), seq & 65535, stamp, 7); seq += 1
                with lock: s.sendall(b"$\0" + struct.pack(">H", len(head + p)) + head + p)
            try:
                while True:
                    for i, u in enumerate(units):
                        t = u[0] >> 1 & 63
                        if t >= 32: packet(u, False); continue   # VPS, SPS, PPS and SEI on their own
                        after = next((v for v in units[i + 1:] if (v[0] >> 1 & 63) < 32 or (v[0] >> 1 & 63) in (32, 33, 34, 35, 39)), None)
                        last = after is None or (after[0] >> 1 & 63) >= 32 or bool(after[2] & 0x80)
                        if len(u) <= 1400: packet(u, last)
                        else:                                    # in pieces: type 49
                            parts = [u[k:k + 1397] for k in range(2, len(u), 1397)]
                            for k, p in enumerate(parts):
                                fu = t | (0x80 if not k else 0) | (0x40 if k == len(parts) - 1 else 0)
                                packet(bytes([u[0] & 0x81 | 49 << 1, u[1], fu]) + p, last and k == len(parts) - 1)
                        if last: stamp += 3600; time.sleep(1 / 25)
                        if go.is_set(): return
            except OSError: pass                         # a live picture: on and on

        def pictures():
            seq, stamp = 65500, 0                       # the number goes over its end soon
            def packet(p, last):
                nonlocal seq
                more = b"\0\x20\0\1\0\0\0\x19" if self.style == "numbered" else b""
                head = struct.pack(">BBHII", 0x90 if more else 0x80, 98 | (0x80 if last else 0), seq & 65535, stamp, 7) + more; seq += 1
                with lock: s.sendall(b"$\0" + struct.pack(">H", len(head + p)) + head + p)
            try:
                while True:
                    group = []
                    for i, u in enumerate(units):
                        while self.style == "numbered" and not self.recording and i > 8 and not go.is_set(): time.sleep(.05)
                        t = u[0] & 31
                        if t in (7, 8, 6): group.append(u); continue
                        if t not in (1, 5): continue
                        if group and self.style == "numbered": u = b"\0\0\0\1".join(group + [u]); t = u[0] & 31; group = []
                        if group: packet(b"\x78" + b"".join(struct.pack(">H", len(g)) + g for g in group), False); group = []
                        after = next((v for v in units[i + 1:] if v[0] & 31 in (1, 5)), None)
                        last = after is None or bool(after[1] & 0x80)
                        if len(u) <= 1400: packet(u, last)
                        else:
                            parts = [u[k:k + 1398] for k in range(1, len(u), 1398)]
                            for k, p in enumerate(parts): packet(bytes([u[0] & 0xE0 | 28, t | (0x80 if not k else 0) | (0x40 if k == len(parts) - 1 else 0)]) + p, last and k == len(parts) - 1)
                        if last:
                            stamp += 3600; shown_n = stamp // 3600
                            if not getattr(self, "bursty", False): time.sleep(1 / 25)
                            elif shown_n % 25 == 0: time.sleep(1)      # a second at once, as through the car's modem
                        if go.is_set(): return
                    if not units or self.once: return
            except OSError: pass
        while True:
            try: d = s.recv(4096)
            except OSError: d = b""
            if not d: go.set(); return
            b += d
            while b"\r\n\r\n" in b:
                q, _, b = b.partition(b"\r\n\r\n")
                q = q.decode(); what = q.split()[0]; n = re.search(r"CSeq: (\d+)", q).group(1); more = body = ""
                self.asked.append("RTSP " + what)
                if what == "DESCRIBE" and getattr(self, "refuse", None) and self.refuse():
                    s.sendall(b"RTSP/1.0 404 Not Found\r\nCSeq: %s\r\n\r\n" % n.encode()); continue
                if what == "DESCRIBE":
                    if not self.entered and self.style != "numbered": s.sendall(b"RTSP/1.0 503 Service Unavailable\r\nCSeq: %s\r\n\r\n" % n.encode()); continue
                    body = "v=0\r\nm=audio 0 RTP/AVP 97\r\na=control:trackID=1\r\nm=video 0 RTP/AVP 98\r\na=rtpmap:98 %s/90000\r\n" % self.codec
                    if hevc: body += "a=fmtp:98 %s\r\n" % ";".join("sprop-%s=%s" % (k, base64.b64encode(x).decode()) for k, x in zip(("vps", "sps", "pps"), sets))
                    elif sets[0]: body += "a=fmtp:98 packetization-mode=1;sprop-parameter-sets=%s\r\n" % ",".join(base64.b64encode(x).decode() for x in sets)
                    body += "a=control:trackID=0\r\n"; more = "Content-Type: application/sdp\r\nContent-Length: %d\r\n" % len(body)
                elif what == "SETUP": more = "Transport: RTP/AVP/TCP;unicast;interleaved=0-1\r\nSession: 1234;timeout=60\r\n"
                with lock: s.sendall(("RTSP/1.0 200 OK\r\nCSeq: %s\r\n%s\r\n%s" % (n, more, body)).encode())
                if what == "PLAY": threading.Thread(target=pictures_hevc if hevc else pictures, daemon=True).start()


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("folder"); p.add_argument("--http", type=int, default=8080); p.add_argument("--rtsp", type=int, default=1554); p.add_argument("--style", default="sd")
    p.add_argument("--live"); p.add_argument("--codec", default="H264"); p.add_argument("--break", dest="cut", type=int, default=0); p.add_argument("--no-range", dest="ranges", action="store_false")
    a = p.parse_args(); Camera(**vars(a)); print("on port", a.http)
    while True: time.sleep(1)
