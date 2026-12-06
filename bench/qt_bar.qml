// SPDX-License-Identifier: MIT
// Same scene as wl_cairo_bar's bar/island/full modes. Context properties from qt_runner: mode, animFps.
import QtQuick

Item {
    id: root
    property bool island: mode === "island"
    property bool full: mode === "full"
    property int barH: full ? 34 : height
    property int sprite: 0

    Rectangle {
        id: bg
        width: root.width
        height: root.barH
        radius: root.island ? height / 2 : 0
        color: Qt.rgba(0.06, 0.08, 0.12, 0.88)
        border.width: 1
        border.color: Qt.rgba(1, 1, 1, 0.08)
    }

    Row {
        x: 10
        y: 5
        spacing: 6
        Repeater {
            model: 5
            Rectangle {
                width: 26
                height: root.barH - 10
                radius: 7
                color: index === 1 ? "#ff7b45" : Qt.rgba(1, 1, 1, 0.10)
                Text {
                    anchors.centerIn: parent
                    text: index + 1
                    font.pixelSize: 13
                    color: index === 1 ? "#0f0f0f" : "#e8edf7"
                }
            }
        }
    }

    Image {
        x: 10 + 5 * 32 + 6
        y: (root.barH - 24) / 2
        width: 24
        height: 24
        sourceSize: Qt.size(12, 12)
        smooth: false
        source: "image://sprite/" + root.sprite
    }

    Text {
        anchors.horizontalCenter: parent.horizontalCenter
        y: (root.barH - height) / 2
        text: "Thu 03 Dec  17:33"
        font.pixelSize: 13
        color: "#e8edf7"
    }

    Text {
        x: root.width - width - 14
        y: (root.barH - height) / 2
        text: "CPU 07%   BAT 87%   VOL 40%"
        font.pixelSize: 13
        color: "#e8edf7"
    }

    Timer {
        interval: animFps > 0 ? Math.round(1000 / animFps) : 1000
        running: animFps > 0
        repeat: true
        onTriggered: root.sprite = 1 - root.sprite
    }
}
