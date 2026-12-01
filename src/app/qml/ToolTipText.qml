import QtQuick
import QtQuick.Controls.Basic

// The original's .help(): a delayed hover tip.
ToolTip {
    property bool hovered: false
    visible: hovered && text.length > 0
    delay: 600
    font.pointSize: 8.25
}
