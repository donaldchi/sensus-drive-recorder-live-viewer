import QtQuick 2.0

// A button drawn as an outline: on the unit the page is laid over the home screen so that dark colours show through and filled middle
// colours come out nearly white, so nothing is filled. Chosen: blue outline and blue text.
Rectangle {
    id: b
    property alias text: t.text
    property bool on: false                       // chosen
    property bool can: true
    property int size: 26
    signal tapped()
    width: 160; height: 76; radius: 12
    color: m.pressed ? "#16324d" : "transparent"
    border.width: on ? 3 : 2
    border.color: on ? "#5fb2ff" : m.pressed ? "#9fd0ff" : "#4a5663"
    opacity: can ? 1 : 0.35
    Text { renderType: Text.NativeRendering; id: t; anchors.centerIn: parent; color: b.on ? "#7cc0ff" : "#ffffff"; font.pixelSize: b.size; font.bold: b.on }
    MouseArea { id: m; anchors.fill: parent; enabled: b.can; onClicked: b.tapped() }
}
