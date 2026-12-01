import QtQuick

SettingsTile {
    id: root
    property string title
    property Component artwork
    property Component control
    implicitHeight: Math.max(140, column.implicitHeight + 24)
    Column {
        id: column
        x: 12
        y: 12
        width: root.width - 24
        height: root.height - 24
        Loader { sourceComponent: root.artwork; height: 24 }
        Item { width: 1; height: Math.max(12, (column.height - 24 - titleText.height - controlLoader.height) / 2) }
        Text {
            id: titleText
            width: parent.width
            text: qsTr(root.title)
            font.pointSize: 9.375
            font.weight: Font.DemiBold
            color: theme.ink
            wrapMode: Text.Wrap
            maximumLineCount: 2
        }
        Item { width: 1; height: Math.max(12, (column.height - 24 - titleText.height - controlLoader.height) / 2) }
        Loader { id: controlLoader; width: parent.width; sourceComponent: root.control }
    }
}
