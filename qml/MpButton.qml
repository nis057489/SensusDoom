// A simple tap button for the multiplayer menu (qml/main.qml).
import QtQuick 2.0

Rectangle {
    id: b
    property string label: ""
    signal pick()
    height: 70; radius: 10
    color: ma.pressed ? "#8c1f14" : "#241a16"
    border.color: "#6b5346"; border.width: 2
    Text {
        anchors.centerIn: parent
        width: parent.width - 28
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
        text: b.label
        color: "white"; font.pixelSize: 26; font.bold: true
    }
    MouseArea { id: ma; anchors.fill: parent; onClicked: b.pick() }
}
