import QtQuick 6.5
import QtQuick.Controls 6.5
import QtQuick.Layouts 6.5

Item {
    id: root
    required property var browser
    function positionCurrent() { strip.positionViewAtIndex(browser.selectedIndex, ListView.Contain) }
    readonly property bool imageFile: browser.selectedCount === 1 && !browser.selectedIsDir && /\.(png|jpe?g|gif|webp|bmp)$/i.test(browser.selectedName)
    RowLayout {
        anchors.top: parent.top
        anchors.bottom: strip.top
        width: parent.width
        spacing: 0
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Image {
                id: preview
                anchors.fill: parent
                anchors.margins: FinderAppearance.metric("finder.gallery.previewInset")
                source: root.visible && root.imageFile ? root.browser.selectedPath : ""
                sourceSize.width: FinderAppearance.metric("finder.gallery.rasterSize")
                sourceSize.height: FinderAppearance.metric("finder.gallery.rasterSize")
                asynchronous: true
                autoTransform: true
                fillMode: Image.PreserveAspectFit
            }
            FinderDocumentPreview {
                id: documentView
                anchors.fill: preview
                fileUrl: root.browser.selectedCount === 1 && !root.browser.selectedIsDir ? root.browser.selectedPath : ""
                fileName: root.browser.selectedName
                theme: root.browser.theme
                requested: root.visible && root.browser.viewMode === 3
            }
            Image {
                anchors.centerIn: parent
                width: Math.min(parent.width, parent.height) * FinderAppearance.metric("finder.gallery.fallbackRatio")
                height: width
                source: !root.browser.selectedPath ? "" : root.browser.selectedIsDir ? "qrc:/icons/entity-folder.png" : root.browser.fileIconSource(root.browser.selectedPath)
                sourceSize.width: FinderAppearance.metric("finder.gallery.iconRasterSize")
                sourceSize.height: FinderAppearance.metric("finder.gallery.iconRasterSize")
                fillMode: Image.PreserveAspectFit
                visible: !documentView.showing && preview.status !== Image.Ready
            }
            MouseArea {
                anchors.fill: parent
                enabled: !documentView.showing
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: function(mouse) { root.browser.forceActiveFocus(); if (mouse.button === Qt.RightButton) root.browser.showNativeMenu(this, mouse.x, mouse.y, root.browser.selectedCount === 0) }
                onDoubleClicked: function(mouse) { if (mouse.button === Qt.LeftButton) root.browser.openSelected() }
            }
        }
        Rectangle { Layout.fillHeight: true; Layout.preferredWidth: FinderAppearance.metric("finder.separatorWidth"); color: root.browser.theme.separator; visible: details.visible }
        Flickable {
            id: details
            Layout.preferredWidth: Math.min(FinderAppearance.metric("finder.gallery.detailsWidth"),
                                            root.width * FinderAppearance.metric("finder.preview.widthRatio"))
            Layout.fillHeight: true
            visible: root.width >= FinderAppearance.metric("finder.gallery.detailsMinimumWidth") && root.browser.selectedCount > 0
            contentHeight: metadata.height + FinderAppearance.metric("finder.gallery.detailInset") * 2
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            Column {
                id: metadata
                x: FinderAppearance.metric("finder.gallery.detailInset")
                y: x
                width: parent.width - x * 2
                spacing: FinderAppearance.metric("finder.gallery.detailGap")
                Text { width: parent.width; text: root.browser.selectedCount > 1 ? root.browser.selectedCount + " 个项目" : root.browser.selectedName; wrapMode: Text.WrapAnywhere; color: root.browser.theme.text; font.pixelSize: FinderAppearance.metric("finder.type.previewTitle"); font.weight: Font.DemiBold }
                Text { width: parent.width; text: root.browser.selectedCount > 1 ? "多个项目" : root.browser.selectedKind; wrapMode: Text.Wrap; color: root.browser.theme.secondaryText; font.pixelSize: FinderAppearance.metric("finder.type.small") }
                Rectangle { width: parent.width; height: FinderAppearance.metric("finder.separatorWidth"); color: root.browser.theme.separator }
                Text { text: "信息"; color: root.browser.theme.text; font.pixelSize: FinderAppearance.metric("finder.type.body"); font.weight: Font.DemiBold }
                Text { width: parent.width; text: "大小    " + root.browser.selectedSize; color: root.browser.theme.secondaryText; font.pixelSize: FinderAppearance.metric("finder.type.small"); visible: root.browser.selectedCount === 1 }
                Text { text: "修改日期"; color: root.browser.theme.secondaryText; font.pixelSize: FinderAppearance.metric("finder.type.caption"); visible: root.browser.selectedCount === 1 }
                Text { width: parent.width; text: root.browser.selectedModified; wrapMode: Text.Wrap; color: root.browser.theme.text; font.pixelSize: FinderAppearance.metric("finder.type.small"); visible: root.browser.selectedCount === 1 }
            }
            ScrollBar.vertical: ScrollBar { width: FinderAppearance.metric("finder.scrollbarWidth") }
        }
    }
    Rectangle { anchors.bottom: strip.top; width: parent.width; height: FinderAppearance.metric("finder.separatorWidth"); color: root.browser.theme.separator }
    ListView {
        id: strip
        objectName: "galleryStrip"
        anchors.bottom: parent.bottom
        width: parent.width
        height: FinderAppearance.metric("finder.gallery.stripHeight")
        orientation: ListView.Horizontal
        model: root.browser.viewMode === 3 ? root.browser.fileModel : null
        currentIndex: root.browser.selectedIndex
        keyNavigationEnabled: false
        spacing: FinderAppearance.metric("finder.gallery.tileGap")
        leftMargin: FinderAppearance.metric("finder.gallery.stripInset")
        rightMargin: leftMargin
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.horizontal: ScrollBar { height: FinderAppearance.metric("finder.scrollbarWidth") }
        delegate: Item {
            id: tile
            required property int index
            required property string fileName
            required property url fileUrl
            required property bool fileIsDir
            width: FinderAppearance.metric("finder.gallery.tileWidth")
            height: strip.height
            Rectangle { anchors.fill: parent; anchors.margins: FinderAppearance.metric("finder.gallery.tileInset"); radius: FinderAppearance.metric("finder.grid.selectionRadius"); color: root.browser.isSelected(tile.index) ? FinderAppearance.palette["finder.gridSelection"] : "transparent" }
            Image {
                anchors.horizontalCenter: parent.horizontalCenter
                y: FinderAppearance.metric("finder.gallery.tileInset")
                width: FinderAppearance.metric("finder.gallery.thumbnailSize")
                height: width
                source: tile.fileIsDir ? "qrc:/icons/entity-folder.png" : /\.(png|jpe?g|gif|webp|bmp)$/i.test(tile.fileName) ? tile.fileUrl : root.browser.fileIconSource(tile.fileUrl)
                sourceSize.width: FinderAppearance.metric("finder.gallery.thumbnailRasterSize")
                sourceSize.height: FinderAppearance.metric("finder.gallery.thumbnailRasterSize")
                asynchronous: true
                autoTransform: true
                fillMode: Image.PreserveAspectFit
            }
            Text { anchors.bottom: parent.bottom; anchors.bottomMargin: FinderAppearance.metric("finder.gallery.labelBottom"); width: parent.width; text: tile.fileName; horizontalAlignment: Text.AlignHCenter; color: root.browser.theme.text; font.pixelSize: FinderAppearance.metric("finder.type.caption"); elide: Text.ElideMiddle }
            FinderDropTarget { anchors.fill: parent; nativeShell: root.browser.nativeShell; folderPath: tile.fileIsDir ? String(tile.fileUrl) : "" }
            DragHandler { target: null; acceptedButtons: Qt.LeftButton; onActiveChanged: if (active) root.browser.startFileDrag(tile.index) }
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: function(mouse) { root.browser.handleClick(tile.index, mouse); if (mouse.button === Qt.RightButton) root.browser.showNativeMenu(tile, mouse.x, mouse.y, false) }
                onDoubleClicked: function(mouse) { if (mouse.button === Qt.LeftButton) { root.browser.select(tile.index); root.browser.openSelected() } }
            }
        }
    }
}
