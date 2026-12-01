import QtQuick

// The slab every page is composed of: a faint fill, tinted for a state.
Rectangle {
    property color tint: "transparent"
    property bool hovered: false
    radius: 18
    color: tint.a > 0 ? Qt.alpha(tint, 0.10) : Qt.alpha(theme.chrome, hovered ? 0.075 : 0.045)
    Behavior on color { enabled: !theme.reducesMotion; ColorAnimation { duration: 180 } }
}
