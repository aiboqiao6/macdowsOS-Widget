import QtQuick 6.5
import QtQuick.Controls 6.5
import macdowsOS.Locations 1.0

ListView {
    id: root
    property alias sidebarModel: root.model
    property string currentPath: ""
    property FinderTheme theme: FinderTheme {}
    signal itemClicked(string path)
    signal folderWindowRequested(string path)
    signal folderTabRequested(string path)
    property string menuPath: ""
    property int menuIndex: -1
    property string dragPath: ""
    property string dropPath: ""
    property bool dropAfter: false
    property point dragPoint
    function updateDrop(point) {
        dragPoint = point
        var row = indexAt(point.x, point.y + contentY)
        var target = itemAtIndex(row)
        if (!target || !target.isFavorite) { dropPath = ""; return }
        dropPath = target.path
        dropAfter = point.y + contentY > target.y + target.height / 2
    }
    function finishDrag() {
        if (!dragPath) return
        var source = dragPath
        var from = FileLocations.favoriteIndex(source)
        var destination = FileLocations.favoriteIndex(dropPath)
        if (destination >= 0) {
            if (dropAfter) ++destination
            if (from < destination) --destination
        }
        dragPath = ""
        dropPath = ""
        if (destination >= 0 && destination < FileLocations.favoriteCount)
            Qt.callLater(function() { FileLocations.moveFavorite(source, destination) })
    }
    FinderMenu {
        id: locationMenu
        FinderMenuItem { text: "在新标签页中打开"; onTriggered: root.folderTabRequested(root.menuPath) }
        FinderMenuItem { text: "在新窗口中打开"; onTriggered: root.folderWindowRequested(root.menuPath) }
        FinderMenuItem { text: "复制文件夹路径"; onTriggered: FileLocations.copyToClipboard(root.menuPath) }
        FinderMenuItem { separator: true }
        FinderMenuItem { text: root.menuIndex >= 0 ? "从边栏移除" : "加入个人收藏"; onTriggered: { if (root.menuIndex >= 0) FileLocations.removeFavorite(root.menuPath); else FileLocations.addFavorite(root.menuPath) } }
        FinderMenuItem { text: "上移"; enabled: root.menuIndex > 0; onTriggered: FileLocations.moveFavorite(root.menuPath, root.menuIndex - 1) }
        FinderMenuItem { text: "下移"; enabled: root.menuIndex >= 0 && root.menuIndex + 1 < FileLocations.favoriteCount; onTriggered: FileLocations.moveFavorite(root.menuPath, root.menuIndex + 1) }
    }
    Timer {
        interval: FinderAppearance.metric("finder.sidebar.dragScrollIntervalMs")
        repeat: true
        running: root.dragPath.length > 0
        onTriggered: {
            var edge = FinderAppearance.metric("finder.sidebar.dragEdge")
            var delta = root.dragPoint.y < edge ? -1 : root.dragPoint.y > root.height - edge ? 1 : 0
            if (!delta) return
            root.contentY = Math.max(0, Math.min(Math.max(0, root.contentHeight - root.height), root.contentY + delta * FinderAppearance.metric("finder.sidebar.dragScrollStep")))
            root.updateDrop(root.dragPoint)
        }
    }
    clip: true
    spacing: FinderAppearance.metric("finder.sidebar.rowGap")
    boundsBehavior: Flickable.StopAtBounds
    section.property: "section"
    section.criteria: ViewSection.FullString
    section.delegate: Item {
        required property string section
        width: root.width
        height: section.length ? FinderAppearance.metric("finder.sidebar.sectionHeight") : 0
        Text {
            anchors.left: parent.left
            anchors.leftMargin: FinderAppearance.metric("finder.sidebar.sectionInset")
            anchors.bottom: parent.bottom
            anchors.bottomMargin: FinderAppearance.metric("finder.sidebar.sectionBottom")
            text: section
            color: root.theme.mutedText
            font.pixelSize: FinderAppearance.metric("finder.type.small")
            font.weight: Font.DemiBold
        }
    }
    DropArea {
        anchors.fill: parent
        onEntered: function(event) {
            event.accepted = event.hasUrls && event.urls.length > 0 && (event.supportedActions & Qt.CopyAction) !== 0
            if (!event.accepted) return
            for (var i = 0; i < event.urls.length; ++i)
                if (!FileLocations.normalizeFolder(String(event.urls[i]))) { event.accepted = false; return }
        }
        onDropped: function(event) {
            if (!event.hasUrls || !event.urls.length) { event.accepted = false; return }
            var paths = []
            for (var i = 0; i < event.urls.length; ++i) {
                var folder = FileLocations.normalizeFolder(String(event.urls[i]))
                if (!folder) { event.accepted = false; return }
                paths.push(folder)
            }
            if ((event.supportedActions & Qt.CopyAction) && FileLocations.addFavorites(paths)) event.accept(Qt.CopyAction)
            else event.accepted = false
        }
        Rectangle { anchors.fill: parent; visible: parent.containsDrag; color: "transparent"; radius: FinderAppearance.metric("finder.sidebar.selectionRadius"); border.width: FinderAppearance.metric("finder.drag.targetStroke"); border.color: root.theme.accent }
    }
    ScrollBar.vertical: ScrollBar {
        policy: ScrollBar.AsNeeded
        width: FinderAppearance.metric("finder.scrollbarWidth")
        contentItem: Rectangle { radius: FinderAppearance.metric("finder.scrollbarRadius"); color: FinderAppearance.palette["finder.scrollbar"]; opacity: parent.active ? FinderAppearance.metric("finder.scrollbarActiveOpacity") : 0 }
    }
    delegate: ItemDelegate {
        id: entry
        required property string name
        required property string path
        required property var model
        readonly property string locationIcon: model.icon
        readonly property bool isFavorite: model.favorite
        width: root.width
        height: root.theme.sidebarRowHeight
        highlighted: path === root.currentPath
        padding: 0
        background: Rectangle {
            radius: FinderAppearance.metric("finder.sidebar.selectionRadius")
            color: entry.highlighted ? FinderAppearance.palette["finder.sidebarSelection"] : entry.hovered ? FinderAppearance.palette["finder.sidebarHover"] : "transparent"
            Behavior on color { ColorAnimation { duration: FinderAppearance.motion ? FinderAppearance.metric("finder.hoverDurationMs") : 0 } }
        }
        contentItem: Item {
            LineIcon {
                anchors.left: parent.left
                anchors.leftMargin: FinderAppearance.metric("finder.sidebar.iconInset")
                anchors.verticalCenter: parent.verticalCenter
                width: FinderAppearance.metric("finder.sidebar.iconSize")
                height: FinderAppearance.metric("finder.sidebar.iconSize")
                name: entry.locationIcon
                color: entry.locationIcon === "drive" ? FinderAppearance.palette["finder.secondaryText"] : root.theme.accent
            }
            Text {
                anchors.left: parent.left
                anchors.leftMargin: FinderAppearance.metric("finder.sidebar.textInset")
                anchors.right: parent.right
                anchors.rightMargin: FinderAppearance.metric("finder.sidebar.textRightInset")
                anchors.verticalCenter: parent.verticalCenter
                text: entry.name
                color: root.theme.text
                font.pixelSize: FinderAppearance.metric("finder.type.sidebar")
                font.weight: entry.highlighted ? Font.DemiBold : Font.Normal
                elide: Text.ElideRight
            }
        }
        onClicked: if (!root.dragPath) root.itemClicked(path)
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.RightButton
            onClicked: {
                root.menuPath = entry.path
                root.menuIndex = FileLocations.favoriteIndex(entry.path)
                locationMenu.popup(entry)
            }
        }
        DragHandler {
            id: reorder
            target: null
            acceptedButtons: Qt.LeftButton
            enabled: entry.isFavorite
            onActiveChanged: {
                if (active) { root.dragPath = entry.path; root.updateDrop(entry.mapToItem(root, centroid.position.x, centroid.position.y)) }
                else root.finishDrag()
            }
            onCentroidChanged: if (active) root.updateDrop(entry.mapToItem(root, centroid.position.x, centroid.position.y))
            onCanceled: { root.dragPath = ""; root.dropPath = "" }
        }
        Rectangle {
            visible: root.dragPath.length > 0 && root.dropPath === entry.path
            x: FinderAppearance.metric("finder.sidebar.insertionInset")
            y: root.dropAfter ? parent.height - height / 2 : -height / 2
            width: parent.width - x * 2
            height: FinderAppearance.metric("finder.sidebar.insertionWidth")
            color: root.theme.accent
        }
    }
}
