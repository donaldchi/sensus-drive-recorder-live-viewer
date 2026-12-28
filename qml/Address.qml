// The camera's address, typed on the car's screen. Empty: the usual ones are tried.
import QtQuick 2.0

Item {
    id: a
    property string typed: ""
    property var parts: typed.split(".")
    property bool good: typed === "" || (parts.length === 4 && parts.every(function (p) { return p !== "" && Number(p) < 256 }))
    signal done(int ip)
    signal back()
    function key(k) {
        if (k === "<") typed = typed.slice(0, -1)
        else if (typed.length < 15 && !(k === "." && (typed === "" || typed.slice(-1) === "." || parts.length > 3)) && !(k !== "." && parts[parts.length - 1].length > 2)) typed += k
    }
    Text { renderType: Text.NativeRendering; x: 36; y: 30; width: parent.width - 72; wrapMode: Text.WordWrap; color: "#ffffff"; font.pixelSize: 28; text: "ドラレコのアドレス。空のままにすると、よくあるアドレスを順に試します（DR2 は 192.168.42.1）。" }
    Rectangle {
        x: 36; y: 130; width: parent.width - 72; height: 84; radius: 6; color: "#0c0d0f"; border.color: a.good ? "#4a5058" : "#c26b2e"; border.width: 2
        Text { renderType: Text.NativeRendering; objectName: "address"; x: 24; anchors.verticalCenter: parent.verticalCenter; color: a.typed ? "#ffffff" : "#7d858e"; font.pixelSize: 40; text: a.typed || "192.168.42.1" }
    }
    Grid {
        x: 36; y: 240; columns: 3; spacing: 14
        Repeater {
            model: 12
            Btn { width: (a.width - 100) / 3; height: 92; text: "123456789.0<".charAt(index); onTapped: a.key(text) }
        }
    }
    Btn { x: 36; y: 690; width: 220; text: "戻る"; onTapped: a.back() }
    Btn {
        objectName: "save"; x: a.width - 36 - width; y: 690; width: 220; on: true; can: a.good; text: "保存"
        onTapped: a.done(a.typed === "" ? 0 : (Number(a.parts[0]) << 24 | Number(a.parts[1]) << 16 | Number(a.parts[2]) << 8 | Number(a.parts[3])))
    }
}
