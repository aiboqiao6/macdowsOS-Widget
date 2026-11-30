import QtQuick 6.5
import QtQuick.Controls 6.5

FocusScope {
    id: overview

    required property bool opened
    required property var tabs
    required property int activeTabIndex
    required property var nativeShell
    required property FinderTheme theme
    required property size sourceSize
    required property real sourceSidebarWidth
    required property int transitionDuration

    signal tabChosen(var tab)
    signal dismissed()

    enabled: opened
    visible: opened || opacity > 0
    opacity: opened ? 1 : 0
    Behavior on opacity {
        enabled: FinderAppearance.motion
        NumberAnimation { duration: overview.transitionDuration }
    }

    onOpenedChanged: {
        if (!opened) return
        Qt.callLater(focusActiveTab)
    }
    function focusActiveTab() {
        if (!opened || activeTabIndex < 0) return
        grid.currentIndex = activeTabIndex
        grid.positionViewAtIndex(activeTabIndex, GridView.Contain)
        grid.forceActiveFocus()
    }

    Keys.onEscapePressed: overview.dismissed()

    Rectangle { anchors.fill: parent; color: overview.theme.window }
    MouseArea { anchors.fill: parent }

    FinderButton {
        anchors.right: parent.right
        anchors.rightMargin: grid.inset
        anchors.verticalCenter: title.verticalCenter
        width: height
        height: FinderAppearance.metric("finder.toolbar.buttonHeight")
        capsule: false
        iconName: "close"
        tooltip: "退出标签页总览"
        onClicked: overview.dismissed()
    }
    Text {
        id: title
        anchors.top: parent.top
        anchors.horizontalCenter: parent.horizontalCenter
        height: overview.theme.toolbarHeight
        verticalAlignment: Text.AlignVCenter
        text: "所有标签页"
        font.pixelSize: FinderAppearance.metric("finder.type.title")
        font.weight: Font.DemiBold
        color: overview.theme.text
    }

    GridView {
        id: grid
        anchors.top: title.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: inset
        readonly property int inset: FinderAppearance.metric("finder.preview.gap")
        readonly property int columns: Math.max(1, Math.floor(width / 250))
        clip: true
        cellWidth: width / columns
        cellHeight: (cellWidth - 2 * inset) * overview.sourceSize.height
            / Math.max(1, overview.sourceSize.width) + 3 * inset + 24
        model: overview.visible ? overview.tabs : []
        keyNavigationEnabled: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}

        function chooseCurrent() {
            if (currentIndex >= 0 && currentIndex < count)
                overview.tabChosen(overview.tabs[currentIndex])
        }
        Keys.onReturnPressed: chooseCurrent()
        Keys.onEnterPressed: chooseCurrent()
        Keys.onSpacePressed: chooseCurrent()
        delegate: Item {
            id: tile
            required property var modelData
            required property int index
            width: grid.cellWidth
            height: grid.cellHeight
            Accessible.role: Accessible.Button
            Accessible.name: modelData ? modelData.label : ""
            Accessible.focusable: true
            Accessible.focused: GridView.isCurrentItem && grid.activeFocus
            Accessible.onPressAction: overview.tabChosen(modelData)

            Rectangle {
                anchors.fill: parent
                anchors.margins: grid.inset / 2
                radius: overview.theme.cornerRadius
                color: tile.GridView.isCurrentItem || pointer.containsMouse ? overview.theme.selection : "transparent"
            }
            FinderTabThumbnail {
                id: miniature
                x: grid.inset
                y: grid.inset
                width: parent.width - 2 * grid.inset
                height: width * overview.sourceSize.height / Math.max(1, overview.sourceSize.width)
                tab: tile.modelData
                nativeShell: overview.nativeShell
                theme: overview.theme
                sourceSize: overview.sourceSize
                sourceSidebarWidth: overview.sourceSidebarWidth
            }
            Text {
                anchors.top: miniature.bottom
                anchors.bottom: parent.bottom
                anchors.left: miniature.left
                anchors.right: miniature.right
                anchors.bottomMargin: grid.inset / 2
                verticalAlignment: Text.AlignVCenter
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideMiddle
                color: overview.theme.text
                font.pixelSize: FinderAppearance.metric("finder.type.small")
                text: tile.modelData ? tile.modelData.label : ""
            }
            MouseArea {
                id: pointer
                anchors.fill: parent
                hoverEnabled: true
                onClicked: overview.tabChosen(tile.modelData)
            }
        }
    }
}
