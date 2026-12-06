// SPDX-License-Identifier: MIT
// Same scene as wl_cairo_bar's panel mode. With animFps > 0 the card slides/fades continuously
// (triangle wave, 1400 ms period: every frame changes).
import QtQuick

Item {
    id: root
    readonly property var dots: ["#ff7b45", "#4da6ff", "#66cc73", "#ffd940", "#bf80ff", "#80808f"]
    readonly property var labels: ["Wi-Fi", "Bluetooth", "Brightness", "Volume", "Night light", "Do not disturb",
                                   "Power profile", "Media", "Battery", "Display", "Keyboard", "Lock"]
    readonly property var values: ["HomeNet", "Off", "62%", "40%", "Off", "On", "Balanced", "Paused", "87%", "1920x1080", "us", "-"]

    Item {
        id: card
        width: root.width
        height: root.height

        Rectangle {
            x: 4
            y: 4
            width: root.width - 8
            height: root.height - 8
            radius: 16
            color: Qt.rgba(0.07, 0.09, 0.13, 0.92)
            border.width: 1
            border.color: Qt.rgba(1, 1, 1, 0.10)
        }
        Text {
            x: 20
            y: 14
            text: "Control Center"
            font.bold: true
            font.pixelSize: 14
            color: "#f2f5ff"
        }
        Repeater {
            model: 12
            Item {
                y: 56 + index * 38
                width: root.width
                height: 32
                Rectangle { x: 23; y: 5; width: 22; height: 22; radius: 11; color: root.dots[index % 6] }
                Text {
                    x: 56
                    y: (32 - height) / 2
                    text: root.labels[index]
                    font.pixelSize: 13
                    color: "#e8edf7"
                }
                Text {
                    x: root.width - 90 - width
                    y: (32 - height) / 2
                    text: root.values[index]
                    font.pixelSize: 13
                    color: "#9ea8bd"
                }
                Rectangle {
                    x: root.width - 70
                    y: 5
                    width: 44
                    height: 22
                    radius: 11
                    color: (index % 3) !== 1 ? "#ff7b45" : Qt.rgba(1, 1, 1, 0.20)
                    Rectangle {
                        x: (index % 3) !== 1 ? 25 : 3
                        y: 3
                        width: 16
                        height: 16
                        radius: 8
                        color: "white"
                    }
                }
            }
        }
    }

    SequentialAnimation {
        running: animFps > 0
        loops: Animation.Infinite
        ParallelAnimation {
            NumberAnimation { target: card; property: "x"; from: 60; to: 0; duration: 700; easing.type: Easing.OutCubic }
            NumberAnimation { target: card; property: "opacity"; from: 0; to: 1; duration: 700; easing.type: Easing.OutCubic }
        }
        ParallelAnimation {
            NumberAnimation { target: card; property: "x"; from: 0; to: 60; duration: 700; easing.type: Easing.InCubic }
            NumberAnimation { target: card; property: "opacity"; from: 1; to: 0; duration: 700; easing.type: Easing.InCubic }
        }
    }
}
