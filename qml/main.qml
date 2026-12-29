// DR2 Viewer - the page. The window covers all 768 x 1024 pixels, see-through. shell.cpp sets the properties below, and screen.c draws the
// camera's picture over this page, at the place that it is told here (20, 21; the small window of the other lens: 22, 23): so nothing of
// the page can be on top of a picture. On the unit the page is laid over the home screen so that black shows through and filled middle
// colours come out nearly white: lines and text on black, blue for what is chosen, red for recording and live.
import QtQuick 2.0

Item {
    id: plane
    width: 768; height: 1024

    property int safeX: 0                         // the app's place on the screen
    property int safeY: 0
    property int safeWidth: 0
    property int safeHeight: 0
    property int freeY: 0                         // on the home screen the unit takes the touches above this
    property int layoutState: 0                   // 2: closed on the home screen, 3: open there, 4: full view
    property string status: "{}"                  // cam_status in core/cam.c
    property string files: "[]"                   // cam_files: [path, "20261228101500", kB, photo, rear], the newest first
    property string logs: ""                      // the last lines of the log (log_recent in core/log.c)
    property bool showLog: false
    onShowLogChanged: command(24, showLog ? 1 : 0)
    property int pos: 0                           // the place in the recording, in s (on its own: see view/shell.cpp)
    property string appVersion: "0.2.5"
    signal fullScreenAsked()
    signal command(int what, int value)           // DO_... in core/cam.h; 20 to 23: where pictures go

    property bool shown: layoutState === 3 || layoutState === 4
    property bool full: layoutState === 4
    property var cam: JSON.parse(status)
    property var list: JSON.parse(files)
    property var rows: pairs(list)                // for the list: days, and front and rear of the same moment in one row
    property int state_: cam.state || 0           // 0 looking, 1 ready, 2 opening, 3 live, 4 a recording, 5 its end, 6 it failed
    property int watching: 0                      // 1: live, 2: a recording, 3: a photo
    property int chosen: -1                       // which one of the list
    property var item: watching > 1 && chosen >= 0 && chosen < list.length ? list[chosen] : null
    property bool typing: false
    property bool video: shown && (watching === 1 || watching === 2)
    property bool recording: cam.rec === "recording"

    // the colours
    property color ink: "#ffffff"
    property color quiet: "#9aa7b4"
    property color line: "#3a4550"
    property color blue: "#5fb2ff"
    property color red: "#ff5a5a"
    property color amber: "#f0a64b"

    onShownChanged: command(10, shown ? 1 : 0)
    onState_Changed: if (state_ === 0) watching = 0

    function live(lens) { watching = 1; command(2, lens) }
    function open(n) {
        if (n < 0 || n >= list.length) return
        chosen = n
        if (list[n][3]) { if (watching !== 3) command(4, 0); watching = 3 }
        else { watching = 2; command(3, n) }
    }
    function close() { watching = 0; command(4, 0) }
    function two(n) { return (n < 10 ? "0" : "") + n }
    function clock(s) { return Math.floor(s / 60) + ":" + two(s % 60) }
    function day(w) { return w ? Number(w.substr(4, 2)) + "月" + Number(w.substr(6, 2)) + "日" : "" }
    function time(w) { return w ? w.substr(8, 2) + ":" + w.substr(10, 2) + ":" + w.substr(12, 2) : "" }
    function small(path) { return cam.dr2 ? "" : cam.numbered ? web(path.replace(/\.[^.\/]*$/, ".THM")) : web("/app/getthumbnail?file=" + path) }
    function web(path) { return "http://" + cam.ip + (path.charAt(0) === "/" ? "" : "/") + path }
    function pairs(l) {
        var out = [], last = null, d = ""
        for (var i = 0; i < l.length; i++) {
            var f = l[i], dd = day(f[1])
            if (dd !== d) { d = dd; out.push({ h: dd || "日付なし" }); last = null }
            if (last && f[1] && last.w === f[1] && !f[3] && !last.photo && (f[4] ? last.r < 0 : last.f < 0)) { if (f[4]) last.r = i; else last.f = i; continue }
            last = { w: f[1], t: time(f[1]) || f[0].split("/").pop(), f: f[4] ? -1 : i, r: f[4] ? i : -1, photo: f[3], kb: f[2] }
            out.push(last)
        }
        return out
    }

    // where the pictures go
    // live in full view: two pictures one above the other, the lens that is live above and the other one below as it was last seen, with a
    // line between them that says which is which, and the buttons at the bottom. Nothing of Qt's can be over a picture: screen.c draws over it
    property bool liveFull: full && watching === 1
    property int capH: 34
    property int rowH: 84
    property int liveH: Math.floor((safeHeight - capH - rowH - 24) / 2)
    property int boxX: safeX
    property int boxY: full ? (liveFull ? safeY : safeY + 76) : freeY
    property int boxW: video && !showLog ? safeWidth : 0     // the log is under the picture otherwise
    property int boxH: full ? (liveFull ? liveH : 421) : safeHeight - (freeY - safeY)
    property string box: boxX + " " + boxY + " " + boxW + " " + boxH
    onBoxChanged: { command(20, boxX << 16 | boxY); command(21, boxW << 16 | boxH) }
    property bool pip: liveFull && cam.still >= 0 && cam.lenses > 1 && !showLog
    property int pipX: safeX
    property int pipY: safeY + liveH + capH
    property string pipBox: pip ? pipX + " " + pipY + " " + safeWidth + " " + liveH : "0 0 0 0"
    onPipBoxChanged: { command(22, pip ? pipX << 16 | pipY : 0); command(23, pip ? safeWidth << 16 | liveH : 0) }

    Rectangle {
        id: app
        objectName: "app"
        visible: plane.shown && plane.safeWidth > 0
        x: plane.safeX; y: plane.safeY; width: plane.safeWidth; height: plane.safeHeight
        color: "#000000"
        clip: true

        // ---- in the tile on the home screen ----
        Item {
            objectName: "tile"
            visible: !plane.full
            y: plane.freeY - plane.safeY; width: parent.width; height: parent.height - y
            Text { renderType: Text.NativeRendering;
                objectName: "tileText"
                visible: text !== ""
                width: parent.width - 72; x: 36; y: plane.video || plane.state_ === 0 ? (parent.height - height) / 2 : 46
                horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; color: plane.ink; font.pixelSize: 30
                text: plane.state_ === 0 ? (plane.cam.note || "ドラレコを探しています。車の Wi-Fi をドラレコ（Volvo_…）につないでください。") : plane.watching === 3 ? "タップして写真を見る"
                    : plane.video ? (plane.state_ === 6 ? plane.cam.note : plane.state_ === 2 || (plane.state_ === 4 && !plane.cam.begun) ? "お待ちください" : "") : (plane.cam.model || "ドラレコ")
            }
            Row {
                visible: !plane.video && plane.state_ !== 0
                anchors.horizontalCenter: parent.horizontalCenter; y: 96; spacing: 10
                Rectangle { width: 14; height: 14; radius: 7; y: 8; color: plane.recording ? plane.red : plane.quiet }
                Text { renderType: Text.NativeRendering; color: plane.recording ? plane.red : plane.quiet; font.pixelSize: 24; text: plane.recording ? "録画中" : "録画していません" }
            }
            MouseArea { anchors.fill: parent; onClicked: plane.fullScreenAsked() }
            Row {
                visible: !plane.watching && plane.state_ !== 0
                anchors.horizontalCenter: parent.horizontalCenter; y: 180; spacing: 24
                Btn { objectName: "tileLive"; width: 300; height: 110; on: true; size: 30; text: "ライブ"; onTapped: plane.live(plane.cam.lens || 0) }
                Btn { width: 300; height: 110; size: 30; text: "録画を見る"; onTapped: plane.fullScreenAsked() }
            }
        }

        // ---- full view: no camera yet ----
        Item {
            visible: plane.full && plane.state_ === 0 && !plane.typing
            anchors.fill: parent
            Rectangle { x: (parent.width - 120) / 2; y: 96; width: 120; height: 120; radius: 60; color: "transparent"; border.width: 3; border.color: plane.blue
                Text { renderType: Text.NativeRendering; anchors.centerIn: parent; color: plane.blue; font.pixelSize: 44; text: "Wi-Fi" } }
            Text { renderType: Text.NativeRendering; x: 36; y: 250; width: parent.width - 72; horizontalAlignment: Text.AlignHCenter; color: plane.ink; font.pixelSize: 38; text: "ドラレコを探しています" }
            Text { renderType: Text.NativeRendering;
                objectName: "says"
                x: 60; y: 320; width: parent.width - 120; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; color: plane.quiet; font.pixelSize: 26; lineHeight: 1.15
                text: (plane.cam.note ? plane.cam.note + "\n\n" : "") + "車の設定の Wi-Fi で、ドラレコ（DR2 なら Volvo_…）につないでください。そのあいだ、車は Wi-Fi でインターネットに接続できません。\n\nドラレコに同時につなげるのは 1 台だけです。スマホやナビがつながっていたら外してください。"
            }
            Btn { objectName: "again"; visible: !!plane.cam.note; anchors.horizontalCenter: parent.horizontalCenter; y: 640; width: 360; on: true; text: "もう一度つなぐ"; onTapped: plane.command(1, 0) }
            Btn { objectName: "type"; anchors.horizontalCenter: parent.horizontalCenter; y: plane.cam.note ? 740 : 640; width: 360; text: "アドレスを入力"; onTapped: plane.typing = true }
        }
        Address { visible: plane.full && plane.typing; anchors.fill: parent; onBack: plane.typing = false; onDone: { plane.typing = false; plane.command(9, ip) } }

        // ---- full view: the camera and its recordings ----
        Item {
            objectName: "browse"
            visible: plane.full && plane.state_ !== 0 && !plane.watching && !plane.typing
            anchors.fill: parent
            // what the camera is, and whether it records
            Text { renderType: Text.NativeRendering; x: 24; y: 18; color: plane.ink; font.pixelSize: 32; font.bold: true; text: plane.cam.model || "ドラレコ" }
            Row {
                x: 24; y: 62; spacing: 10
                Rectangle { width: 12; height: 12; radius: 6; y: 6; color: plane.recording ? plane.red : plane.quiet }
                Text { renderType: Text.NativeRendering; color: plane.recording ? plane.red : plane.quiet; font.pixelSize: 21; text: plane.recording ? "録画中" : "録画していません" }
            }
            // the live picture
            Rectangle {
                objectName: "live"
                x: 20; y: 104; width: parent.width - 40; height: 128; radius: 16
                color: liveTap.pressed ? "#16324d" : "transparent"; border.width: 2; border.color: liveTap.pressed ? "#9fd0ff" : plane.line
                Row {
                    x: 28; y: 22; spacing: 10
                    Rectangle { width: 14; height: 14; radius: 7; y: 5; color: plane.red }
                    Text { renderType: Text.NativeRendering; color: plane.red; font.pixelSize: 20; font.bold: true; text: "LIVE" }
                }
                Text { renderType: Text.NativeRendering; x: 28; y: 54; color: plane.ink; font.pixelSize: 34; text: "ライブ映像" }
                Text { renderType: Text.NativeRendering; x: 230; y: 64; color: plane.quiet; font.pixelSize: 22; text: plane.cam.lenses > 1 ? "フロント・リア" : "" }
                Text { renderType: Text.NativeRendering; anchors.right: parent.right; anchors.rightMargin: 30; anchors.verticalCenter: parent.verticalCenter; color: plane.blue; font.pixelSize: 44; text: ">" }
                MouseArea { id: liveTap; anchors.fill: parent; onClicked: plane.live(plane.cam.lens || 0) }
            }
            // the folders
            Row {
                id: tabs
                x: 20; y: 250
                property var names: plane.cam.dr2 ? ["常時録画", "イベント", "駐車中"] : plane.cam.numbered ? ["走行", "イベント", "駐車", "写真"] : ["走行", "保護", "駐車", "イベント"]
                Repeater {
                    model: tabs.names
                    Item {
                        width: (app.width - 40) / tabs.names.length; height: 64
                        Text { renderType: Text.NativeRendering; anchors.centerIn: parent; color: plane.cam.folder === index ? plane.blue : plane.quiet; font.pixelSize: 26; font.bold: plane.cam.folder === index; text: modelData }
                        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: plane.cam.folder === index ? 4 : 1; color: plane.cam.folder === index ? plane.blue : plane.line }
                        MouseArea { anchors.fill: parent; onClicked: { rows.positionViewAtBeginning(); plane.command(7, index) } }
                    }
                }
            }
            Text { renderType: Text.NativeRendering;
                objectName: "empty"
                visible: plane.list.length === 0
                x: 60; y: 420; width: parent.width - 120; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; color: plane.quiet; font.pixelSize: 28
                text: plane.state_ === 2 ? "お待ちください" : plane.cam.note || "録画はありません。"
            }
            ListView {
                id: rows
                objectName: "rows"
                x: 20; y: 322; width: parent.width - 40; height: parent.height - y; clip: true; cacheBuffer: 0
                model: plane.rows.length                 // a number: Qt 5.1 takes a list of objects apart
                delegate: Item {
                    property var r: plane.rows[index] || { h: "" }
                    width: rows.width; height: r.h !== undefined ? 64 : 96
                    // a day
                    Text { renderType: Text.NativeRendering; visible: r.h !== undefined; x: 4; y: 26; color: plane.quiet; font.pixelSize: 22; text: r.h || "" }
                    // a moment: its time, and its lenses
                    Item {
                        visible: r.h === undefined
                        anchors.fill: parent
                        Rectangle { anchors.fill: parent; radius: 10; color: tap.pressed ? "#16324d" : "transparent" }
                        Rectangle { anchors.bottom: parent.bottom; x: 4; width: parent.width - 8; height: 1; color: plane.line }
                        Text { renderType: Text.NativeRendering; x: 8; y: 24; color: plane.ink; font.pixelSize: 34; text: r.t || "" }
                        Text { renderType: Text.NativeRendering; x: 184; y: 34; color: plane.quiet; font.pixelSize: 20; text: r.photo ? "写真" : r.kb ? Math.round(r.kb / 1024) + " MB" : "" }
                        MouseArea { id: tap; anchors.fill: parent; onClicked: plane.open(r.f >= 0 ? r.f : r.r) }
                        Row {
                            anchors.right: parent.right; anchors.rightMargin: 4; y: 16; spacing: 12
                            Btn { visible: r.f >= 0; width: 130; height: 62; size: 22; text: "フロント"; onTapped: plane.open(r.f) }
                            Btn { visible: r.r >= 0; width: 130; height: 62; size: 22; text: "リア"; onTapped: plane.open(r.r) }
                        }
                    }
                }
                footer: Item {
                    width: rows.width; height: plane.cam.more ? 110 : 90
                    Btn { objectName: "more"; visible: plane.cam.more > 0; anchors.centerIn: parent; width: 320; can: plane.state_ !== 2; text: "さらに古い録画"; onTapped: plane.command(8, 0) }
                }
            }
        }

        // ---- full view: live, a recording or a photo ----
        Item {
            objectName: "watch"
            visible: plane.full && plane.watching > 0
            anchors.fill: parent
            Btn { objectName: "back"; visible: !plane.liveFull; x: 12; y: 8; width: 130; height: 60; size: 24; text: "戻る"; onTapped: plane.close() }
            Row {
                visible: !plane.liveFull
                x: 160; y: 22; spacing: 10
                Rectangle { visible: plane.watching === 1; width: 14; height: 14; radius: 7; y: 8; color: plane.red }
                Text { renderType: Text.NativeRendering;
                    objectName: "title"
                    width: app.width - 200; elide: Text.ElideRight; color: plane.ink; font.pixelSize: 28
                    text: plane.watching === 1 ? "ライブ  " + (plane.cam.lens ? "リア" : "フロント") : plane.item ? plane.day(plane.item[1]) + "  " + plane.time(plane.item[1]) + "  " + (plane.item[4] ? "リア" : "フロント") : ""
                }
            }
            Rectangle {
                y: plane.liveFull ? 0 : 76; width: parent.width; height: plane.liveFull ? plane.liveH : 421; color: "#000000"
                Image {
                    property bool other: false           // some cameras name a file as it is in them, and give it out from the card on
                    property string path: plane.watching === 3 && plane.item ? plane.item[0] : ""
                    onPathChanged: other = false
                    onStatusChanged: if (status === Image.Error && path.indexOf("/mnt/") === 0) other = true
                    anchors.fill: parent; asynchronous: true; fillMode: Image.PreserveAspectFit; sourceSize.width: 748
                    source: path && plane.full ? plane.web(other ? path.replace(/^\/mnt\/[^\/]*/, "") : path) : ""
                }
                Text { renderType: Text.NativeRendering;
                    objectName: "wait"
                    anchors.centerIn: parent; width: parent.width - 80; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; color: plane.ink; font.pixelSize: 28
                    text: plane.watching === 3 ? "" : plane.state_ === 6 ? plane.cam.note : plane.state_ === 2 || (plane.state_ === 4 && !plane.cam.begun) ? "お待ちください" : ""
                }
            }
            // live: the lens that is live above (the picture box), the other one below as it was last seen (screen.c draws it at pipX, pipY)
            Item {
                visible: plane.watching === 1
                anchors.fill: parent
                Row {
                    x: 16; y: plane.liveH; height: plane.capH; spacing: 10
                    Rectangle { width: 14; height: 14; radius: 7; y: (plane.capH - 14) / 2; color: plane.red }
                    Text { renderType: Text.NativeRendering; objectName: "liveTitle"; height: plane.capH; verticalAlignment: Text.AlignVCenter; color: plane.ink; font.pixelSize: 22; font.bold: true
                        text: "▲ ライブ " + (plane.cam.lens ? "リア" : "フロント") }
                    Text { renderType: Text.NativeRendering; height: plane.capH; verticalAlignment: Text.AlignVCenter; color: plane.quiet; font.pixelSize: 20
                        visible: plane.cam.lenses > 1
                        text: plane.cam.still >= 0 ? "   ▼ " + (plane.cam.still ? "リア" : "フロント") + "（最後の画面・タップで入れ替え）" : plane.state_ === 6 ? "" : "   ▼ もう一方のカメラを準備中" }
                }
                Rectangle {
                    objectName: "pip"
                    x: 0; y: plane.liveH + plane.capH; width: parent.width; height: plane.liveH; color: "transparent"
                    MouseArea { anchors.fill: parent; enabled: plane.pip; onClicked: plane.live(plane.cam.still) }
                    Btn { visible: plane.state_ === 6; anchors.centerIn: parent; width: 220; height: 84; text: "もう一度"; onTapped: plane.live(plane.cam.lens) }
                }
                Row {
                    x: 12; y: parent.height - plane.rowH - 8; spacing: 12
                    Btn { objectName: "liveBack"; width: 130; height: plane.rowH; text: "戻る"; onTapped: plane.close() }
                    Btn { visible: plane.cam.lenses > 1; width: 190; height: plane.rowH; on: !plane.cam.lens; text: "フロント"; onTapped: plane.live(0) }
                    Btn { objectName: "rear"; visible: plane.cam.lenses > 1; width: 190; height: plane.rowH; on: plane.cam.lens === 1; text: "リア"; onTapped: plane.live(1) }
                }
            }
            // a recording: where it is, and on to others
            Text {
                renderType: Text.NativeRendering
                visible: plane.watching === 2 && !!plane.cam.dr2 && plane.cam.rec !== "" && plane.cam.rec !== "recording"
                x: 30; y: 76 + 421 + 14; width: parent.width - 60; horizontalAlignment: Text.AlignHCenter; color: plane.amber; font.pixelSize: 22
                text: "再生のあいだ、ドラレコの録画は止まっています"
            }
            Item {
                visible: plane.watching === 2
                y: 76 + 421 + 44; width: parent.width; height: 110
                property real at: grip.pressed ? Math.max(0, Math.min(1, grip.mouseX / grip.width)) : plane.cam.len > 0 ? Math.min(1, plane.pos / plane.cam.len) : 0
                id: bar
                Rectangle { x: 40; y: 40; width: parent.width - 80; height: 6; radius: 3; color: plane.line }
                Rectangle { x: 40; y: 40; width: (parent.width - 80) * bar.at; height: 6; radius: 3; color: plane.blue }
                Rectangle { x: 40 + (parent.width - 80) * bar.at - 14; y: 29; width: 28; height: 28; radius: 14; color: plane.ink; visible: plane.cam.len > 0 }
                MouseArea { id: grip; objectName: "grip"; x: 40; width: parent.width - 80; height: 90; enabled: plane.cam.len > 0 && plane.state_ === 4 && !plane.cam.dr2; onReleased: plane.command(6, Math.round(bar.at * plane.cam.len * 1000)) }
                Text { renderType: Text.NativeRendering; x: 40; y: 66; color: plane.quiet; font.pixelSize: 24; text: (plane.cam.dr2 ? "再生 " : "") + plane.clock(grip.pressed ? Math.round(bar.at * plane.cam.len) : plane.pos || 0) }
                Text { renderType: Text.NativeRendering; anchors.right: parent.right; anchors.rightMargin: 40; y: 66; color: plane.quiet; font.pixelSize: 24; text: plane.cam.len > 0 ? plane.clock(plane.cam.len) : "" }
            }
            Row {
                visible: plane.watching > 1
                anchors.horizontalCenter: parent.horizontalCenter; y: 76 + 421 + 170; spacing: 14
                Btn { objectName: "older"; width: 170; height: 84; can: plane.chosen + 1 < plane.list.length; text: "前の録画"; onTapped: plane.open(plane.chosen + 1) }
                Btn { visible: plane.watching === 2 && !plane.cam.dr2; width: 100; height: 84; can: plane.state_ === 4 && plane.cam.len > 0; text: "-10"; onTapped: plane.command(6, Math.max(0, plane.pos - 10) * 1000) }
                Btn {
                    objectName: "pause"; visible: plane.watching === 2 && (!plane.cam.dr2 || plane.state_ > 4); width: 160; height: 84; on: true
                    text: plane.state_ > 4 ? "もう一度" : plane.cam.paused ? "再生" : "一時停止"
                    onTapped: if (plane.state_ > 4) plane.open(plane.chosen); else plane.command(5, plane.cam.paused ? 0 : 1)
                }
                Btn { visible: plane.watching === 2 && !plane.cam.dr2; width: 100; height: 84; can: plane.state_ === 4 && plane.cam.len > 0; text: "+10"; onTapped: plane.command(6, (plane.pos + 10) * 1000) }
                Btn { objectName: "newer"; width: 170; height: 84; can: plane.chosen > 0; text: "次の録画"; onTapped: plane.open(plane.chosen - 1) }
            }
        }

        // ---- the last lines of the log, over everything: to see what happened without a USB stick ----
        Btn { objectName: "logButton"; visible: plane.full; x: app.width - width - 12; y: plane.liveFull ? app.height - plane.rowH - 8 : 14; width: 96; height: plane.liveFull ? plane.rowH : 48; size: 20; text: plane.showLog ? "×" : "ログ"; onTapped: plane.showLog = !plane.showLog }
        Rectangle {
            visible: plane.full && plane.showLog
            x: 8; y: 8; width: app.width - 16; height: app.height - (plane.liveFull ? plane.rowH + 24 : 76); color: "#e6000000"
            Text { renderType: Text.NativeRendering; x: 8; y: 8; width: parent.width - 16; height: parent.height - 16; clip: true; wrapMode: Text.WrapAnywhere; color: "#d0ffd0"; font.pixelSize: 15; font.family: "Courier"; text: "DR2 Viewer " + plane.appVersion + "\n" + plane.logs; verticalAlignment: Text.AlignBottom }
        }
    }
}
