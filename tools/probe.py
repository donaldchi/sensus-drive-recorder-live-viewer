#!/usr/bin/env python3
"""Asks a dashcam what it is, to see whether the app will work with it. Needs only Python; changes no setting and deletes nothing. Some cameras stop recording for a moment, when they are asked for their list; they are told to go on.

  1. Turn on the dashcam's Wi-Fi and connect this computer to it.
  2. python3 tools/probe.py [address]
  3. Read dashcam-report.txt before you pass it on. The names of networks, serial numbers and positions are left out.

It sends the same questions as the app, and "enterrecorder", with which the camera's own app says that somebody wants to see the live picture."""
import json
import re
import socket
import sys
import urllib.request

USUAL = ["192.168.169.1", "192.168.0.1", "192.168.1.1", "192.168.1.254", "192.168.100.1", "192.168.10.1", "192.72.1.1"]
PRIVATE = re.compile(r'("(?:\w*(?:ssid|mac|uuid|pwd|passw|serial|imei|sn|gps|lat|lon)\w*)"\s*:\s*)("[^"]*"|[-\d.]+)', re.I)
lines = []
WEB = urllib.request.build_opener(urllib.request.ProxyHandler({}))


def say(*a): t = PRIVATE.sub(r'\1"(left out)"', " ".join(map(str, a))); print(t); lines.append(t)
def is_open(ip, port):                     # not for 554: a connection without a request keeps some cameras busy
    try: socket.create_connection((ip, port), 1.2).close(); return True
    except OSError: return False
def get(url, start=None, n=65536):
    q = urllib.request.Request(url, headers={"Range": "bytes=%d-%d" % (start, start + n - 1)} if start is not None else {})
    try:
        with WEB.open(q, timeout=6) as r: return r.status, r.headers, r.read(n)
    except urllib.error.HTTPError as e: return e.code, e.headers, b""
    except OSError as e: return 0, {}, str(e).encode()
def ask(base, what):
    code, _, b = get(base + "/app/" + what, n=1 << 20)
    try: d = json.loads(b.decode("utf-8", "replace"))
    except ValueError: d = None
    text = json.dumps(d, ensure_ascii=False) if d is not None else repr(b[:200])
    say("%-48s %s %s" % (what, code, text[:1500])); return d


def rtsp(ip, url):
    m = re.match(r"rtsp://[^/:]+(?::(\d+))?(.*)", url); port = int(m.group(1) or 554); url = "rtsp://%s:%d%s" % (ip, port, m.group(2))
    try:
        with socket.create_connection((ip, port), 3) as s:
            s.settimeout(3); b = b""
            s.sendall(("OPTIONS %s RTSP/1.0\r\nCSeq: 0\r\nUser-Agent: Dashcam\r\n\r\n" % url).encode()); s.recv(4096)      # some answer nothing before this
            s.sendall(("DESCRIBE %s RTSP/1.0\r\nCSeq: 1\r\nAccept: application/sdp\r\nUser-Agent: Dashcam\r\n\r\n" % url).encode())
            try:
                while b"m=video" not in b or not b.endswith(b"\r\n"):
                    d = s.recv(4096)
                    if not d: break
                    b += d
            except OSError: pass
        t = b.decode("latin-1"); say("DESCRIBE %s\n    %s" % (url, "\n    ".join(re.sub(r"sprop[^;\s]*=[^;\s]+", "sprop=...", t).splitlines()))); return t
    except OSError as e: say("DESCRIBE %s: %s" % (url, e)); return ""


def codec(b):
    """container and codec of a recording's beginning"""
    if b[4:8] == b"ftyp": return "MP4, " + ("its index is not at the beginning" if b"moov" not in b else "H.265" if b"hvc1" in b or b"hev1" in b else "H.264" if b"avc1" in b else "another codec")
    if b[:4] == b"RIFF": return "AVI (the app cannot play it)"
    at = next((i for i in range(1000) if b[i:i + 1] == b"\x47" and b[i + 188:i + 189] == b"\x47" and b[i + 376:i + 377] == b"\x47"), None)
    if at is None: return "unknown: " + b[:32].hex()
    pmt = None
    for i in range(at, len(b) - 188, 188):
        p = b[i:i + 188]; pid = (p[1] & 31) << 8 | p[2]
        if not p[1] & 0x40: continue
        k = 4 + (1 + p[4] if p[3] & 0x20 else 0)
        if pid == 0: t = p[k + 1 + p[k]:]; pmt = (t[10] & 31) << 8 | t[11]
        elif pid == pmt:
            t = p[k + 1 + p[k]:]; end = 3 + ((t[1] & 15) << 8 | t[2]) - 4; o = 12 + ((t[10] & 15) << 8 | t[11]); kinds = []
            while o + 5 <= end: kinds.append({0x1B: "H.264", 0x24: "H.265", 0x0F: "AAC"}.get(t[o], hex(t[o]))); o += 5 + ((t[o + 3] & 15) << 8 | t[o + 4])
            return "MPEG-TS, " + " + ".join(kinds)
    return "MPEG-TS"


def numbered(name, base):
    """the other kind that the app knows: ?custom=1&cmd=, with XML"""
    cmd = lambda n: get(base + "/?custom=1&cmd=%d" % n, n=4 << 20)[2].decode("utf-8", "replace")
    t = cmd(3012)
    if "<Cmd>3012<" not in t: say("no numbered commands either:", repr(t[:200])); return False
    say("numbered commands. Software:", "".join(re.findall("<String>(.*?)<", t)))
    link = (re.findall("<MovieLiveViewLink>(.*?)<", cmd(2019)) or ["rtsp://%s/xxx.mov" % name])[0]; t = rtsp(name, link)
    try: paths = re.findall("<FPATH>(.*?)<", cmd(3015))
    finally: say("told to go on recording:", get(base + "/?custom=1&cmd=2001&par=1")[0])       # it stops when it is asked for its list
    say(len(paths), "files, in", sorted({p.replace("\\", "/").rsplit("/", 1)[0] for p in paths}))
    films = sorted((p.replace("\\", "/") for p in paths if re.search(r"\.(mp4|mov|ts)$", p, re.I)), key=lambda p: p.split("/")[-1]); clip = "none"
    for path in ["/" + films[-2], films[-2][2:]] if len(films) > 1 else []:       # the last one is still being written
        code, h, b = get(base + path, 0); clip = codec(b) if code in (200, 206) else "not given out"; at = b.find(b"avc1", 40)
        say("recording %s: %s, %s" % (path, code, clip), "%d x %d" % (b[at + 28] << 8 | b[at + 29], b[at + 30] << 8 | b[at + 31]) if at > 0 else "")
        if code in (200, 206): break
    say("\nLive picture: %s. Recordings: %s." % (next((c for c in ("H264", "H265", "JPEG") if c in t.upper()), "not seen"), clip)); return True


def main():
    good = []
    for ip in sys.argv[1:] or USUAL:
        name, _, moved = ip.partition(":")               # address:port is for the tests
        ports = [p for p in (80, 443, 5000, 7878, 8080, 8081, 8554) if is_open(name, p)] if not moved else [int(moved)]
        if not ports: print(ip, "is not there"); continue
        say(ip, "has open ports", ports)
        if 80 not in ports and not moved: continue
        base = "http://" + ip
        d = ask(base, "getproductinfo") or ask(base, "getdeviceattr")
        if not isinstance(d, dict) or "result" not in d:
            if numbered(name, base): good.append(ip)
            continue
        good.append(ip); ask(base, "getdeviceattr"); ask(base, "getsdinfo")
        media = (ask(base, "getmediainfo") or {}).get("info") or {}
        urls = media.get("rtsps") or [media.get("rtsp") or "rtsp://%s" % name]
        t = rtsp(name, urls[0])
        if "200 OK" not in t: ask(base, "enterrecorder"); t = rtsp(name, urls[0])
        for u in urls[1:]: rtsp(name, u)
        first = None
        for folder in ("loop", "emr", "park", "event"):
            info = (ask(base, "getfilelist?folder=%s&start=0&end=4" % folder) or {}).get("info")
            files = [f for part in (info if isinstance(info, list) else [info]) if isinstance(part, dict) for f in part.get("files") or []]
            if folder == "loop" and files: first = files[min(1, len(files) - 1)].get("name") or files[0].get("path")      # the newest one is still being written
        clip = "none"
        if first:
            for path in (first, re.sub(r"^/mnt/[^/]*", "", first)):
                code, h, b = get(base + "/" + path.lstrip("/") if path[0] != "/" else base + path, 0)
                clip = codec(b) if code in (200, 206) else "not given out"
                say("recording %s: %s, Content-Range %s, %s" % (path, code, h.get("Content-Range") if h else None, clip))
                if code in (200, 206): break
        live = next((c for c in ("H264", "H265", "JPEG") if c in t.upper()), "not seen")
        say("\nLive picture: %s. Recordings: %s." % (live, clip))
        say("The app needs H.264 for both. If one is H.265, look for a setting such as \"video format\" or \"encoding\" in the camera or in its own app." if "H265" in live or "H.265" in clip else "")
    if not good: say("\nNo camera of the kind that the app knows was found. Is this computer on the dashcam's Wi-Fi?")
    open("dashcam-report.txt", "w").write("\n".join(lines) + "\n"); print("\nWritten to dashcam-report.txt")


if __name__ == "__main__": main()
