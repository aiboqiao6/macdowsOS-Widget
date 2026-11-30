import QtQuick 6.5
import macdowsOS.Locations 1.0

Item {
    id: thumbnail
    required property var tab
    required property var nativeShell
    required property FinderTheme theme
    required property size sourceSize
    required property real sourceSidebarWidth
    readonly property real contentScale: width / Math.max(1, sourceSize.width)

    clip: true
    Item {
        width: thumbnail.sourceSize.width
        height: thumbnail.sourceSize.height
        scale: thumbnail.contentScale
        transformOrigin: Item.TopLeft
        enabled: false

        Rectangle {
            width: thumbnail.sourceSidebarWidth
            height: parent.height
            color: thumbnail.theme.sidebar
            SidebarList {
                anchors.fill: parent
                anchors.topMargin: thumbnail.theme.toolbarHeight
                anchors.leftMargin: FinderAppearance.metric("finder.sidebar.inset")
                anchors.rightMargin: anchors.leftMargin
                model: FileLocations.sidebarModel
                currentPath: thumbnail.tab ? thumbnail.tab.currentPath : ""
            }
        }
        Rectangle {
            x: thumbnail.sourceSidebarWidth
            width: parent.width - x
            height: parent.height
            color: thumbnail.theme.content
            Rectangle {
                id: heading
                width: parent.width
                height: thumbnail.theme.toolbarHeight
                color: thumbnail.theme.window
                Text {
                    anchors.fill: parent
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    text: thumbnail.tab ? thumbnail.tab.label : ""
                    color: thumbnail.theme.text
                    font.pixelSize: FinderAppearance.metric("finder.type.title")
                    font.weight: Font.DemiBold
                }
            }
            Loader {
                anchors.top: heading.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                active: thumbnail.tab !== null
                sourceComponent: thumbnail.tab && thumbnail.tab.trash ? trashContent : fileContent
            }
        }
    }
    Component {
        id: fileContent
        FinderItemsView {
            readonly property var browser: thumbnail.tab ? thumbnail.tab.browser : null
            readonly property var controller: browser ? browser.controller : null
            previewOnly: true
            nativeShell: thumbnail.nativeShell
            theme: thumbnail.theme
            currentFolder: controller ? controller.currentFolder : thumbnail.tab ? thumbnail.tab.currentPath : ""
            fileModel: controller ? controller.fileModel : thumbnail.tab ? thumbnail.tab.filteredModel : null
            sourceModel: controller ? controller.sourceModel : thumbnail.tab ? thumbnail.tab.folderModel : null
            viewMode: browser && browser.viewMode !== 2 ? browser.viewMode : 1
            recent: thumbnail.tab ? thumbnail.tab.recent : false
            searchActive: thumbnail.tab ? thumbnail.tab.searchActive : false
            selectedIndexes: controller ? controller.selectedIndexes : []
            selectedIndex: controller ? controller.selectedIndex : -1
            selectedPath: controller ? controller.selectedPath : ""
            selectedName: controller ? controller.selectedName : ""
            selectedIsDir: controller ? controller.selectedIsDir : false
        }
    }
    Component {
        id: trashContent
        FinderTrashView {
            nativeShell: thumbnail.nativeShell
            theme: thumbnail.theme
            live: false
            rows: thumbnail.tab ? thumbnail.tab.trashBrowser.rows : []
            selectedKeys: thumbnail.tab ? thumbnail.tab.trashBrowser.selectedKeys : []
            loading: thumbnail.tab ? thumbnail.tab.trashBrowser.loading : false
            failed: thumbnail.tab ? thumbnail.tab.trashBrowser.failed : false
        }
    }
}
