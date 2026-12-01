import QtQuick

Text {
    property string key
    text: qsTr(key)
    font.pointSize: 8.625
    font.weight: Font.Medium
    color: theme.faint
    leftPadding: 8
    topPadding: 14
    bottomPadding: 8
    width: parent ? parent.width : implicitWidth
    Accessible.role: Accessible.Heading
}
