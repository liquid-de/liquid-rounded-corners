// Wallpaper for the nested test session: a background layer-shell surface filling the screen.
// A light, colourful backdrop (like the macOS reference shots) so shadows, the edge outline and
// the blur behind translucent windows are all easy to see.
import QtQuick
import QtQuick.Window
import org.kde.layershell 1.0 as LayerShell

Window {
    title: "Backdrop"
    width: 1400
    height: 900
    visible: true
    color: "#6f6db3"

    LayerShell.Window.scope: "desktop"
    LayerShell.Window.layer: LayerShell.Window.LayerBackground
    LayerShell.Window.anchors: LayerShell.Window.AnchorTop | LayerShell.Window.AnchorBottom | LayerShell.Window.AnchorLeft | LayerShell.Window.AnchorRight
    LayerShell.Window.exclusionZone: -1
    LayerShell.Window.keyboardInteractivity: LayerShell.Window.KeyboardInteractivityNone

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.0; color: "#8d8be0" }
            GradientStop { position: 1.0; color: "#5a5896" }
        }
    }

    // Bright shapes so the blur behind translucent windows is visible.
    Repeater {
        model: [
            { x: 140, y: 120, s: 260, c: "#ffb347" },
            { x: 980, y: 90, s: 220, c: "#4ade80" },
            { x: 620, y: 520, s: 320, c: "#f472b6" },
            { x: 240, y: 600, s: 180, c: "#38bdf8" },
            { x: 1120, y: 600, s: 200, c: "#facc15" }
        ]
        Rectangle {
            x: modelData.x; y: modelData.y
            width: modelData.s; height: modelData.s
            radius: modelData.s / 2
            color: modelData.c
        }
    }

    // Thin stripes to make blur/refraction obvious.
    Repeater {
        model: 30
        Rectangle {
            x: 0; y: index * 30
            width: parent.width; height: 2
            color: "#33ffffff"
        }
    }
}
