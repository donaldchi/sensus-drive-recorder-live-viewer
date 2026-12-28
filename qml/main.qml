// Dashcam - the page. The window covers all 768 x 1024 pixels, see-through. shell.cpp sets the properties below, and screen.c draws the camera's
// picture over this page, at the place that it is told here: so nothing of the page can be on top of the picture.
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
    property string appVersion: "0.1.10"
    signal fullScreenAsked()
    signal command(int what, int value)           // DO_... in core/cam.h; 20 and 21: the picture's place

    property bool shown: layoutState === 3 || layoutState === 4
    property bool full: layoutState === 4
    property var cam: JSON.parse(status)
    property var list: JSON.parse(files)
    property int state_: cam.state || 0           // 0 looking, 1 ready, 2 opening, 3 live, 4 a recording, 5 its end, 6 it failed
    property int watching: 0                      // 1: live, 2: a recording, 3: a photo
    property int chosen: -1                       // which one of the list
    property var item: watching > 1 && chosen >= 0 && chosen < list.length ? list[chosen] : null
    property bool typing: false
    property bool video: shown && (watching === 1 || watching === 2)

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

    // where the picture goes
    property int boxX: safeX
    property int boxY: full ? safeY + 80 : freeY
    property int boxW: video ? safeWidth : 0
    property int boxH: full ? 500 : safeHeight - (freeY - safeY)
    property string box: boxX + " " + boxY + " " + boxW + " " + boxH
    onBoxChanged: { command(20, boxX << 16 | boxY); command(21, boxW << 16 | boxH) }

    Rectangle {
        id: app
        objectName: "app"
        visible: plane.shown && plane.safeWidth > 0
        x: plane.safeX; y: plane.safeY; width: plane.safeWidth; height: plane.safeHeight
        color: "#131315"
        clip: true

        // ---- in the tile on the home screen ----
        Item {
            objectName: "tile"
            visible: !plane.full
            y: plane.freeY - plane.safeY; width: parent.width; height: parent.height - y
            Rectangle { anchors.fill: parent; color: "#000000"; visible: plane.video }
            Text { renderType: Text.NativeRendering;
                objectName: "tileText"
                visible: text !== ""
                width: parent.width - 72; x: 36; y: plane.video || plane.state_ === 0 ? (parent.height - height) / 2 : 60
                horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; color: "#ffffff"; font.pixelSize: 30
                text: plane.state_ === 0 ? (plane.cam.note || "ドラレコを探しています。車の Wi-Fi をドラレコ（Volvo_…）につないでください。") : plane.watching === 3 ? "タップして写真を見る"
                    : plane.video ? (plane.state_ === 6 ? plane.cam.note : plane.state_ === 2 || (plane.state_ === 4 && !plane.cam.begun) ? "お待ちください" : "") : (plane.cam.model || "ドラレコ") + (plane.cam.rec === "recording" ? "
● 録画中" : "")
            }
            MouseArea { anchors.fill: parent; onClicked: plane.fullScreenAsked() }
            Row {
                visible: !plane.watching && plane.state_ !== 0
                anchors.horizontalCenter: parent.horizontalCenter; y: 170; spacing: 24
                Btn { objectName: "tileLive"; visible: !plane.cam.dr2; width: 280; height: 110; on: true; text: "ライブ"; onTapped: plane.live(plane.cam.lens || 0) }
                Btn { width: 280; height: 110; on: !!plane.cam.dr2; text: "録画を見る"; onTapped: plane.fullScreenAsked() }
            }
        }

        // ---- full view: no camera yet ----
        Item {
            visible: plane.full && plane.state_ === 0 && !plane.typing
            anchors.fill: parent
            Text { renderType: Text.NativeRendering; x: 36; y: 110; width: parent.width - 72; horizontalAlignment: Text.AlignHCenter; color: "#ffffff"; font.pixelSize: 40; text: "ドラレコを探しています" }
            Text { renderType: Text.NativeRendering;
                objectName: "says"
                x: 60; y: 180; width: parent.width - 120; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; color: "#b9c0c8"; font.pixelSize: 28
                text: (plane.cam.note ? plane.cam.note + "\n\n" : "") + "車の設定の Wi-Fi で、ドラレコ（DR2 なら Volvo_…）につないでください。そのあいだ、車は Wi-Fi でインターネットに接続できません。

ドラレコに同時につなげるのは 1 台だけです。スマホやナビがつながっていたら外してください。"
            }
            Btn { objectName: "again"; visible: !!plane.cam.note; anchors.horizontalCenter: parent.horizontalCenter; y: 640; width: 340; on: true; text: "もう一度つなぐ"; onTapped: plane.command(1, 0) }
            Btn { objectName: "type"; anchors.horizontalCenter: parent.horizontalCenter; y: plane.cam.note ? 760 : 640; width: 340; text: "アドレスを入力"; onTapped: plane.typing = true }
        }
        Address { visible: plane.full && plane.typing; anchors.fill: parent; onBack: plane.typing = false; onDone: { plane.typing = false; plane.command(9, ip) } }

        // ---- full view: the recordings ----
        Item {
            objectName: "browse"
            visible: plane.full && plane.state_ !== 0 && !plane.watching && !plane.typing
            anchors.fill: parent
            Text { renderType: Text.NativeRendering; x: 24; y: 24; width: 400; elide: Text.ElideRight; color: "#ffffff"; font.pixelSize: 34; text: (plane.cam.model || "ドラレコ") + (plane.cam.rec === "recording" ? "  ● 録画中" : "") }
            Btn { objectName: "live"; visible: !plane.cam.dr2; x: parent.width - width - 20; y: 12; width: 220; on: true; text: "ライブ"; onTapped: plane.live(plane.cam.lens || 0) }
            Row {
                x: 20; y: 104; spacing: 9
                Repeater {
                    model: plane.cam.dr2 ? ["常時録画", "イベント", "駐車中"] : plane.cam.numbered ? ["走行", "イベント", "駐車", "写真"] : ["走行", "保護", "駐車", "イベント"]
                    Btn { width: (app.width - 40 - 9 * (count - 1)) / count; property int count: plane.cam.dr2 ? 3 : 4; height: 66; on: plane.cam.folder === index; text: modelData; onTapped: { rows.positionViewAtBeginning(); plane.command(7, index) } }
                }
            }
            Text { renderType: Text.NativeRendering;
                objectName: "empty"
                visible: plane.list.length === 0
                x: 60; y: 380; width: parent.width - 120; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; color: "#b9c0c8"; font.pixelSize: 30
                text: plane.state_ === 2 ? "お待ちください" : plane.cam.note || "録画はありません。"
            }
            ListView {
                id: rows
                objectName: "rows"
                x: 20; y: 186; width: parent.width - 40; height: parent.height - y; clip: true; spacing: 8; cacheBuffer: 0
                model: plane.list.length                 // a number: Qt 5.1 takes a list of lists apart
                delegate: Rectangle {
                    property var f: plane.list[index] || ["", "", 0, 0, 0]
                    width: rows.width; height: 104; radius: 6; color: tap.pressed ? "#3a3f46" : "#1f2125"
                    Rectangle {
                        x: 8; y: 8; width: 156; height: 88; color: "#0c0d0f"
                        Image { anchors.fill: parent; asynchronous: true; fillMode: Image.PreserveAspectCrop; sourceSize.width: 156; clip: true; source: f[0] && plane.cam.ip ? plane.small(f[0]) : "" }
                    }
                    Text { renderType: Text.NativeRendering; x: 184; y: 14; color: "#ffffff"; font.pixelSize: 32; text: plane.time(f[1]) || f[0].split("/").pop() }
                    Text { renderType: Text.NativeRendering; x: 184; y: 60; color: "#b9c0c8"; font.pixelSize: 24; text: plane.day(f[1]) + "   " + (f[4] ? "リア" : "フロント") + (f[3] ? "   写真" : f[2] ? "   " + Math.round(f[2] / 1024) + " MB" : "") }
                    MouseArea { id: tap; anchors.fill: parent; onClicked: plane.open(index) }
                }
                footer: Item {
                    width: rows.width; height: plane.cam.more ? 100 : 12
                    Btn { objectName: "more"; visible: plane.cam.more > 0; anchors.centerIn: parent; width: 300; can: plane.state_ !== 2; text: "さらに古い録画"; onTapped: plane.command(8, 0) }
                }
            }
        }

        // ---- full view: live, a recording or a photo ----
        Item {
            objectName: "watch"
            visible: plane.full && plane.watching > 0
            anchors.fill: parent
            Btn { objectName: "back"; x: 12; y: 8; width: 140; height: 64; text: "戻る"; onTapped: plane.close() }
            Text { renderType: Text.NativeRendering;
                objectName: "title"
                x: 172; y: 20; width: parent.width - 190; elide: Text.ElideRight; color: "#ffffff"; font.pixelSize: 32
                text: plane.watching === 1 ? "ライブ" : plane.item ? plane.day(plane.item[1]) + "  " + plane.time(plane.item[1]) + "  " + (plane.item[4] ? "リア" : "フロント") : ""
            }
            Rectangle {
                y: 80; width: parent.width; height: 500; color: "#000000"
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
                    anchors.centerIn: parent; width: parent.width - 80; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; color: "#ffffff"; font.pixelSize: 30
                    text: plane.watching === 3 ? "" : plane.state_ === 6 ? plane.cam.note : plane.state_ === 2 || (plane.state_ === 4 && !plane.cam.begun) ? "お待ちください" : ""
                }
            }
            Row {
                visible: plane.watching === 1
                anchors.horizontalCenter: parent.horizontalCenter; y: 620; spacing: 20
                Btn { visible: plane.cam.lenses > 1; width: 220; height: 96; on: !plane.cam.lens; text: "フロント"; onTapped: plane.live(0) }
                Btn { objectName: "rear"; visible: plane.cam.lenses > 1; width: 220; height: 96; on: plane.cam.lens === 1; text: "リア"; onTapped: plane.live(1) }
                Btn { visible: plane.state_ === 6; width: 220; height: 96; text: "もう一度"; onTapped: plane.live(plane.cam.lens) }
            }
            Text {
                renderType: Text.NativeRendering
                visible: plane.watching === 2 && !!plane.cam.dr2 && plane.cam.rec !== "" && plane.cam.rec !== "recording"
                x: 30; y: 560; width: parent.width - 60; horizontalAlignment: Text.AlignHCenter; color: "#e0a050"; font.pixelSize: 24
                text: "再生のあいだ、ドラレコの録画は止まっています"
            }
            Item {
                visible: plane.watching === 2
                y: 590; width: parent.width; height: 120
                property real at: grip.pressed ? Math.max(0, Math.min(1, grip.mouseX / grip.width)) : plane.cam.len > 0 ? Math.min(1, plane.cam.pos / plane.cam.len) : 0
                id: bar
                Rectangle { x: 40; y: 40; width: parent.width - 80; height: 10; radius: 5; color: "#3a3f46" }
                Rectangle { x: 40; y: 40; width: (parent.width - 80) * bar.at; height: 10; radius: 5; color: "#4d9fe0" }
                Rectangle { x: 40 + (parent.width - 80) * bar.at - 16; y: 29; width: 32; height: 32; radius: 16; color: "#ffffff"; visible: plane.cam.len > 0 }
                MouseArea { id: grip; objectName: "grip"; x: 40; width: parent.width - 80; height: 90; enabled: plane.cam.len > 0 && plane.state_ === 4 && !plane.cam.dr2; onReleased: plane.command(6, Math.round(bar.at * plane.cam.len * 1000)) }
                Text { renderType: Text.NativeRendering; x: 40; y: 72; color: "#b9c0c8"; font.pixelSize: 26; text: (plane.cam.dr2 ? "再生 " : "") + plane.clock(grip.pressed ? Math.round(bar.at * plane.cam.len) : plane.cam.pos || 0) }
                Text { renderType: Text.NativeRendering; anchors.right: parent.right; anchors.rightMargin: 40; y: 72; color: "#b9c0c8"; font.pixelSize: 26; text: plane.cam.len > 0 ? plane.clock(plane.cam.len) : "" }
            }
            Row {
                visible: plane.watching > 1
                anchors.horizontalCenter: parent.horizontalCenter; y: 730; spacing: 14
                Btn { objectName: "older"; width: 160; height: 96; can: plane.chosen + 1 < plane.list.length; text: "前の録画"; onTapped: plane.open(plane.chosen + 1) }
                Btn { visible: plane.watching === 2 && !plane.cam.dr2; width: 100; height: 96; can: plane.state_ === 4 && plane.cam.len > 0; text: "-10"; onTapped: plane.command(6, Math.max(0, plane.cam.pos - 10) * 1000) }
                Btn {
                    objectName: "pause"; visible: plane.watching === 2 && (!plane.cam.dr2 || plane.state_ > 4); width: 150; height: 96; on: true
                    text: plane.state_ > 4 ? "もう一度" : plane.cam.paused ? "再生" : "一時停止"
                    onTapped: if (plane.state_ > 4) plane.open(plane.chosen); else plane.command(5, plane.cam.paused ? 0 : 1)
                }
                Btn { visible: plane.watching === 2 && !plane.cam.dr2; width: 100; height: 96; can: plane.state_ === 4 && plane.cam.len > 0; text: "+10"; onTapped: plane.command(6, (plane.cam.pos + 10) * 1000) }
                Btn { objectName: "newer"; width: 160; height: 96; can: plane.chosen > 0; text: "次の録画"; onTapped: plane.open(plane.chosen - 1) }
            }
        }
    
        // ---- the last lines of the log, over everything: to see what happened without a USB stick ----
        Btn { objectName: "logButton"; visible: plane.full; x: app.width - width - 12; y: app.height - height - 12; width: 120; height: 56; text: plane.showLog ? "×" : "ログ"; onTapped: plane.showLog = !plane.showLog }
        Rectangle {
            visible: plane.full && plane.showLog
            x: 8; y: 8; width: app.width - 16; height: app.height - 84; color: "#e6000000"
            Text { renderType: Text.NativeRendering; x: 8; y: 8; width: parent.width - 16; height: parent.height - 16; clip: true; wrapMode: Text.WrapAnywhere; color: "#d0ffd0"; font.pixelSize: 15; font.family: "Courier"; text: "DR2 Viewer " + plane.appVersion + "\n" + plane.logs; verticalAlignment: Text.AlignBottom }
        }
}
}
