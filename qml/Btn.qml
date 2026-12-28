import QtQuick 2.0

Rectangle {
    id: b
    property alias text: t.text
    property bool on: false                       // chosen
    property bool can: true
    signal tapped()
    width: 160; height: 76; radius: 6
    color: m.pressed ? "#5a6470" : on ? "#2f6ea5" : "#2a2d32"
    opacity: can ? 1 : 0.35
    Text { renderType: Text.NativeRendering; id: t; anchors.centerIn: parent; color: m.pressed || b.on ? "#0b1a2a" : "#ffffff"; font.pixelSize: 28; font.bold: b.on }      // on the unit, chosen and pressed buttons come out nearly white
    MouseArea { id: m; anchors.fill: parent; enabled: b.can; onClicked: b.tapped() }
}
