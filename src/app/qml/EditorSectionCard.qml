import QtQuick
import DogSC

// EditorInspectorSection.swift & EditorDisclosure: rounded studio card with
// optional header title and collapsible disclosure body.
Rectangle {
    id: root
    property string title: ""
    property bool showsTitle: title.length > 0
    property bool collapsible: false
    property bool expanded: true
    property string detailText: ""
    property string iconKind: ""
    default property alias content: bodyCol.data

    width: parent ? parent.width : 308
    implicitHeight: col.implicitHeight + 24
    radius: 14
    color: theme.cardFill
    border.width: 1
    border.color: Qt.alpha(theme.chrome, 0.06)

    Column {
        id: col
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 12
        spacing: (root.showsTitle && (!root.collapsible || root.expanded)) ? 10 : 0

        Item {
            visible: root.showsTitle
            width: parent.width
            height: visible ? 22 : 0

            Row {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6
                AppLineIcon {
                    visible: root.iconKind.length > 0
                    width: 13; height: 13
                    anchors.verticalCenter: parent.verticalCenter
                    kind: root.iconKind
                    color: theme.secondaryText
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.title
                    font.family: theme.fontFamily
                    font.pointSize: 9.25
                    font.weight: Font.DemiBold
                    color: theme.primaryText
                }
            }

            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6
                Text {
                    visible: root.detailText.length > 0
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.detailText
                    font.family: theme.fontFamily
                    font.pointSize: 8.25
                    color: theme.tertiaryText
                }
                AppLineIcon {
                    visible: root.collapsible
                    width: 10; height: 10
                    anchors.verticalCenter: parent.verticalCenter
                    kind: "chevronDown"
                    color: theme.secondaryText
                    rotation: root.expanded ? 0 : -90
                    Behavior on rotation { enabled: !theme.reducesMotion; NumberAnimation { duration: 140 } }
                }
            }

            MouseArea {
                anchors.fill: parent
                enabled: root.collapsible
                cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                onClicked: root.expanded = !root.expanded
            }
        }

        Column {
            id: bodyCol
            width: parent.width
            visible: !root.collapsible || root.expanded
            spacing: 10
        }
    }
}
