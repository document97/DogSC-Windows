import QtQuick

Item {
    id: root
    property string title
    default property alias control: holder.data
    width: parent ? parent.width : 400
    implicitHeight: Math.max(50, holder.childrenRect.height)
    Text {
        x: 8
        width: 104
        anchors.verticalCenter: parent.verticalCenter
        text: qsTr(root.title)
        font.pointSize: 9.375
        font.weight: Font.DemiBold
        color: theme.ink
        wrapMode: Text.Wrap
        maximumLineCount: 2
    }
    Item {
        id: holder
        x: 124
        width: root.width - 124
        height: childrenRect.height
        anchors.verticalCenter: parent.verticalCenter
    }
}
