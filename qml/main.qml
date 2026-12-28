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
    function day(w) { return w ? Number(w.substr(6, 2)) + " " + ["", "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"][Number(w.substr(4, 2))] : "" }
    function time(w) { return w ? w.substr(8, 2) + ":" + w.substr(10, 2) + ":" + w.substr(12, 2) : "" }
    function small(path) { return cam.numbered ? web(path.replace(/\.[^.\/]*$/, ".THM")) : web("/app/getthumbnail?file=" + path) }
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
            Text {
                objectName: "tileText"
                visible: text !== ""
                width: parent.width - 72; x: 36; y: plane.video || plane.state_ === 0 ? (parent.height - height) / 2 : 60
                horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; color: "#ffffff"; font.pixelSize: 30
                text: plane.state_ === 0 ? (plane.cam.note || "Looking for the dashcam. Connect the car to its Wi-Fi.") : plane.watching === 3 ? "Tap to see the photo."
                    : plane.video ? (plane.state_ === 6 ? plane.cam.note : plane.state_ === 2 || (plane.state_ === 4 && !plane.cam.begun) ? "One moment" : "") : (plane.cam.model || "Dashcam")
            }
            MouseArea { anchors.fill: parent; onClicked: plane.fullScreenAsked() }
            Row {
                visible: !plane.watching && plane.state_ !== 0
                anchors.horizontalCenter: parent.horizontalCenter; y: 170; spacing: 24
                Btn { objectName: "tileLive"; width: 280; height: 110; on: true; text: "Live"; onTapped: plane.live(plane.cam.lens || 0) }
                Btn { width: 280; height: 110; text: "Recordings"; onTapped: plane.fullScreenAsked() }
            }
        }

        // ---- full view: no camera yet ----
        Item {
            visible: plane.full && plane.state_ === 0 && !plane.typing
            anchors.fill: parent
            Text { x: 36; y: 220; width: parent.width - 72; horizontalAlignment: Text.AlignHCenter; color: "#ffffff"; font.pixelSize: 40; text: "Looking for the dashcam" }
            Text {
                objectName: "says"
                x: 60; y: 300; width: parent.width - 120; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; color: "#b9c0c8"; font.pixelSize: 28
                text: (plane.cam.note ? plane.cam.note + "\n\n" : "") + "Turn on the dashcam's Wi-Fi, and connect the car to it in the car's own Wi-Fi settings. The car has no internet over Wi-Fi meanwhile."
            }
            Btn { objectName: "type"; anchors.horizontalCenter: parent.horizontalCenter; y: 640; width: 340; text: "Type its address"; onTapped: plane.typing = true }
        }
        Address { visible: plane.full && plane.typing; anchors.fill: parent; onBack: plane.typing = false; onDone: { plane.typing = false; plane.command(9, ip) } }

        // ---- full view: the recordings ----
        Item {
            objectName: "browse"
            visible: plane.full && plane.state_ !== 0 && !plane.watching && !plane.typing
            anchors.fill: parent
            Text { x: 24; y: 24; width: 400; elide: Text.ElideRight; color: "#ffffff"; font.pixelSize: 34; text: plane.cam.model || "Dashcam" }
            Btn { objectName: "live"; x: parent.width - width - 20; y: 12; width: 220; on: true; text: "Live"; onTapped: plane.live(plane.cam.lens || 0) }
            Row {
                x: 20; y: 104; spacing: 9
                Repeater {
                    model: plane.cam.numbered ? ["Driving", "Events", "Parking", "Photos"] : ["Driving", "Locked", "Parking", "Events"]
                    Btn { width: (app.width - 67) / 4; height: 66; on: plane.cam.folder === index; text: modelData; onTapped: { rows.positionViewAtBeginning(); plane.command(7, index) } }
                }
            }
            Text {
                objectName: "empty"
                visible: plane.list.length === 0
                x: 60; y: 380; width: parent.width - 120; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; color: "#b9c0c8"; font.pixelSize: 30
                text: plane.state_ === 2 ? "One moment" : plane.cam.note || "Nothing here."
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
                    Text { x: 184; y: 14; color: "#ffffff"; font.pixelSize: 32; text: plane.time(f[1]) || f[0].split("/").pop() }
                    Text { x: 184; y: 60; color: "#b9c0c8"; font.pixelSize: 24; text: plane.day(f[1]) + "   " + (f[4] ? "Rear" : "Front") + (f[3] ? "   Photo" : f[2] ? "   " + Math.round(f[2] / 1024) + " MB" : "") }
                    MouseArea { id: tap; anchors.fill: parent; onClicked: plane.open(index) }
                }
                footer: Item {
                    width: rows.width; height: plane.cam.more ? 100 : 12
                    Btn { objectName: "more"; visible: plane.cam.more > 0; anchors.centerIn: parent; width: 300; can: plane.state_ !== 2; text: "Older ones"; onTapped: plane.command(8, 0) }
                }
            }
        }

        // ---- full view: live, a recording or a photo ----
        Item {
            objectName: "watch"
            visible: plane.full && plane.watching > 0
            anchors.fill: parent
            Btn { objectName: "back"; x: 12; y: 8; width: 140; height: 64; text: "Back"; onTapped: plane.close() }
            Text {
                objectName: "title"
                x: 172; y: 20; width: parent.width - 190; elide: Text.ElideRight; color: "#ffffff"; font.pixelSize: 32
                text: plane.watching === 1 ? "Live" : plane.item ? plane.day(plane.item[1]) + "  " + plane.time(plane.item[1]) + "  " + (plane.item[4] ? "Rear" : "Front") : ""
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
                Text {
                    objectName: "wait"
                    anchors.centerIn: parent; width: parent.width - 80; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; color: "#ffffff"; font.pixelSize: 30
                    text: plane.watching === 3 ? "" : plane.state_ === 6 ? plane.cam.note : plane.state_ === 2 || (plane.state_ === 4 && !plane.cam.begun) ? "One moment" : ""
                }
            }
            Row {
                visible: plane.watching === 1
                anchors.horizontalCenter: parent.horizontalCenter; y: 620; spacing: 20
                Btn { visible: plane.cam.lenses > 1; width: 220; height: 96; on: !plane.cam.lens; text: "Front"; onTapped: plane.live(0) }
                Btn { objectName: "rear"; visible: plane.cam.lenses > 1; width: 220; height: 96; on: plane.cam.lens === 1; text: "Rear"; onTapped: plane.live(1) }
                Btn { visible: plane.state_ === 6; width: 220; height: 96; text: "Try again"; onTapped: plane.live(plane.cam.lens) }
            }
            Item {
                visible: plane.watching === 2
                y: 590; width: parent.width; height: 120
                property real at: grip.pressed ? Math.max(0, Math.min(1, grip.mouseX / grip.width)) : plane.cam.len > 0 ? Math.min(1, plane.cam.pos / plane.cam.len) : 0
                id: bar
                Rectangle { x: 40; y: 40; width: parent.width - 80; height: 10; radius: 5; color: "#3a3f46" }
                Rectangle { x: 40; y: 40; width: (parent.width - 80) * bar.at; height: 10; radius: 5; color: "#4d9fe0" }
                Rectangle { x: 40 + (parent.width - 80) * bar.at - 16; y: 29; width: 32; height: 32; radius: 16; color: "#ffffff"; visible: plane.cam.len > 0 }
                MouseArea { id: grip; objectName: "grip"; x: 40; width: parent.width - 80; height: 90; enabled: plane.cam.len > 0 && plane.state_ === 4; onReleased: plane.command(6, Math.round(bar.at * plane.cam.len * 1000)) }
                Text { x: 40; y: 72; color: "#b9c0c8"; font.pixelSize: 26; text: plane.clock(grip.pressed ? Math.round(bar.at * plane.cam.len) : plane.cam.pos || 0) }
                Text { anchors.right: parent.right; anchors.rightMargin: 40; y: 72; color: "#b9c0c8"; font.pixelSize: 26; text: plane.cam.len > 0 ? plane.clock(plane.cam.len) : "" }
            }
            Row {
                visible: plane.watching > 1
                anchors.horizontalCenter: parent.horizontalCenter; y: 730; spacing: 14
                Btn { objectName: "older"; width: 160; height: 96; can: plane.chosen + 1 < plane.list.length; text: "Older"; onTapped: plane.open(plane.chosen + 1) }
                Btn { visible: plane.watching === 2; width: 100; height: 96; can: plane.state_ === 4 && plane.cam.len > 0; text: "-10"; onTapped: plane.command(6, Math.max(0, plane.cam.pos - 10) * 1000) }
                Btn {
                    objectName: "pause"; visible: plane.watching === 2; width: 150; height: 96; on: true
                    text: plane.state_ > 4 ? "Again" : plane.cam.paused ? "Play" : "Pause"
                    onTapped: if (plane.state_ > 4) plane.open(plane.chosen); else plane.command(5, plane.cam.paused ? 0 : 1)
                }
                Btn { visible: plane.watching === 2; width: 100; height: 96; can: plane.state_ === 4 && plane.cam.len > 0; text: "+10"; onTapped: plane.command(6, (plane.cam.pos + 10) * 1000) }
                Btn { objectName: "newer"; width: 160; height: 96; can: plane.chosen > 0; text: "Newer"; onTapped: plane.open(plane.chosen - 1) }
            }
        }
    }
}
