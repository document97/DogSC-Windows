import QtQuick
import QtQuick.Controls.Basic

// The original's .help(): a delayed hover tip styled with DogSC's unified theme.
ToolTip {
    id: tip
    property bool hovered: false
    visible: hovered && text.length > 0
    delay: 500
    topPadding: 5
    bottomPadding: 5
    leftPadding: 9
    rightPadding: 9
    contentItem: Text {
        text: tip.text
        font.family: theme.fontFamily
        font.pointSize: 8.25
        color: theme.primaryText
    }
    background: Rectangle {
        radius: 8
        color: theme.panelRaised
        border.width: 1
        border.color: Qt.alpha(theme.chrome, 0.14)
    }
}
