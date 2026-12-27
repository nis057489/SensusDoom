import QtQuick 2.0

Rectangle {
    width: 768; height: 1024
    color: "#101010"
    Text {
        anchors.centerIn: parent
        width: parent.width - 80
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        color: "#d8d8d8"
        font.pixelSize: 30
        text: "CarPlay grab complete.\n\nThe projection binaries and a directory listing were copied to the USB stick (\\carplay and grab.log).\n\nClose this and bring the stick back."
    }
}
