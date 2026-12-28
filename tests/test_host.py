#!/usr/bin/env python3
"""The app's code for the camera, built for this PC, against the pretended camera: does it list, play, jump and show live what it should?
What goes to the decoder is decoded with FFmpeg and compared with the recording, picture by picture.

  python tests/test_host.py [story] [-v]        needs: ffmpeg, clang (or gcc: CC=gcc)"""
import glob
import json
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import clips  # noqa: E402
import fakecam  # noqa: E402
import fakedr2  # noqa: E402

OUT = os.path.join(ROOT, "build", "host")
FIND, LIVE, CLIP, STOP, PAUSE, JUMP, FOLDER, MORE, ADDRESS, SHOWN = range(1, 11)
LOOKING, READY, OPENING, IS_LIVE, IS_CLIP, ENDED, FAILED = range(7)
PORT = {}


def build():
    os.makedirs(OUT, exist_ok=True)
    src = [os.path.join(ROOT, "core", f + ".c") for f in "util json http es rtsp clip pace dr2 cam".split()]
    cc = os.environ.get("CC", "clang")
    subprocess.run([cc, "-std=gnu11", "-g", "-O1", "-Wall", "-Wextra", "-fshort-wchar", *([] if cc == "gcc" else ["-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]), "-o", OUT + "/host", HERE + "/pl_pc.c", *src, "-lpthread"], check=True)


def frames(path):
    """a sum for each picture"""
    r = subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-map", "0:v", "-fps_mode", "passthrough", "-f", "framemd5", "-"], capture_output=True, text=True)
    return [ln.split(",")[-1].strip() for ln in r.stdout.splitlines() if ln and ln[0] != "#"]


def go(name, *commands, at="192.168.169.1", **cam):
    n = PORT[name]
    c = fakecam.Camera(clips.TO, 20000 + 80 + 100 * n, 20000 + 100 * n + 54, live=clips.TO + "/live.h264", **cam)
    out = "%s/%s.h264" % (OUT, name)
    r = subprocess.run([OUT + "/host", out, *["%d %d %d" % x for x in commands]], capture_output=True, text=True, env=dict(os.environ, PORTS=str(20000 + 100 * n), CAMERA_AT=at))
    c.close()
    if "-v" in sys.argv: print(r.stderr)
    assert r.returncode == 0 and "ERROR a picture" not in r.stderr, r.stderr[-3000:]
    lines = [json.loads(x) for x in r.stdout.splitlines()]
    return lines[:-1], lines[-1], out, r.stderr, c


LIST = sorted((os.path.basename(p) for p in glob.glob(clips.TO + "/loop/*")), reverse=True)
def number(files, name): return next(i for i, f in enumerate(files) if f[0].endswith(name))
ORDER = ["20261228_102000_F.mp4", "20261228_101500_R.ts", "20261228_101500_F.ts", "20261228_101200_F.mp4", "20261228_100900_F.mp4", "20261228_100600_F.ts", "20261228_100300_F.mp4", "20261228_100000_F.avi"]
def nr(name): return ORDER.index(name)


def lists():
    s, f, _, log, c = go("lists", (0, 0, 1200), (FOLDER, 3, 500))
    assert s[0]["state"] == READY and s[0]["ip"] == "192.168.169.1" and s[0]["model"] == 'PRETEND "1"' and s[0]["lenses"] == 2, s
    assert [x[0].split("/")[-1] for x in f] == ["20261228_101000_F.JPG"] and f[0][3] == 1 and f[0][1] == "20261228101000", f
    s, f, _, log2, c = go("lists", (0, 0, 1200), (FOLDER, 2, 400), (FOLDER, 0, 500))
    assert [x[0].split("/")[-1] for x in f] == ORDER, f
    assert [x[4] for x in f] == [0, 1, 0, 0, 0, 0, 0, 0] and f[1][1] == "20261228101500" and f[2][2] == os.path.getsize(clips.TO + "/loop/" + ORDER[2]) // 1024, f
    assert s[1]["state"] == READY and s[1]["note"] == "", s[1]
    assert "secret" not in log + log2 and not [a for a in c.asked if "playback" in a or "setparam" in a], c.asked


def whole(name, clip, ms, **cam):
    s, _, out, log, _ = go(name, (0, 0, 1000), (CLIP, nr(clip), 1500), (0, 0, ms), **cam)
    a, b = frames(clips.TO + "/loop/" + clip), frames(out)
    assert s[1]["state"] == IS_CLIP and s[1]["begun"] == 1 and s[2]["state"] == ENDED, s
    assert abs(s[1]["len"] - len(a) / 25) <= 1, (s[1], len(a))
    times = [int(x) for x in re.findall(r"^picture (\d+)", log, re.M)]
    took, want = (times[-1] - times[0]) / 1000, (len(a) - 1) / 25
    assert abs(took - want) < 0.5, "%.1f s for %.1f s" % (took, want)
    return a, b


def ts():
    a, b = whole("ts", ORDER[2], 12500); assert a == b, (len(a), len(b))
def ts_slices():
    a, b = whole("ts_slices", ORDER[1], 6500); assert a == b, (len(a), len(b))
def mp4():
    a, b = whole("mp4", ORDER[3], 8500); assert a == b, (len(a), len(b))
def mp4_front():
    a, b = whole("mp4_front", ORDER[4], 8500); assert a == b, (len(a), len(b))
def mounted():
    a, b = whole("mounted", ORDER[1], 6500, style="mnt"); assert a == b, (len(a), len(b))
def no_range():
    """a camera that always sends the file from its beginning still plays"""
    s, _, out, _, _ = go("no_range", (0, 0, 1000), (CLIP, nr(ORDER[1]), 8500), ranges=False)
    a, b = frames(clips.TO + "/loop/" + ORDER[1]), frames(out)
    assert s[1]["state"] == ENDED and a == b, (s, len(a), len(b))
def breaks():
    """the connection ends in the middle, once"""
    s, _, out, log, _ = go("breaks", (0, 0, 1000), (CLIP, nr(ORDER[2]), 14500), cut=4000000)
    a, b = frames(clips.TO + "/loop/" + ORDER[2]), frames(out)
    assert "broke" in log and s[1]["state"] == ENDED and len(a) - 26 <= len(b) <= len(a) and set(b) <= set(a), (s, len(a), len(b))
def breaks_mp4():
    s, _, out, log, _ = go("breaks_mp4", (0, 0, 1000), (CLIP, nr(ORDER[3]), 11000), cut=6000000)
    a, b = frames(clips.TO + "/loop/" + ORDER[3]), frames(out)
    assert s[1]["state"] == ENDED and set(b) == set(a), (s, len(a), len(b))
def extras():
    """a camera's own bytes between the packets"""
    s, f, out, _, _ = go("extras", (0, 0, 1000), (FOLDER, 1, 500), (CLIP, 0, 8000))
    a, b = frames(clips.TO + "/loop/" + ORDER[1]), frames(out)
    assert s[2]["state"] == ENDED and a == b, (s, len(a), len(b))
def jump(name, clip):
    s, _, out, _, _ = go(name, (0, 0, 1000), (CLIP, nr(clip), 1500), (JUMP, 5000, 700), (PAUSE, 1, 300), (0, 0, 1000), (PAUSE, 0, 1000), (JUMP, 0, 600))
    a, b = frames(clips.TO + "/loop/" + clip), frames(out)
    assert 4 <= s[2]["pos"] <= 6 and s[3]["paused"] == 1 and s[3]["pos"] == s[4]["pos"] and 5 <= s[5]["pos"] <= 7 and s[6]["pos"] <= 1, s
    assert set(b) <= set(a) and len(b) < 160, (len(a), len(b), len(set(b) - set(a)))
def jump_ts(): jump("jump_ts", ORDER[2])
def jump_mp4(): jump("jump_mp4", ORDER[3])


def cannot():
    s, _, _, _, _ = go("cannot", (0, 0, 1000), *[(CLIP, nr(ORDER[i]), 900) for i in (5, 6, 7, 0)], (STOP, 0, 200))
    assert [x["state"] for x in s[1:]] == [FAILED] * 4 + [READY], s
    assert "H.265" in s[1]["note"] and "H.265" in s[2]["note"] and "AVI" in s[3]["note"] and "読めません" in s[4]["note"], s
def live():
    s, _, out, log, c = go("live", (0, 0, 1000), (LIVE, 0, 3000), (LIVE, 1, 2000), (STOP, 0, 500))
    a, b = frames(clips.TO + "/live.h264"), frames(out)
    assert [x["state"] for x in s] == [READY, IS_LIVE, IS_LIVE, READY] and s[1]["w"] == 640 and s[2]["lens"] == 1, s
    assert len(b) > 100 and set(b) <= set(a), (len(b), len(set(b) - set(a)))
    assert c.sessions == 2 and [x for x in c.asked if "switchcam&value=1" in x] and "gap" not in log and "RTSP TEARDOWN" in c.asked, c.asked
def numbered():
    """a camera with numbered commands"""
    s, f, _, log, c = go("numbered", (0, 0, 1000), (FOLDER, 3, 500), (FOLDER, 1, 500), (FOLDER, 0, 500), at="192.168.1.254", style="numbered", many=300)
    assert s[0]["state"] == READY and s[0]["ip"] == "192.168.1.254" and s[0]["numbered"] == 1 and s[0]["model"] == "Pretend-1S" and s[0]["lenses"] == 1, s
    assert [x[0].split("/")[-1].replace("_", "", 1) for x in f] == ORDER and [x[4] for x in f] == [0, 1, 0, 0, 0, 0, 0, 0], f
    assert f[1][1] == "20261228101500" and f[2][2] == os.path.getsize(clips.TO + "/loop/" + ORDER[2]) // 1024, f
    assert c.recording and c.stopped == 1, c.asked                        # one question for all folders, and it goes on recording
    assert not [a for a in c.asked if re.search(r"str=|cmd=(?!3012$|3015$|3016$|2019$|2001&par=1$)", a)], c.asked
    for d, name in ((1, "2026_1228_095900_F.ts"), (3, "2026_1228_101000_F.JPG")):
        s, f, _, _, c = go("numbered", (0, 0, 1000), (FOLDER, d, 300), at="192.168.1.254", style="numbered")
        assert [x[0].split("/")[-1] for x in f] == [name] and f[0][3] == (d == 3) and c.stopped == 1, f
    s, _, _, _, c = go("numbered", (0, 0, 1000), (FOLDER, 1, 300), (CLIP, 0, 900), at="192.168.1.254", style="numbered")
    assert s[2]["state"] == IS_CLIP and [a for a in c.asked if "2_EVENT" in a and "095900" in a], c.asked
    s, _, _, _, c = go("numbered", (0, 0, 1000), (FOLDER, 0, 500), at="192.168.1.254", style="numbered"); assert c.stopped == 2 and c.recording, c.asked
def numbered_mp4():
    a, b = whole("numbered_mp4", ORDER[3], 8500, at="192.168.1.254", style="numbered"); assert a == b, (len(a), len(b))
def numbered_live():
    s, _, out, log, c = go("numbered_live", (0, 0, 1000), (LIVE, 0, 3000), (STOP, 0, 500), at="192.168.1.254", style="numbered")
    a, b = frames(clips.TO + "/live.h264"), frames(out)
    assert [x["state"] for x in s] == [READY, IS_LIVE, READY] and s[1]["w"] == 640, s
    assert len(b) > 60 and b == a[:len(b)] and "gap" not in log, (len(b), len(set(b) - set(a)))
def hasty():
    """live is tapped before the list has come: the list comes afterwards"""
    s, f, _, _, c = go("hasty", (0, 0, 700), (LIVE, 0, 1500), (STOP, 0, 2500), at="192.168.1.254", style="numbered", slow=1.2)
    assert s[1]["state"] == IS_LIVE and s[2]["state"] == READY and len(f) == len(ORDER) and c.recording and c.stopped == 1, (s, f)
def hasty_away():
    """the app is put away while the list comes: the camera still records afterwards"""
    _, _, _, _, c = go("hasty_away", (0, 0, 700), (SHOWN, 0, 2000), at="192.168.1.254", style="numbered", slow=1.2)
    assert c.recording and c.stopped == 1, c.asked
def stalled():
    """something else has stopped the recording: the live picture stalls, and comes back"""
    s, _, out, log, c = go("stalled", (0, 0, 1000), (LIVE, 0, 10000), (STOP, 0, 300), at="192.168.1.254", style="numbered", deaf=1)
    assert s[1]["state"] == IS_LIVE and c.sessions == 2 and c.recording and len(frames(out)) > 50, (s, log[-1500:])
def live_h265():
    s, _, _, _, _ = go("live_h265", (0, 0, 1000), (LIVE, 0, 1000), codec="H265")
    assert s[1]["state"] == FAILED and "H265" in s[1]["note"], s
def hidden():
    """put away and taken out again: the live picture comes back, a recording waits where it was"""
    s, _, _, log, c = go("hidden", (0, 0, 1000), (LIVE, 0, 1200), (SHOWN, 0, 700), (SHOWN, 1, 1500), (CLIP, nr(ORDER[2]), 3200), (SHOWN, 0, 500), (SHOWN, 1, 700), (PAUSE, 0, 1000))
    assert s[1]["state"] == IS_LIVE and s[3]["state"] == IS_LIVE and c.sessions == 2, s
    assert s[6]["state"] == IS_CLIP and s[6]["paused"] == 1 and s[7]["pos"] >= s[4]["pos"], s
def nobody():
    s, _, _, _, _ = go("nobody", (0, 0, 1500), at="10.9.8.7"); assert s[0]["state"] == LOOKING and not s[0]["ip"], s
def typed():
    s, _, _, _, _ = go("typed", (0, 0, 500), (ADDRESS, 0x0A090807, 2000), at="10.9.8.7"); assert s[1]["state"] == READY and s[1]["ip"] == "10.9.8.7", s


# ---- the DR2 ----
DR2 = "/tmp/SD0/cont_rec/REC_2026_12_28_"
def go_dr2(name, *commands, env={}, **kw):
    off = 20000 + 100 * PORT[name]
    d = fakedr2.Dr2(clips.TO + "/live.h264", off, **kw)
    out = "%s/%s.h264" % (OUT, name)
    r = subprocess.run([OUT + "/host", out, *["%d %d %d" % x for x in commands]], capture_output=True, text=True, env=dict(os.environ, PORTS=str(off), CAMERA_AT="192.168.42.1", **env))
    d.close()
    if "-v" in sys.argv: print(r.stderr)
    assert r.returncode == 0 and "ERROR a picture" not in r.stderr, r.stderr[-3000:]
    assert not d.bad, d.bad                                               # nothing that could change how it records
    lines = [json.loads(x) for x in r.stdout.splitlines()]
    return lines[:-1], lines[-1], out, r.stderr, d
def ids(d): return [i for i, _ in d.asked]
def dr2_list():
    s, f, _, log, d = go_dr2("dr2_list", (0, 0, 2000))
    assert s[0]["state"] == READY and s[0]["dr2"] == 1 and s[0]["model"] == "DR2-F" and s[0]["lenses"] == 2 and s[0]["ip"] == "192.168.42.1" and s[0]["rec"] in ("recording", "stop"), s
    assert [x[0] for x in f] == [DR2 + "17_43_21_F.MP4", DR2 + "17_42_21_F.MP4", DR2 + "17_42_21_R.MP4", DR2 + "17_41_21_F.MP4"], f
    assert [x[4] for x in f] == [0, 0, 1, 0] and f[0][1] == "20261228174321", f
    assert d.mode == "main" and ids(d)[:2] == [257, 2052] and 2055 in ids(d) and ids(d).index(2054) > ids(d).index(1285), d.asked      # the DR2 does not record in the mode for files
def dr2_play():
    s, _, out, log, d = go_dr2("dr2_play", (0, 0, 2000), (CLIP, 0, 16000), (STOP, 0, 800))
    a, b = frames(clips.TO + "/live.h264"), frames(out)
    assert s[1]["state"] == ENDED and s[1]["pos"] >= 7 and s[2]["state"] == READY, s
    assert len(b) >= len(a) - 3 and set(b) <= set(a), (len(a), len(b))
    assert "RTSP TEARDOWN" in d.cam.asked and d.mode == "main", (d.cam.asked, d.asked[-5:])
def dr2_bursty():
    """pictures that come a second at a time go out one by one, at an even pace, none left out"""
    s, _, out, log, d = go_dr2("dr2_bursty", (0, 0, 2000), (CLIP, 0, 16000), bursty=True)
    times = [int(x) for x in re.findall(r"^picture (\d+)", log, re.M)]
    gaps = [b - a for a, b in zip(times[10:], times[11:])]
    assert s[1]["state"] == ENDED and len(times) >= 199 and max(gaps) < 90 and log.count("ran dry") <= 1, (s[1], len(times), sorted(gaps)[-5:], re.findall(r".*pace.*", log))
def dr2_play_sub():
    """a DR2 that gives recordings only in the mode for files: refused once in the usual mode, then played in that one"""
    s, _, out, log, d = go_dr2("dr2_play_sub", (0, 0, 2000), (CLIP, 0, 16000), (CLIP, 2, 16000), play_in_sub=True)
    assert s[1]["state"] == ENDED and s[2]["state"] == ENDED and d.mode == "main", (s, d.asked[-8:])
    assert d.cam.asked.count("RTSP DESCRIBE") == 3, d.cam.asked                       # the second goes there at once
def dr2_alive():
    """the camera would end the session after 7 quiet seconds (the real one: 25): the app keeps it alive"""
    s, _, _, _, d = go_dr2("dr2_alive", (0, 0, 2000), (0, 0, 14000), idle=7)
    assert not d.shut and 2051 in ids(d) and s[1]["state"] == READY, (d.asked, s)
def dr2_lost():
    """the session ends on the camera's side while the list is shown: the list stays, and a recording gets a new session"""
    s, f, out, log, d = go_dr2("dr2_lost", (0, 0, 2500), (0, 0, 4000), (CLIP, 0, 16000), idle=3)
    assert len(f) == 4 and s[1]["state"] == READY and "the list stays" in log, (s, log[-1500:])
    assert s[2]["state"] == ENDED and ids(d).count(257) >= 2 and len(frames(out)) > 150, (s, d.asked)
def dr2_gone():
    """no list yet when the session ends: the app says why and waits, and starts another only when asked"""
    s, _, _, log, d = go_dr2("dr2_gone", (0, 0, 6000), idle=0.3, names=[])
    assert s[0]["state"] == LOOKING and "shutdown" in s[0]["note"] and ids(d).count(257) == 1, (s, d.asked)
def dr2_nat():
    """in the car the unit is behind its modem: .2, the camera's first address, is said with 261 before the list is asked for"""
    s, f, _, log, d = go_dr2("dr2_nat", (0, 0, 3000), client="192.168.42.2")
    assert len(f) == 4 and (261, "192.168.42.2") in d.asked and ids(d).count(1285) == 1, (s, d.asked)
def dr2_ls():
    """behind the modem, where port 8787 brings nothing: the list by 1282 (LS), without the mode for files"""
    s, f, _, log, d = go_dr2("dr2_ls", (0, 0, 3000), ls=True)
    assert len(f) == 4 and f[0][0] == DR2 + "17_43_21_F.MP4" and 2055 not in ids(d) and 1285 not in ids(d) and d.mode == "main", (f, d.asked)
    assert "DR2 evt_rec: 1" in log, log[-2000:]
    s, f, _, log, d = go_dr2("dr2_ls", (0, 0, 3000), (FOLDER, 1, 500), ls=True)
    assert [x[0] for x in f] == ["/tmp/SD0/evt_rec/EVT_2026_12_28_17_40_00_F.MP4"], f
def dr2_nat_next():
    """another address: the next one is kept, and the session ends; a new one tries it"""
    s, f, _, log, d = go_dr2("dr2_nat_next", (0, 0, 3000), client="192.168.42.3")
    assert not f and s[0]["state"] == LOOKING and "192.168.42.3" in s[0]["note"], (s, d.asked)
    s, f, _, log, d = go_dr2("dr2_nat_next", (0, 0, 3000), client="192.168.42.3", env={"SEEN_AS": "192.168.42.3"})
    assert len(f) == 4 and (261, "192.168.42.3") in d.asked, (s, d.asked)
def dr2_hidden():
    """put away: the camera goes back to how it was, and the session ends"""
    s, _, _, _, d = go_dr2("dr2_hidden", (0, 0, 2000), (CLIP, 0, 1500), (SHOWN, 0, 2500))
    assert s[1]["state"] == IS_CLIP and d.mode == "main" and ids(d)[-1] == 258, d.asked
def dr2_live():
    """the live picture is H.265: its units reach live.c whole, and are those that were sent; back to the front lens afterwards"""
    s, _, out, log, d = go_dr2("dr2_live", (0, 0, 2000), (LIVE, 1, 3000), (LIVE, 0, 1500), (STOP, 0, 800), live=clips.TO + "/live.hevc")
    a, b = frames(clips.TO + "/live.hevc"), frames(out)
    assert s[1]["state"] == IS_LIVE and s[1]["lens"] == 1 and s[1]["still"] == 0 and "still of the other lens" in log, s[1]      # the front seen first, for the small window
    assert s[2]["state"] == IS_LIVE and s[2]["lens"] == 0 and s[2]["still"] == 1 and "still kept" in log, s[2]      # the other lens: the same stream, a still of the rear
    assert s[3]["state"] == READY and s[3]["still"] == -1 and not d.rtsp_on and d.preview == "front" and d.cam.sessions == 1, (s, d.cam.sessions, d.asked)
    assert (2049, "preview_rear") in d.asked and (2049, "rtsp;off") in d.asked and (2050, "liveview") in d.asked, d.asked
    assert len(b) > 60 and b == a[:len(b)], (len(a), len(b))


STORIES = [lists, ts, ts_slices, mp4, mp4_front, mounted, no_range, breaks, breaks_mp4, extras, jump_ts, jump_mp4, cannot, live, numbered, numbered_mp4, numbered_live, hasty, hasty_away, stalled, live_h265, hidden, nobody, typed, dr2_list, dr2_play, dr2_bursty, dr2_play_sub, dr2_alive, dr2_lost, dr2_gone, dr2_nat, dr2_ls, dr2_nat_next, dr2_hidden, dr2_live]
PORT.update({f.__name__: i for i, f in enumerate(STORIES)})

if __name__ == "__main__":
    clips.make(); build()
    chosen = [f for f in STORIES if f.__name__ in sys.argv] or STORIES

    def one(f):
        try: f(); return None
        except AssertionError as e: return str(e)[:3000]
    with ThreadPoolExecutor(len(chosen)) as pool: done = list(pool.map(one, chosen))
    for f, bad in zip(chosen, done): print("%-11s %s" % (f.__name__, "FAILED: " + bad if bad else "ok"))
    sys.exit(any(done))
