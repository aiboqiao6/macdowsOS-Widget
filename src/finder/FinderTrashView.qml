import QtQuick 6.5
import QtQuick.Controls 6.5
import macdowsOS.Locations 1.0

FocusScope {
    id: trash
    required property var nativeShell
    required property FinderTheme theme
    property bool live: true
    property var rows: []
    property var selectedKeys: []
    property bool loading: false
    property bool refreshPending: false
    property bool failed: false
    property int selectionAnchor: -1

    function refresh() {
        if (!live || !visible || !nativeShell) return
        if (loading) {
            refreshPending = true
            return
        }
        loading = true
        nativeShell.readTrash(trash)
    }
    function receiveTrash(result) {
        failed = result.failed
        rows = result.rows || []
        const presentKeys = new Set(rows.map(row => row.key))
        selectedKeys = selectedKeys.filter(key => presentKeys.has(key))
        selectionAnchor = -1
        loading = false
        if (refreshPending) {
            refreshPending = false
            Qt.callLater(refresh)
        }
    }
    function selectRow(index, modifiers) {
        const key = rows[index].key
        list.currentIndex = index
        if ((modifiers & Qt.ShiftModifier) && selectionAnchor >= 0) {
            const start = Math.min(selectionAnchor, index)
            const end = Math.max(selectionAnchor, index)
            selectedKeys = rows.slice(start, end + 1).map(row => row.key)
        } else if (modifiers & Qt.ControlModifier) {
            selectedKeys = selectedKeys.includes(key) ? selectedKeys.filter(value => value !== key)
                                                      : selectedKeys.concat([key])
            selectionAnchor = index
        } else {
            selectedKeys = [key]
            selectionAnchor = index
        }
    }
    function selectAll() {
        selectedKeys = rows.map(row => row.key)
    }
    function restoreSelection() {
        if (selectedKeys.length) nativeShell.restoreTrash(selectedKeys)
    }
    onVisibleChanged: if (visible) Qt.callLater(refresh)
    Component.onCompleted: if (visible) Qt.callLater(refresh)
    Connections {
        target: FileLocations
        function onFilesChanged() { if (trash.visible) Qt.callLater(trash.refresh) }
    }
    Connections {
        target: FinderAppearance
        function onTrashChanged() { if (trash.visible) Qt.callLater(trash.refresh) }
    }

    Rectangle {
        id: banner
        anchors.left: parent.left
        anchors.right: parent.right
        height: Math.max(trash.theme.toolbarHeight * 0.68, emptyButton.implicitHeight + 12)
        color: trash.theme.stripe
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: trash.theme.separator
        }
        Button {
            id: emptyButton
            anchors.right: parent.right
            anchors.rightMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("清倒…")
            Accessible.name: qsTr("清倒废纸篓")
            enabled: trash.rows.length > 0
            font.pixelSize: FinderAppearance.metric("finder.type.small")
            background: GlassSurface { highlighted: emptyButton.down || emptyButton.hovered }
            contentItem: Text {
                text: emptyButton.text
                font: emptyButton.font
                color: emptyButton.enabled ? trash.theme.text : trash.theme.mutedText
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            onClicked: FinderAppearance.emptyTrash(trash.Window.window)
        }
    }

    ListView {
        id: list
        anchors.top: banner.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        focus: true
        clip: true
        model: trash.rows
        currentIndex: -1
        keyNavigationEnabled: false
        ScrollBar.vertical: ScrollBar {}
        Keys.onPressed: function(event) {
            if (event.modifiers === Qt.ControlModifier && event.key === Qt.Key_Backspace) {
                trash.restoreSelection()
            } else if ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_A) {
                trash.selectAll()
            } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
                if (!count) return
                const delta = event.key === Qt.Key_Up ? -1 : 1
                const next = Math.min(count - 1, Math.max(0, currentIndex + delta))
                trash.selectRow(next, event.modifiers & Qt.ShiftModifier)
                positionViewAtIndex(next, ListView.Contain)
            } else {
                return
            }
            event.accepted = true
        }
        delegate: Rectangle {
            id: row
            required property int index
            required property var modelData
            readonly property bool selected: trash.selectedKeys.includes(modelData.key)
            width: list.width
            height: trash.theme.rowHeight
            color: selected ? trash.theme.selection : index % 2 ? trash.theme.stripe : "transparent"
            Accessible.role: Accessible.ListItem
            Accessible.name: modelData.name
            Image {
                id: icon
                x: 12
                width: FinderAppearance.metric("finder.controlIcon")
                height: width
                anchors.verticalCenter: parent.verticalCenter
                source: row.modelData.folder ? "qrc:/icons/entity-folder.png" : "qrc:/icons/entity-file.png"
                fillMode: Image.PreserveAspectFit
            }
            Text {
                anchors.left: icon.right
                anchors.leftMargin: 8
                anchors.right: row.right
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                color: trash.theme.text
                font.pixelSize: FinderAppearance.metric("finder.type.small")
                elide: Text.ElideRight
                text: row.modelData.name
            }
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: function(mouse) {
                    list.forceActiveFocus()
                    if (mouse.button === Qt.RightButton) {
                        if (!row.selected) trash.selectRow(row.index, Qt.NoModifier)
                        menuAnchor.x = mouse.x
                        menuAnchor.y = mouse.y
                        putBackMenu.popup(menuAnchor)
                    } else {
                        trash.selectRow(row.index, mouse.modifiers)
                    }
                }
                Item { id: menuAnchor }
                FinderMenu {
                    id: putBackMenu
                    FinderMenuItem {
                        text: qsTr("放回原处")
                        enabled: trash.selectedKeys.length > 0
                        onTriggered: trash.restoreSelection()
                    }
                }
            }
        }
    }
    Text {
        anchors.centerIn: parent
        visible: !trash.rows.length && !trash.loading
        text: trash.failed ? qsTr("无法读取废纸篓") : qsTr("废纸篓为空")
        color: trash.theme.secondaryText
        font.pixelSize: FinderAppearance.metric("finder.type.small")
    }
}
