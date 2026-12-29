#!/usr/bin/env python3
"""The page (qml/) in Qt 6, with made-up states: does each tap give the right command, does the picture go to the right place, does Qt complain?
Writes docs/*.png. A unit has Qt 5.1, which is stricter in some things: see README.md.

  python tests/test_page.py        needs: pip install PySide6-Essentials"""
import json
import os
import sys

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen"); os.environ.setdefault("QT_QUICK_BACKEND", "software")
if os.path.isdir("C:/Windows/Fonts"): os.environ.setdefault("QT_QPA_FONTDIR", "C:/Windows/Fonts")      # Japanese letters in docs/*.png
from PySide6.QtCore import QObject, QPoint, QPointF, Qt, QUrl, qInstallMessageHandler  # noqa: E402
from PySide6.QtGui import QColor, QGuiApplication, QPainter  # noqa: E402
from PySide6.QtQuick import QQuickItem, QQuickView  # noqa: E402
from PySide6.QtTest import QTest  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
said = []
qInstallMessageHandler(lambda kind, where, text: said.append(text))
app = QGuiApplication([])
view = QQuickView(); view.setColor(QColor("#0b0d10")); view.setSource(QUrl.fromLocalFile(ROOT + "/qml/main.qml")); view.show()
root = view.rootObject(); assert root, said
asked = []; root.command.connect(lambda a, b: asked.append((a, b))); root.fullScreenAsked.connect(lambda: asked.append("full"))
STATUS = dict(state=1, ip="", lenses=2, lens=0, still=-1, folder=0, more=0, begun=0, paused=0, pos=0, len=0, w=1920, h=1080, model="Dashcam 5101", note="")
FILES = [["sd//Video/2026122810%02d00_%s.TS" % (59 - i // 2, "RF"[i % 2]), "2026122810%02d00" % (59 - i // 2), 45951, 0, 1 - i % 2] for i in range(20)] + [["sd//Photo/x.JPG", "", 200, 1, 0]]


def status(**k): STATUS.update(k); root.setProperty("status", json.dumps(STATUS)); root.setProperty("pos", STATUS.get("pos", 0)); app.processEvents()      # the place: on its own, as view/shell.cpp does
def place(state):
    for k, v in zip(("safeX", "safeY", "safeWidth", "safeHeight", "freeY", "layoutState"), {3: (8, 320, 748, 576, 499, 3), 4: (10, 56, 748, 856, 56, 4)}[state]): root.setProperty(k, v)
    app.processEvents()
def seen(o):
    return o.isVisible()
def find(name=None, text=None):
    def walk(i):
        yield i
        for c in i.childItems(): yield from walk(c)
    got = [i for i in walk(root) if seen(i) and (i.objectName() == name if name else i.property("text") == text)]
    assert got, "%s is not there" % (name or text)
    return got[0]
def middle(i): return i.mapToScene(QPointF(i.width() / 2, i.height() / 2)).toPoint()
def tap(name=None, text=None):
    asked.clear(); QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, middle(find(name, text))); app.processEvents(); return [a for a in asked if a == "full" or a[0] < 20]
def picture(name):
    QTest.qWait(60); im = view.grabWindow()
    if root.property("video") and STATUS["state"] != 6:                         # screen.c draws it there
        x, y, w, h = map(int, root.property("box").split()); ph = min(h, w * 9 // 16); pw = ph * 16 // 9; p = QPainter(im); p.fillRect(x + (w - pw) // 2, y + (h - ph) // 2, pw, ph, QColor("#46606e"))
        x, y, w, h = map(int, root.property("pipBox").split())
        ph = min(h, w * 9 // 16); pw = ph * 16 // 9
        if w: p.fillRect(x + (w - pw) // 2, y + (h - ph) // 2, pw, ph, QColor("#5a4a3a"))
        p.end()
    im.save("%s/docs/%s.png" % (ROOT, name))


place(4); status(state=0); picture("looking")
assert "Wi-Fi" in find("says").property("text")
tap("type")
for k in "192.168.0.300<<<1": tap(text=k)
assert find("address").property("text") == "192.168.0.1", find("address").property("text")
picture("address")
assert tap("save") == [(9, 0xC0A80001 - (1 << 32))], asked
status(state=1); root.setProperty("files", json.dumps(FILES)); picture("recordings")
assert find("rows").property("count") == 13          # a day, ten moments of front and rear, no day, a photo
assert tap(text="イベント") == [(7, 3)]
status(more=100); f = find("rows"); f.setProperty("contentY", f.property("contentHeight") - f.height()); app.processEvents()
assert tap("more") == [(8, 0)]
f.setProperty("contentY", 0); app.processEvents()
assert tap(text="10:59:00") == [(3, 1)] and (20, 10 << 16 | 132) in asked and (21, 748 << 16 | 421) in asked, asked      # the front one
status(state=4, begun=1, pos=21, len=60); picture("recording")
assert "フロント" in find("title").property("text")
assert tap("pause") == [(5, 1)]
status(paused=1); assert tap("pause") == [(5, 0)]; status(paused=0)
assert tap(text="+10") == [(6, 31000)]
got = tap("grip"); assert len(got) == 1 and got[0][0] == 6 and abs(got[0][1] - 30000) < 1000, got
assert tap("older") == [(3, 2)]
status(state=6, note="This recording is in H.265. This car can only show H.264. The camera may have a setting for it."); assert "H.265" in find("wait").property("text"); picture("cannot")
assert tap("pause") == [(3, 2)]
assert tap("back") == [(4, 0)] and (21, 421) in asked, asked
status(state=1, note="")
assert tap("live") == [(2, 0)]
status(state=3); picture("live")
assert tap("rear") == [(2, 1)]
status(lens=1, still=0); picture("live_pip")                                    # the front as it was, small: a tap makes it large
assert root.property("pipBox") == "10 447 748 357" and root.property("box") == "10 56 748 357", (root.property("pipBox"), root.property("box"))      # one above the other
assert tap("pip") == [(2, 0)]
status(lens=0, still=-1)
tap("liveBack"); status(state=1, numbered=1); QTest.qWait(80); assert tap(text="写真") == [(7, 3)]; assert tap(text="走行") == [(7, 0)]
status(numbered=0); tap("live"); status(state=3)
place(3); assert root.property("box") == "8 499 748 397", root.property("box")
picture("tile_live")
asked.clear(); QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, QPoint(300, 700)); app.processEvents(); assert "full" in asked, asked
place(4); tap("liveBack"); status(state=1); place(3); picture("tile")
assert tap("tileLive") == [(2, 0)]
status(state=0, note="The camera is gone."); assert root.property("watching") == 0
asked.clear(); root.setProperty("layoutState", 2); app.processEvents(); assert (10, 0) in asked
# the DR2 as it is in the car, for docs/: the list, live with the other lens small, and a recording
DR2F = []
for k in range(8):
    t = "20261228%02d%02d%02d" % (21, 43 - k, 5 if k % 2 else 0)
    for side in "RF": DR2F.append(["/tmp/SD0/cont_rec/REC_%s_%s.MP4" % (t, side), t, 0, 0, side == "R"])
place(4); status(state=1, dr2=1, model="DR2-F", rec="recording", ip="192.168.42.1", folder=0, more=0, numbered=0, note="", lens=0, still=-1)
root.setProperty("files", json.dumps(DR2F)); root.setProperty("watching", 0); app.processEvents(); picture("dr2_list")
tap("live"); status(state=3, lens=0, still=1); picture("dr2_live")
tap("liveBack"); status(state=1, still=-1); tap(text="21:43:00"); status(state=4, begun=1, pos=12, len=0, rec="stopped"); picture("dr2_recording")
tap("back"); status(state=1, rec="recording"); place(3); picture("dr2_tile")
bad = [s for s in said if "Injection of parameters" not in s and "getthumbnail" not in s and "Connection refused" not in s and "font" not in s.lower() and "propagateSizeHints" not in s]
assert not bad, bad
print("page: ok")
