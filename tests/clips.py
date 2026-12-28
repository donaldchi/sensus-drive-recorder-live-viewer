"""Makes the recordings that the pretended camera has, with FFmpeg: into build/clips, once."""
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TO = os.path.join(ROOT, "build", "clips")
x264 = lambda more: ["-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "ultrafast", "-g", "25", "-bf", "0", *more]
SOUND = ["-f", "lavfi", "-i", "sine=440"]
CLIPS = {
    "loop/20261228_101500_F.ts": ("1920x1080", 12, [*x264(["-b:v", "6M"]), "-c:a", "aac", "-shortest"]),
    "loop/20261228_101500_R.ts": ("1280x720", 6, [*x264(["-x264-params", "slices=4"]), "-an"]),
    "loop/20261228_101200_F.mp4": ("1920x1080", 8, [*x264([]), "-c:a", "aac", "-shortest"]),
    "loop/20261228_100900_F.mp4": ("640x360", 8, [*x264([]), "-c:a", "aac", "-shortest", "-movflags", "+faststart"]),
    "loop/20261228_100600_F.ts": ("640x360", 3, ["-c:v", "libx265", "-preset", "ultrafast", "-x265-params", "log-level=none", "-an"]),
    "loop/20261228_100300_F.mp4": ("640x360", 3, ["-c:v", "libx265", "-preset", "ultrafast", "-x265-params", "log-level=none", "-tag:v", "hvc1", "-an"]),
    "loop/20261228_100000_F.avi": ("640x360", 2, ["-c:v", "mjpeg", "-an"]),
    "live.h264": ("640x360", 8, [*x264(["-b:v", "3M"]), "-an", "-bsf:v", "h264_mp4toannexb"]),
    "live.hevc": ("640x360", 6, ["-c:v", "libx265", "-preset", "ultrafast", "-x265-params", "log-level=none:bframes=0:keyint=25", "-an", "-f", "hevc"]),
}


def make():
    def one(item):
        name, (size, s, how) = item
        out = os.path.join(TO, name)
        if os.path.exists(out): return
        os.makedirs(os.path.dirname(out), exist_ok=True)
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=size=%s:rate=25" % size, *SOUND, "-t", str(s), *how, *(["-map", "0:v"] if "-an" in how else []), out], check=True, stderr=subprocess.DEVNULL)
    with ThreadPoolExecutor() as pool: list(pool.map(one, CLIPS.items()))
    p = os.path.join(TO, "event", "20261228_101000_F.JPG")
    if not os.path.exists(p):
        os.makedirs(os.path.dirname(p), exist_ok=True)
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=size=640x360", "-frames:v", "1", p], check=True, stderr=subprocess.DEVNULL)
    # a half-finished one, and one with the camera's own bytes behind each megabyte
    p = os.path.join(TO, "loop", "20261228_102000_F.mp4")
    if not os.path.exists(p): open(p, "wb").write(b"\0\0\0\x18ftypmp42" + b"\0" * 12 + b"\0\0\0\0mdat" + b"\7" * 90000)
    p = os.path.join(TO, "emr", "20261228_095900_F.ts")
    if not os.path.exists(p):
        os.makedirs(os.path.dirname(p), exist_ok=True)
        b = open(os.path.join(TO, "loop/20261228_101500_R.ts"), "rb").read(); n = 188 * 1500
        open(p, "wb").write(b"".join(b[i:i + n] + b"SKIPLIGOGPSINFO" + b"\x47" * 9 for i in range(0, len(b), n)))
    return TO


if __name__ == "__main__": print(make())
