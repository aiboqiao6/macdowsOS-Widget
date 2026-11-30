import QtQuick 6.5
import QtQuick.Controls 6.5
import QtQuick.Layouts 6.5
import Qt.labs.folderlistmodel 6.5
import macdowsOS.Locations 1.0

Item {
    id: root
    required property var nativeShell
    property string currentFolder: ""
    property var sortModel
    property FinderTheme theme: FinderTheme {}
    property var columns: []
    property var activeColumn: null
    readonly property var activeBrowser: activeColumn ? activeColumn.browser : null
    property bool synchronizing: false
    property string emittedFolder: ""
    readonly property bool previewEligible: activeBrowser && activeColumn === columns[columns.length - 1] && activeBrowser.selectedCount === 1 && !activeBrowser.selectedIsDir
    readonly property real columnWidth: FinderAppearance.metric("finder.columns.width")
    signal locationChanged(string path)
    signal folderClicked(string path)
    signal folderWindowRequested(string path)
    signal renameRequested(string path, string name)
    signal fileClicked(string path)
    signal selectionEdited()
    function focusFolder(path) {
        for (var i = 0; i < columns.length; ++i) if (columns[i].folderPath === path) {
            activeColumn = columns[i]
            reveal(activeColumn)
            return
        }
    }
    function refresh() {
        for (var i = 0; i < columns.length; ++i) columns[i].refresh()
    }
    function reset() { synchronizing = true; trim(0); emittedFolder = ""; synchronizing = false }
    function trim(length) {
        var removed = columns.slice(length)
        columns = columns.slice(0, length)
        if (removed.indexOf(activeColumn) >= 0) activeColumn = columns.length ? columns[columns.length - 1] : null
        for (var i = 0; i < removed.length; ++i) { removed[i].visible = false; removed[i].destroy() }
    }
    function append(path) {
        var column = columnComponent.createObject(scroller.contentItem, { folderPath: path, columnIndex: columns.length })
        if (!column) return null
        columns = columns.concat([column])
        return column
    }
    function reveal(column) {
        if (!column) return
        scroller.contentX = Math.max(0, Math.min(column.x, scroller.contentWidth - scroller.width))
    }
    function publish(path) {
        if (!path) return
        emittedFolder = path
        locationChanged(path)
    }
    function activate(column, expand, focusNext) {
        if (synchronizing || !column) return
        activeColumn = column
        var index = columns.indexOf(column)
        if (index < 0) return
        var browser = column.browser
        if (expand && browser.selectedCount === 1 && browser.selectedIsDir) {
            var target = browser.selectedPath
            column.childPath = target
            if (!columns[index + 1] || columns[index + 1].folderPath !== target) { trim(index + 1); append(target) }
            else trim(index + 2)
            var next = columns[index + 1]
            if (focusNext && next) { activeColumn = next; next.browser.forceActiveFocus() }
            reveal(next)
            publish(focusNext ? target : column.folderPath)
        } else {
            column.childPath = ""
            trim(index + 1)
            reveal(column)
            if (previewEligible) revealTimer.restart()
            publish(column.folderPath)
        }
    }
    function syncFolder() {
        if (!visible || !currentFolder || FileLocations.nativePath(currentFolder).toLowerCase() === FileLocations.nativePath(emittedFolder).toLowerCase()) return
        var target = FileLocations.normalizeFolder(currentFolder)
        if (!target) return
        synchronizing = true
        var paths = [target]
        var parent = FileLocations.parentFolder(target)
        while (parent && parent !== paths[0] && paths.length < 256) {
            paths.unshift(parent)
            var next = FileLocations.parentFolder(parent)
            if (next === parent) break
            parent = next
        }
        var common = 0
        while (common < paths.length && common < columns.length && columns[common].folderPath === paths[common]) ++common
        trim(common)
        for (var i = common; i < paths.length; ++i) append(paths[i])
        for (var j = 0; j + 1 < columns.length; ++j) { columns[j].childPath = paths[j + 1]; columns[j].restoreChild() }
        activeColumn = columns.length ? columns[columns.length - 1] : null
        if (activeColumn) { activeColumn.childPath = ""; reveal(activeColumn) }
        synchronizing = false
    }
    onCurrentFolderChanged: syncFolder()
    onVisibleChanged: if (visible) syncFolder()
    Component.onCompleted: syncFolder()
    Flickable {
        id: scroller
        objectName: "finderColumns"
        anchors.fill: parent
        contentWidth: (root.columns.length + (root.previewEligible ? 1 : 0)) * root.columnWidth
        contentHeight: height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.horizontal: ScrollBar { height: FinderAppearance.metric("finder.scrollbarWidth") }
    }
    Timer {
        id: revealTimer
        interval: 0
        onTriggered: if (root.activeColumn && root.previewEligible)
            scroller.contentX = Math.max(0, scroller.contentWidth - scroller.width)
    }
    Item {
        id: filePreview
        parent: scroller.contentItem
        x: root.columns.length * root.columnWidth
        width: root.columnWidth
        height: scroller.height
        visible: root.previewEligible
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: FinderAppearance.metric("finder.columns.previewInset")
            spacing: FinderAppearance.metric("finder.columns.previewGap")
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Image {
                    id: columnImage
                    anchors.fill: parent
                    source: filePreview.visible && /\.(png|jpe?g|gif|webp|bmp)$/i.test(root.activeBrowser.selectedName) ? root.activeBrowser.selectedPath : ""
                    sourceSize.width: FinderAppearance.metric("finder.columns.previewRasterSize")
                    sourceSize.height: FinderAppearance.metric("finder.columns.previewRasterSize")
                    asynchronous: true
                    autoTransform: true
                    fillMode: Image.PreserveAspectFit
                }
                FinderDocumentPreview {
                    id: columnDocument
                    anchors.fill: parent
                    fileUrl: root.previewEligible ? root.activeBrowser.selectedPath : ""
                    fileName: root.previewEligible ? root.activeBrowser.selectedName : ""
                    theme: root.theme
                }
                Image {
                    anchors.centerIn: parent
                    width: Math.min(parent.width, parent.height, FinderAppearance.metric("finder.columns.previewIconSize"))
                    height: width
                    source: filePreview.visible ? root.activeBrowser.fileIconSource(root.activeBrowser.selectedPath) : ""
                    sourceSize.width: FinderAppearance.metric("finder.preview.iconRasterSize")
                    sourceSize.height: FinderAppearance.metric("finder.preview.iconRasterSize")
                    fillMode: Image.PreserveAspectFit
                    visible: !columnDocument.showing && columnImage.status !== Image.Ready
                }
            }
            Text { Layout.fillWidth: true; text: filePreview.visible ? root.activeBrowser.selectedName : ""; color: root.theme.text; font.pixelSize: FinderAppearance.metric("finder.type.previewTitle"); font.weight: Font.DemiBold; wrapMode: Text.WrapAnywhere; maximumLineCount: FinderAppearance.metric("finder.columns.previewTitleLines"); elide: Text.ElideMiddle }
            Text { Layout.fillWidth: true; text: filePreview.visible ? root.activeBrowser.selectedKind + " · " + root.activeBrowser.selectedSize : ""; color: root.theme.secondaryText; font.pixelSize: FinderAppearance.metric("finder.type.small"); wrapMode: Text.Wrap }
            Text { Layout.fillWidth: true; text: filePreview.visible ? root.activeBrowser.selectedModified : ""; color: root.theme.secondaryText; font.pixelSize: FinderAppearance.metric("finder.type.small"); wrapMode: Text.Wrap }
        }
        MouseArea {
            anchors.fill: parent
            enabled: !columnDocument.showing
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onClicked: function(mouse) { if (root.activeBrowser) { root.activeBrowser.forceActiveFocus(); if (mouse.button === Qt.RightButton) root.activeBrowser.showNativeMenu(this, mouse.x, mouse.y, false) } }
            onDoubleClicked: function(mouse) { if (mouse.button === Qt.LeftButton && root.activeBrowser) root.activeBrowser.openSelected() }
        }
    }
    Component {
        id: columnComponent
        Item {
            id: column
            required property string folderPath
            required property int columnIndex
            property string childPath: ""
            readonly property alias browser: entries
            x: columnIndex * root.columnWidth
            width: root.columnWidth
            height: scroller.height
            function refresh() { model.folder = ""; model.folder = column.folderPath }
            function restoreChild() {
                if (!childPath || model.status !== FolderListModel.Ready) return
                for (var i = 0; i < filtered.count; ++i)
                    if (String(filtered.get(i, "fileUrl")) === childPath) { entries.select(i, Qt.NoModifier, true); return }
            }
            Timer { id: restoreTimer; interval: 0; onTriggered: column.restoreChild() }
            FolderListModel {
                id: model
                folder: column.folderPath
                showDirs: true
                showFiles: true
                showDotAndDotDot: false
                showDirsFirst: true
                showHidden: root.sortModel ? root.sortModel.showHidden : false
                sortField: root.sortModel ? root.sortModel.sortField : FolderListModel.Name
                sortReversed: root.sortModel ? root.sortModel.sortReversed : false
                sortCaseSensitive: false
                onStatusChanged: if (status === FolderListModel.Ready) restoreTimer.restart()
                onCountChanged: restoreTimer.restart()
            }
            FileFilterModel { id: filtered; sourceModel: model }
            FinderItemsView {
                id: entries
                anchors.fill: parent
                anchors.rightMargin: FinderAppearance.metric("finder.separatorWidth")
                nativeShell: root.nativeShell
                fileModel: filtered
                sourceModel: model
                currentFolder: column.folderPath
                focus: false
                columnMode: true
                selectionActive: root.activeColumn === column
                viewMode: 1
                theme: root.theme
                onSelectionActivated: root.activate(column, true, false)
                onActiveFocusChanged: if (activeFocus) root.activeColumn = column
                onParentRequested: {
                    if (column.columnIndex > 0) {
                        var previous = root.columns[column.columnIndex - 1]
                        root.activeColumn = previous
                        previous.browser.forceActiveFocus()
                        root.reveal(previous)
                        root.publish(previous.folderPath)
                    }
                }
                onFolderClicked: root.activate(column, true, true)
                onFolderWindowRequested: function(path) { root.folderWindowRequested(path) }
                onRenameRequested: function(path, name) { root.renameRequested(path, name) }
                onFileClicked: function(path) { root.fileClicked(path) }
                onSelectionEdited: root.selectionEdited()
            }
            Rectangle { anchors.right: parent.right; width: FinderAppearance.metric("finder.separatorWidth"); height: parent.height; color: root.theme.separator }
        }
    }
}
