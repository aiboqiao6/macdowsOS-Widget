import QtQuick 6.5
import QtQuick.Controls 6.5
import Qt.labs.folderlistmodel 6.5
import macdowsOS.Locations 1.0

Item {
    id: root
    property var fileModel
    property var sourceModel
    required property var nativeShell
    property string currentFolder: ""
    property bool searchActive: false
    property bool recent: false
    readonly property bool computer: currentFolder === FileLocations.computerUrl()
    property FinderTheme theme: FinderTheme {}
    property int viewMode: 1
    readonly property bool iconView: viewMode === 0
    readonly property bool grouped: !columnMode && fileModel && fileModel.grouping > 0
    readonly property int iconColumns: Math.max(1, Math.floor((width - 2 * FinderAppearance.metric("finder.grid.inset")) / FinderAppearance.metric("finder.grid.minimumCellWidth")))
    readonly property var groupedRows: {
        var revision = !columnMode && fileModel ? fileModel.groupingRevision : 0
        return grouped && iconView ? fileModel.groupGridRows(iconColumns) : []
    }
    readonly property var folderTransfers: {
        const folderKey = root.nativeShell.transferKey(root.currentFolder)
        return root.nativeShell.transferPlaceholders.filter(item => item.folderKey === folderKey)
    }
    property bool previewOnly: false
    property bool columnMode: false
    property bool selectionActive: true
    signal selectionActivated()
    signal selectionEdited()
    signal parentRequested()
    property int selectedIndex: -1
    property var selectedIndexes: []
    property int selectionAnchor: -1
    readonly property int selectedCount: selectedIndexes.length
    property string selectedPath: ""
    property string selectedName: ""
    property string selectedKind: ""
    property string selectedSize: ""
    property string selectedModified: ""
    property bool selectedIsDir: false
    readonly property int count: fileModel ? fileModel.count : 0
    readonly property real nameWidth: columnMode ? width - 2 * FinderAppearance.metric("finder.list.inset") : Math.floor((width - 2 * FinderAppearance.metric("finder.list.inset")) * FinderAppearance.metric("finder.list.nameRatio"))
    readonly property real kindWidth: columnMode ? 0 : Math.floor((width - 2 * FinderAppearance.metric("finder.list.inset")) * FinderAppearance.metric("finder.list.kindRatio"))
    readonly property real dateWidth: width - 2 * FinderAppearance.metric("finder.list.inset") - nameWidth - kindWidth
    signal folderClicked(string path)
    signal folderWindowRequested(string path)
    signal renameRequested(string path, string name)
    signal fileClicked(string path)

    function formatSize(bytes) {
        if (bytes < 1024) return bytes + " B"
        if (bytes < 1048576) return (bytes / 1024).toFixed(1) + " KB"
        if (bytes < 1073741824) return (bytes / 1048576).toFixed(1) + " MB"
        return (bytes / 1073741824).toFixed(1) + " GB"
    }
    function kindLabel(name, isDir) {
        if (isDir) return computer ? "宗卷" : "文件夹"
        var suffix = name.slice(name.lastIndexOf(".") + 1).toLowerCase()
        var kinds = { txt: "纯文本文稿", md: "Markdown 文稿", html: "HTML 文稿", htm: "HTML 文稿",
            pdf: "PDF 文稿", docx: "Word 文稿", pptx: "PowerPoint 演示文稿", xlsx: "Excel 工作簿",
            png: "PNG 图像", jpg: "JPEG 图像", jpeg: "JPEG 图像", webp: "WebP 图像", gif: "GIF 图像",
            mp4: "MPEG-4 影片", mov: "QuickTime 影片", mp3: "MP3 音频", zip: "ZIP 压缩归档",
            exe: "Windows 应用程序", jar: "Java JAR 文件", sh: "Shell Script", qml: "QML 文稿" }
        return kinds[suffix] || (name.lastIndexOf(".") > 0 ? suffix.toUpperCase() + " 文件" : "文件")
    }
    function formatDate(value) {
        var date = new Date(value)
        if (isNaN(date.getTime())) return "—"
        var today = new Date()
        var midnight = new Date(today.getFullYear(), today.getMonth(), today.getDate())
        var days = Math.floor((midnight.getTime() - new Date(date.getFullYear(), date.getMonth(), date.getDate()).getTime()) / 86400000)
        if (days >= 0 && days <= 2)
            return ["今天", "昨天", "前天"][days] + " " + Qt.formatDateTime(date, "hh:mm")
        return Qt.formatDateTime(date, "yyyy年M月d日 hh:mm")
    }
    function itemValue(index, role) { var revision = fileModel.groupingRevision; return fileModel.get(index, role) }
    function fileIconSource(url) { return "image://file-icons/" + encodeURIComponent(String(url)) }
    function isSelected(index) { return selectedIndexes.indexOf(index) !== -1 }
    function selectedPaths(foldersOnly) {
        var paths = []
        if (!fileModel) return paths
        for (var i = 0; i < selectedIndexes.length; ++i) {
            var index = selectedIndexes[i]
            if (index >= 0 && index < count && (!foldersOnly || fileModel.isFolder(index)))
                paths.push(String(fileModel.get(index, "fileUrl")))
        }
        return paths
    }
    function updatePrimary(index) {
        selectedIndex = index
        selectedPath = index < 0 ? "" : String(fileModel.get(index, "fileUrl"))
        selectedName = index < 0 ? "" : fileModel.get(index, "fileName")
        selectedIsDir = index >= 0 && fileModel.isFolder(index)
        selectedKind = index < 0 ? "" : kindLabel(selectedName, selectedIsDir)
        selectedSize = index < 0 || selectedIsDir ? "—" : formatSize(fileModel.get(index, "fileSize"))
        selectedModified = index < 0 ? "" : formatDate(fileModel.get(index, "fileModified"))
    }
    function clearSelection() {
        if (previewOnly) return
        selectedIndexes = []
        selectionAnchor = -1
        updatePrimary(-1)
    }
    function dismissSelection() {
        selectionEdited()
        clearSelection()
    }
    function select(index, modifiers, restoring) {
        if (!restoring) selectionEdited()
        if (!fileModel || index < 0 || index >= count) { clearSelection(); return }
        modifiers = modifiers || Qt.NoModifier
        var extend = (modifiers & Qt.ShiftModifier) !== 0
        var toggle = (modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0
        var next = toggle ? selectedIndexes.slice() : []
        if (extend) {
            var anchor = selectionAnchor >= 0 ? selectionAnchor : (selectedIndex >= 0 ? selectedIndex : index)
            selectionAnchor = anchor
            for (var row = Math.min(anchor, index); row <= Math.max(anchor, index); ++row)
                if (next.indexOf(row) === -1) next.push(row)
        } else if (toggle) {
            var found = next.indexOf(index)
            if (found === -1) next.push(index)
            else next.splice(found, 1)
            selectionAnchor = index
        } else {
            next = [index]
            selectionAnchor = index
        }
        next.sort(function(a, b) { return a - b })
        selectedIndexes = next
        updatePrimary(next.indexOf(index) !== -1 ? index : next.length ? next[next.length - 1] : -1)
    }
    function restoreSelection(paths) {
        var next = []
        var keys = new Set(paths.map(function(path) { return FileLocations.nativePath(path).toLowerCase() }))
        for (var row = 0; row < count; ++row)
            if (keys.has(FileLocations.nativePath(fileModel.get(row, "fileUrl")).toLowerCase())) next.push(row)
        selectedIndexes = next
        selectionAnchor = next.length ? next[0] : -1
        updatePrimary(next.length ? next[next.length - 1] : -1)
        positionCurrent()
        return next.length
    }
    function selectAll() {
        selectionEdited()
        var next = []
        for (var i = 0; i < count; ++i) next.push(i)
        selectedIndexes = next
        selectionAnchor = next.length ? 0 : -1
        updatePrimary(next.length ? (selectedIndex >= 0 ? selectedIndex : 0) : -1)
    }
    function handleClick(index, mouse) {
        root.forceActiveFocus()
        if (mouse.button !== Qt.RightButton || !isSelected(index)) select(index, mouse.modifiers)
        selectionActivated()
    }
    function openSelected() {
        var paths = selectedPaths()
        var multiple = paths.length > 1
        var directories = []
        for (var index = 0; index < selectedIndexes.length; ++index)
            directories.push(fileModel.isFolder(selectedIndexes[index]))
        // Snapshot before navigation changes the model/selection.
        for (var i = 0; i < paths.length; ++i) {
            if (directories[i]) {
                if (multiple) folderWindowRequested(paths[i])
                else folderClicked(paths[i])
            } else fileClicked(paths[i])
        }
    }
    function sortBy(field) {
        clearSelection()
        if (sourceModel.sortField === field) sourceModel.sortReversed = !sourceModel.sortReversed
        else { sourceModel.sortField = field; sourceModel.sortReversed = recent && field === FolderListModel.Unsorted }
    }
    function startFileDrag(index) {
        if (!isSelected(index)) select(index)
        forceActiveFocus()
        nativeShell.beginFileDrag(selectedPaths())
    }
    function showContextMenu() {
        positionCurrent()
        var item = viewMode === 1 && selectedIndex >= 0 ? list.itemAtIndex(selectedIndex) : null
        if (item) showNativeMenu(item, FinderAppearance.metric("finder.list.menuAnchorX"), item.height / 2, false)
        else showNativeMenu(root, FinderAppearance.metric("finder.list.menuAnchorX"), FinderAppearance.metric("finder.list.menuAnchorY"), selectedPath === "")
    }
    function showNativeMenu(anchor, x, y, background) {
        if (!background || !recent)
            nativeShell.showSelectionMenu(background ? [currentFolder] : selectedPaths(), anchor, x, y, background)
    }
    function captureGroupingRows() {
        if (!FinderAppearance.motion || !visible || columnMode || viewMode !== 1)
            return []
        const rows = []
        const indexes = selectedIndexes.slice().sort((left, right) => left - right)
        for (let order = 0; order < indexes.length; ++order) {
            const row = list.itemAtIndex(indexes[order])
            if (!row) continue
            const position = row.mapToItem(list, row.groupIconX, 0)
            if (position.y + row.height > 0 && position.y < list.height) {
                rows.push({
                    x: position.x, y: position.y, height: row.height,
                    path: String(row.fileUrl), name: row.fileName, directory: row.fileIsDir,
                    order: order, selectionCount: indexes.length
                })
            }
        }
        return rows
    }
    function animateGroupingRows(rows) {
        if (!rows.length || !FinderAppearance.motion || !visible || columnMode || viewMode !== 1)
            return
        list.forceLayout()
        const destination = list.itemAtIndex(selectedIndex)
        if (!destination) return
        groupRowsAnimation.stop()
        groupingOverlay.destination = destination.mapToItem(list, destination.groupIconX, destination.height / 2)
        groupingOverlay.rows = rows
        groupingOverlay.slide = 0
        groupingOverlay.collapse = 0
        groupRowsAnimation.start()
    }
    function clearGroupingAnimation() {
        groupRowsAnimation.stop()
        groupingOverlay.rows = []
    }
    onVisibleChanged: if (!visible) clearGroupingAnimation()
    onCurrentFolderChanged: clearGroupingAnimation()
    onViewModeChanged: clearGroupingAnimation()
    Connections {
        target: FinderAppearance
        function onAppearanceChanged() { if (!FinderAppearance.motion) root.clearGroupingAnimation() }
    }
    function moveSelection(amount, modifiers) {
        if (!count) return
        select(Math.max(0, Math.min(count - 1, selectedIndex < 0 ? 0 : selectedIndex + amount)),
               (modifiers || Qt.NoModifier) & Qt.ShiftModifier)
        positionCurrent()
        selectionActivated()
    }
    function positionCurrent() {
        if (iconView && grouped) {
            for (var row = 0; row < groupedRows.length; ++row)
                if (groupedRows[row].indices && groupedRows[row].indices.indexOf(selectedIndex) >= 0) { groupedGrid.positionViewAtIndex(row, ListView.Contain); break }
        }
        else if (iconView) grid.positionViewAtIndex(selectedIndex, GridView.Contain)
        else if (viewMode === 3) gallery.positionCurrent()
        else list.positionViewAtIndex(selectedIndex, ListView.Contain)
    }
    focus: true
    Keys.onUpPressed: function(event) { moveSelection(iconView ? -Math.max(1, Math.floor(grid.width / grid.cellWidth)) : -1, event.modifiers) }
    Keys.onDownPressed: function(event) { moveSelection(iconView ? Math.max(1, Math.floor(grid.width / grid.cellWidth)) : 1, event.modifiers) }
    Keys.onLeftPressed: function(event) { if (columnMode) parentRequested(); else if (viewMode !== 1) moveSelection(-1, event.modifiers) }
    Keys.onRightPressed: function(event) { if (columnMode) { if (selectedIsDir) folderClicked(selectedPath) } else if (viewMode !== 1) moveSelection(1, event.modifiers) }
    Keys.onReturnPressed: openSelected()
    Keys.onEnterPressed: openSelected()
    Keys.onEscapePressed: dismissSelection()
    Keys.onMenuPressed: showContextMenu()
    Keys.onPressed: function(event) {
        var commandModifier = (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0
        if (commandModifier && event.key === Qt.Key_Z) {
            nativeShell.queueFileCommand((event.modifiers & Qt.ShiftModifier) ? "redo" : "undo", [currentFolder], true)
            event.accepted = true; return
        }
        if (commandModifier && (event.key === Qt.Key_C || event.key === Qt.Key_X)) {
            if (selectedCount) nativeShell.queueFileCommand(event.key === Qt.Key_C ? "copy" : "cut", selectedPaths())
            event.accepted = true; return
        }
        if (commandModifier && event.key === Qt.Key_V && !(event.modifiers & Qt.AltModifier)) {
            if (!recent && !computer) {
                nativeShell.queueFileCommand("paste", [selectedCount === 1 && selectedIsDir ? selectedPath : currentFolder], true)
            }
            event.accepted = true; return
        }
        if (event.key === Qt.Key_Delete && !(event.modifiers & Qt.ShiftModifier)) {
            if (selectedCount) nativeShell.queueFileCommand("delete", selectedPaths())
            event.accepted = true; return
        }
        if (event.key === Qt.Key_F2) {
            if (selectedCount === 1) renameRequested(selectedPath, selectedName)
            event.accepted = true; return
        }
        if (event.key === Qt.Key_A && (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier))) {
            selectAll(); event.accepted = true; return
        }
        if (event.key === Qt.Key_Home || event.key === Qt.Key_End) {
            select(event.key === Qt.Key_Home ? 0 : count - 1, event.modifiers & Qt.ShiftModifier)
            positionCurrent()
            selectionActivated()
            event.accepted = true; return
        }
        if (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)) {
            showContextMenu()
            event.accepted = true
        }
    }
    Connections {
        target: root.fileModel
        ignoreUnknownSignals: true
        function onModelReset() { root.clearSelection() }
        function onLayoutChanged() { root.clearSelection() }
        function onRowsInserted() { root.clearSelection() }
        function onRowsRemoved() { root.clearSelection() }
        function onSearchTextChanged() { root.clearSelection() }
        function onSearchKindChanged() { root.clearSelection() }
    }
    Connections {
        target: root.sourceModel
        function onFolderChanged() { root.clearSelection(); list.positionViewAtBeginning(); grid.positionViewAtBeginning() }
        function onNameFiltersChanged() { root.clearSelection() }
        function onSortFieldChanged() { root.clearSelection() }
        function onSortReversedChanged() { root.clearSelection() }
        function onShowHiddenChanged() { root.clearSelection() }
        function onCountChanged() { root.clearSelection() }
    }
    onSearchActiveChanged: clearSelection()
    Connections {
        target: root.fileModel
        function onCountChanged() { root.clearSelection() }
    }

    Rectangle {
        id: header
        visible: root.viewMode === 1 && !root.columnMode
        width: root.width
        height: visible ? FinderAppearance.metric("finder.list.headerHeight") : 0
        color: root.theme.content
        Row {
            x: FinderAppearance.metric("finder.list.inset")
            height: parent.height
            Repeater {
                model: [ { label: "名称", field: FolderListModel.Name, size: root.nameWidth },
                         { label: "种类", field: FolderListModel.Type, size: root.kindWidth },
                         { label: root.recent ? "上次打开日期" : "修改日期",
                           field: root.recent ? FolderListModel.Unsorted : FolderListModel.Time, size: root.dateWidth } ]
                delegate: Item {
                    required property var modelData
                    required property int index
                    width: modelData.size
                    height: header.height
                    Rectangle { visible: index > 0; width: 1; height: FinderAppearance.metric("finder.list.headerSeparatorHeight"); anchors.verticalCenter: parent.verticalCenter; color: FinderAppearance.palette["finder.separator"] }
                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: index === 0 ? FinderAppearance.metric("finder.list.headerNameInset") : FinderAppearance.metric("finder.list.cellPadding")
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.label
                        font.pixelSize: FinderAppearance.metric("finder.type.small")
                        font.weight: root.sourceModel && root.sourceModel.sortField === modelData.field ? Font.DemiBold : Font.Normal
                        color: root.sourceModel && root.sourceModel.sortField === modelData.field ? root.theme.text : root.theme.secondaryText
                    }
                    LineIcon {
                        anchors.right: parent.right
                        anchors.rightMargin: FinderAppearance.metric("finder.list.headerRightInset")
                        anchors.verticalCenter: parent.verticalCenter
                        width: FinderAppearance.metric("finder.list.sortIconSize"); height: FinderAppearance.metric("finder.list.sortIconSize")
                        visible: root.sourceModel && root.sourceModel.sortField === modelData.field
                        name: root.sourceModel && root.sourceModel.sortReversed ? "chevron-down" : "chevron-up"
                        color: root.theme.secondaryText
                    }
                    MouseArea { anchors.fill: parent; onClicked: root.sortBy(modelData.field) }
                }
            }
        }
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: root.theme.separator }
    }

    // Both views use the same selection and activation controller.
    component FileImage: Item {
        property string path
        property bool directory
        Image {
            id: asset
            anchors.fill: parent
            source: parent.directory && !root.computer ? "qrc:/icons/entity-folder.png" : root.fileIconSource(parent.path)
            sourceSize.width: FinderAppearance.metric("finder.list.iconRasterSize")
            sourceSize.height: FinderAppearance.metric("finder.list.iconRasterSize")
            fillMode: Image.PreserveAspectFit
        }
        LineIcon { anchors.fill: parent; visible: asset.status === Image.Error; name: root.computer ? "drive" : (parent.directory ? "folder" : "file"); color: FinderAppearance.palette["finder.accent"] }
    }

    ListView {
        id: list
        objectName: "fileList"
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        width: parent.width
        topMargin: FinderAppearance.metric("finder.list.topInset")
        bottomMargin: FinderAppearance.metric("finder.list.bottomInset")
        visible: root.viewMode === 1
        section.property: root.grouped ? "fileGroup" : ""
        section.delegate: Item {
            required property string section
            width: list.width
            height: FinderAppearance.metric("finder.group.headerHeight")
            Text { anchors.fill: parent; anchors.leftMargin: FinderAppearance.metric("finder.list.inset"); verticalAlignment: Text.AlignVCenter; text: parent.section; font.pixelSize: FinderAppearance.metric("finder.type.body"); font.weight: Font.DemiBold; color: root.theme.secondaryText }
        }
        model: root.viewMode === 1 ? root.fileModel : null
        clip: true
        currentIndex: root.selectedIndex
        keyNavigationEnabled: false
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded; width: FinderAppearance.metric("finder.scrollbarWidth") }
        footer: Column {
            width: list.width
            Repeater {
                model: root.folderTransfers
                delegate: Item {
                    id: pendingRow
                    required property var modelData
                    width: list.width
                    height: root.theme.rowHeight
                    FileImage {
                        x: FinderAppearance.metric("finder.list.inset") + FinderAppearance.metric("finder.list.iconInset")
                        anchors.verticalCenter: parent.verticalCenter
                        width: FinderAppearance.metric("finder.list.iconSize")
                        height: width
                        path: pendingRow.modelData.iconUrl
                        directory: pendingRow.modelData.directory
                        opacity: FinderAppearance.metric("finder.disabledOpacity")
                    }
                    Text {
                        x: FinderAppearance.metric("finder.list.inset") + FinderAppearance.metric("finder.list.nameInset")
                        width: Math.max(0, pendingProgress.x - x - FinderAppearance.metric("finder.list.cellPadding"))
                        anchors.verticalCenter: parent.verticalCenter
                        text: pendingRow.modelData.name
                        color: root.theme.secondaryText
                        font.pixelSize: FinderAppearance.metric("finder.type.list")
                        elide: Text.ElideMiddle
                    }
                    RowTransferProgress {
                        id: pendingProgress
                        objectName: "finderDestinationRowTransferStop"
                        x: FinderAppearance.metric("finder.list.inset") + root.nameWidth - width
                        anchors.verticalCenter: parent.verticalCenter
                        fileUrl: pendingRow.modelData.url
                    }
                }
            }
        }
        delegate: Item {
            id: row
            required property int index
            required property string fileName
            required property url fileUrl
            required property bool fileIsDir
            required property date fileModified
            width: list.width
            height: root.theme.rowHeight
            readonly property bool selected: root.isSelected(index)
            readonly property real groupIconX: FinderAppearance.metric("finder.list.inset")
                + FinderAppearance.metric("finder.list.iconInset")
            Rectangle {
                x: FinderAppearance.metric("finder.list.selectionInset"); width: parent.width - 2 * FinderAppearance.metric("finder.list.selectionInset"); height: parent.height - 1
                radius: FinderAppearance.metric("finder.list.selectionRadius")
                color: row.selected ? (root.selectionActive ? root.theme.selection : FinderAppearance.palette["finder.inactiveSelection"]) : rowMouse.containsMouse ? FinderAppearance.palette["finder.rowHover"] : !root.columnMode && row.index % 2 ? root.theme.stripe : "transparent"
            }
            Row {
                x: FinderAppearance.metric("finder.list.inset")
                height: parent.height
                Item {
                    width: root.nameWidth
                    height: parent.height
                    LineIcon { x: root.columnMode ? parent.width - FinderAppearance.metric("finder.list.disclosureSize") : FinderAppearance.metric("finder.list.disclosureInset"); anchors.verticalCenter: parent.verticalCenter; width: FinderAppearance.metric("finder.list.disclosureSize"); height: FinderAppearance.metric("finder.list.disclosureSize"); name: "chevron-right"; color: row.selected && root.selectionActive ? FinderAppearance.palette["finder.selectedText"] : FinderAppearance.palette["finder.secondaryText"]; visible: row.fileIsDir && !(root.columnMode && rowProgress.visible) }
                    FileImage { x: FinderAppearance.metric("finder.list.iconInset"); anchors.verticalCenter: parent.verticalCenter; width: FinderAppearance.metric("finder.list.iconSize"); height: FinderAppearance.metric("finder.list.iconSize"); path: String(row.fileUrl); directory: row.fileIsDir }
                    Text { x: FinderAppearance.metric("finder.list.nameInset"); width: Math.max(0, rowProgress.visible
                        ? rowProgress.x - FinderAppearance.metric("finder.list.inset") - FinderAppearance.metric("finder.list.cellPadding") - x
                        : parent.width - (root.columnMode ? FinderAppearance.metric("finder.columns.labelRightInset") : FinderAppearance.metric("finder.list.nameRightOffset"))); anchors.verticalCenter: parent.verticalCenter; text: row.fileName; color: row.selected && root.selectionActive ? FinderAppearance.palette["finder.selectedText"] : root.theme.text; font.pixelSize: FinderAppearance.metric("finder.type.list"); elide: Text.ElideMiddle }
                }
                Text { visible: !root.columnMode; width: root.kindWidth; height: parent.height; leftPadding: FinderAppearance.metric("finder.list.cellPadding"); rightPadding: FinderAppearance.metric("finder.list.cellPadding"); verticalAlignment: Text.AlignVCenter; text: root.kindLabel(row.fileName, row.fileIsDir); color: row.selected && root.selectionActive ? FinderAppearance.palette["finder.selectedText"] : root.theme.secondaryText; font.pixelSize: FinderAppearance.metric("finder.type.list"); elide: Text.ElideMiddle }
                Text { visible: !root.columnMode; width: root.dateWidth; height: parent.height; leftPadding: FinderAppearance.metric("finder.list.cellPadding"); rightPadding: FinderAppearance.metric("finder.list.cellPadding"); verticalAlignment: Text.AlignVCenter; text: root.formatDate(root.recent ? root.itemValue(row.index, "fileOpened") : row.fileModified); color: row.selected && root.selectionActive ? FinderAppearance.palette["finder.selectedText"] : root.theme.secondaryText; font.pixelSize: FinderAppearance.metric("finder.type.list"); elide: Text.ElideRight }
            }
            FinderDropTarget { anchors.fill: parent; nativeShell: root.nativeShell; folderPath: row.fileIsDir ? String(row.fileUrl) : ""; targetRadius: FinderAppearance.metric("finder.list.selectionRadius") }
            DragHandler { target: null; acceptedButtons: Qt.LeftButton; onActiveChanged: if (active) root.startFileDrag(row.index) }
            MouseArea {
                id: rowMouse
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                hoverEnabled: true
                onClicked: function(mouse) { root.handleClick(row.index, mouse); if (mouse.button === Qt.RightButton) root.showNativeMenu(row, mouse.x, mouse.y, false) }
                onDoubleClicked: function(mouse) { if (mouse.button === Qt.LeftButton) { root.select(row.index); root.openSelected() } }
            }
            RowTransferProgress {
                id: rowProgress
                objectName: "finderRowTransferStop"
                x: FinderAppearance.metric("finder.list.inset") + root.nameWidth - width
                anchors.verticalCenter: parent.verticalCenter
                fileUrl: String(row.fileUrl)
            }
        }
        MouseArea {
            parent: list.contentItem
            y: list.contentHeight
            width: list.width
            height: Math.max(0, list.height + list.contentY - y)
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onClicked: function(mouse) { root.dismissSelection(); root.forceActiveFocus(); if (mouse.button === Qt.RightButton) root.showNativeMenu(this, mouse.x, mouse.y, true) }
        }
    }
    Item {
        id: groupingOverlay
        anchors.fill: list
        clip: true
        enabled: false
        property var rows: []
        property point destination
        property real slide: 0
        property real collapse: 0
        readonly property real slideDistance: FinderAppearance.metric("finder.grouping.listSlideDistance")
        readonly property int duration: FinderAppearance.metric("finder.grouping.listAnimationMs")
        readonly property int slideDuration: Math.floor(duration / 2)
        Repeater {
            model: groupingOverlay.rows
            delegate: Item {
                required property var modelData
                // Finder reserves up to 40% of the second half to stagger the selected rows.
                readonly property real stagger: Math.min(modelData.selectionCount - 1, 4) / 10
                readonly property real start: stagger * modelData.order / modelData.selectionCount
                readonly property real progress: Math.max(0, Math.min(1,
                    (groupingOverlay.collapse - start) / (1 - stagger)))
                readonly property real slideX: modelData.x + groupingOverlay.slideDistance * groupingOverlay.slide
                x: slideX + (groupingOverlay.destination.x - slideX) * progress
                y: modelData.y + (groupingOverlay.destination.y - height / 2 - modelData.y) * progress
                height: modelData.height
                width: Math.max(0, root.nameWidth)
                scale: 1 - 0.9 * progress
                opacity: 1 - Math.max(0, 2 * progress - 1)
                transformOrigin: Item.Left
                FileImage {
                    id: groupingIcon
                    anchors.verticalCenter: parent.verticalCenter
                    width: FinderAppearance.metric("finder.list.iconSize")
                    height: width
                    path: modelData.path
                    directory: modelData.directory
                }
                Text {
                    anchors.left: groupingIcon.right
                    anchors.leftMargin: FinderAppearance.metric("finder.list.cellPadding")
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData.name
                    elide: Text.ElideMiddle
                    color: root.theme.text
                    font.pixelSize: FinderAppearance.metric("finder.type.list")
                }
            }
        }
        SequentialAnimation {
            id: groupRowsAnimation
            NumberAnimation {
                target: groupingOverlay
                property: "slide"
                from: 0
                to: 1
                duration: groupingOverlay.slideDuration
                easing.type: Easing.BezierSpline
                easing.bezierCurve: [0.42, 0, 0.58, 1, 1, 1]
            }
            NumberAnimation {
                target: groupingOverlay
                property: "collapse"
                from: 0
                to: 1
                duration: groupingOverlay.duration - groupingOverlay.slideDuration
            }
            onFinished: groupingOverlay.rows = []
        }
    }
    component TransferStopButton: FinderButton {
        id: transferStop
        required property string fileUrl
        readonly property var percent: root.nativeShell.transferProgress[root.nativeShell.transferKey(fileUrl)]
        visible: percent !== undefined
        iconName: "close"
        tooltip: qsTr("停止传输（%1%）").arg(percent ?? 0)
        onClicked: root.nativeShell.stopTransfer(fileUrl)
        TransferMeter {
            anchors.bottom: parent.bottom
            width: parent.width
            fraction: (transferStop.percent ?? 0) / 100
        }
    }
    component TransferMeter: Rectangle {
        id: meter
        required property real fraction
        property real displayedFraction: Math.max(0, Math.min(1, fraction))
        implicitHeight: FinderAppearance.metric("finder.transfer.trackHeight")
        radius: height / 2
        color: root.theme.separator
        clip: true
        Behavior on displayedFraction {
            id: progressTransition
            enabled: FinderAppearance.motion && meter.visible
            NumberAnimation {
                duration: FinderAppearance.metric("finder.transfer.animationMs")
                easing.type: Easing.BezierSpline
                easing.bezierCurve: meter.displayedFraction === 0
                    ? [0.42, 0, 1, 1, 1, 1]
                    : progressTransition.targetValue >= 1
                        ? [0, 0, 0.58, 1, 1, 1]
                        : [0.25, 0.1, 0.25, 1, 1, 1]
            }
        }
        Rectangle {
            width: meter.width * meter.displayedFraction
            height: parent.height
            radius: meter.radius
            color: FinderAppearance.palette["finder.accent"]
        }
    }
    component RowTransferProgress: FinderButton {
        id: rowTransfer
        required property string fileUrl
        readonly property var percent: root.nativeShell.transferProgress[root.nativeShell.transferKey(fileUrl)]
        visible: percent !== undefined
        capsule: false
        iconName: "close"
        iconSize: FinderAppearance.metric("finder.list.disclosureSize")
        implicitWidth: Math.max(0, Math.min(
            root.nameWidth - FinderAppearance.metric("finder.list.iconInset") - FinderAppearance.metric("finder.list.iconSize"),
            Math.max(height, Math.min(root.nameWidth / 3, FinderAppearance.metric("finder.grid.iconSize") + height))))
        implicitHeight: root.theme.rowHeight
        padding: 0
        tooltip: qsTr("停止传输（%1%）").arg(percent ?? 0)
        onClicked: root.nativeShell.stopTransfer(fileUrl)
        contentItem: Item {
            TransferMeter {
                anchors.left: parent.left
                width: Math.max(0, stopIcon.x - FinderAppearance.metric("finder.list.cellPadding"))
                anchors.verticalCenter: parent.verticalCenter
                fraction: (rowTransfer.percent ?? 0) / 100
            }
            LineIcon {
                id: stopIcon
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(parent.width, rowTransfer.iconSize)
                height: width
                name: rowTransfer.iconName
            }
        }
    }
    component TransferPlaceholders: Flow {
        id: placeholders
        Repeater {
            model: root.folderTransfers
            delegate: Item {
                required property var modelData
                width: placeholders.width / root.iconColumns
                height: FinderAppearance.metric("finder.grid.cellHeight")
                FileImage {
                    id: placeholderIcon
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: FinderAppearance.metric("finder.grid.iconTop")
                    width: FinderAppearance.metric("finder.grid.iconSize")
                    height: width
                    path: parent.modelData.iconUrl
                    directory: parent.modelData.directory
                    opacity: FinderAppearance.metric("finder.disabledOpacity")
                }
                Text {
                    x: FinderAppearance.metric("finder.grid.labelInset")
                    y: FinderAppearance.metric("finder.grid.labelTop")
                    width: parent.width - 2 * x
                    text: parent.modelData.name
                    color: root.theme.secondaryText
                    font.pixelSize: FinderAppearance.metric("finder.type.small")
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WrapAnywhere
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
                TransferStopButton {
                    objectName: "finderDestinationTransferStop"
                    anchors.right: placeholderIcon.right
                    anchors.bottom: placeholderIcon.bottom
                    fileUrl: parent.modelData.url
                }
            }
        }
    }

    component FileTile: Item {
            id: tile
            required property int fileIndex
            readonly property string fileName: root.fileModel ? String(root.itemValue(fileIndex, "fileName") || "") : ""
            readonly property string fileUrl: root.fileModel ? String(root.itemValue(fileIndex, "fileUrl") || "") : ""
            readonly property bool fileIsDir: root.fileModel ? !!root.itemValue(fileIndex, "fileIsDir") : false
            Rectangle { anchors.fill: parent; anchors.margins: FinderAppearance.metric("finder.grid.selectionInset"); radius: FinderAppearance.metric("finder.grid.selectionRadius"); color: root.isSelected(tile.fileIndex) ? FinderAppearance.palette["finder.gridSelection"] : tileMouse.containsMouse ? FinderAppearance.palette["finder.gridHover"] : "transparent" }
            FileImage { id: tileIcon; anchors.horizontalCenter: parent.horizontalCenter; y: FinderAppearance.metric("finder.grid.iconTop"); width: FinderAppearance.metric("finder.grid.iconSize"); height: FinderAppearance.metric("finder.grid.iconSize"); path: String(tile.fileUrl); directory: tile.fileIsDir }
            Text { x: FinderAppearance.metric("finder.grid.labelInset"); y: FinderAppearance.metric("finder.grid.labelTop"); width: parent.width - 2 * FinderAppearance.metric("finder.grid.labelInset"); height: FinderAppearance.metric("finder.grid.labelHeight"); text: tile.fileName; color: root.theme.text; font.pixelSize: FinderAppearance.metric("finder.type.small"); horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WrapAnywhere; maximumLineCount: 2; elide: Text.ElideRight }
            FinderDropTarget { anchors.fill: parent; nativeShell: root.nativeShell; folderPath: tile.fileIsDir ? String(tile.fileUrl) : "" }
            DragHandler { target: null; acceptedButtons: Qt.LeftButton; onActiveChanged: if (active) root.startFileDrag(tile.fileIndex) }
            MouseArea {
                id: tileMouse
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                hoverEnabled: true
                onClicked: function(mouse) { root.handleClick(tile.fileIndex, mouse); if (mouse.button === Qt.RightButton) root.showNativeMenu(tile, mouse.x, mouse.y, false) }
                onDoubleClicked: function(mouse) { if (mouse.button === Qt.LeftButton) { root.select(tile.fileIndex); root.openSelected() } }
            }
            TransferStopButton {
                objectName: "finderTileTransferStop"
                anchors.right: tileIcon.right
                anchors.bottom: tileIcon.bottom
                fileUrl: tile.fileUrl
            }
        }

    GridView {
        id: grid
        objectName: "fileGrid"
        anchors.fill: parent
        anchors.margins: FinderAppearance.metric("finder.grid.inset")
        visible: root.iconView && !root.grouped
        model: root.iconView && !root.grouped ? root.fileModel : null
        cellWidth: Math.floor(width / Math.max(1, Math.floor(width / FinderAppearance.metric("finder.grid.minimumCellWidth"))))
        cellHeight: FinderAppearance.metric("finder.grid.cellHeight")
        currentIndex: root.selectedIndex
        keyNavigationEnabled: false
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded; width: FinderAppearance.metric("finder.scrollbarWidth") }
        delegate: FileTile { required property int index; fileIndex: index; width: grid.cellWidth; height: grid.cellHeight }
        footer: TransferPlaceholders { width: grid.width }
        MouseArea {
            parent: grid.contentItem
            y: grid.contentHeight
            width: grid.width
            height: Math.max(0, grid.height + grid.contentY - y)
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onClicked: function(mouse) { root.dismissSelection(); root.forceActiveFocus(); if (mouse.button === Qt.RightButton) root.showNativeMenu(this, mouse.x, mouse.y, true) }
        }
    }
    ListView {
        id: groupedGrid
        objectName: "groupedFileGrid"
        anchors.fill: parent
        anchors.margins: FinderAppearance.metric("finder.grid.inset")
        visible: root.iconView && root.grouped
        model: root.groupedRows
        footer: TransferPlaceholders { width: groupedGrid.width }
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        keyNavigationEnabled: false
        ScrollBar.vertical: ScrollBar { width: FinderAppearance.metric("finder.scrollbarWidth") }
        delegate: Item {
            id: groupRow
            required property var modelData
            width: groupedGrid.width
            height: modelData.header !== undefined ? FinderAppearance.metric("finder.group.headerHeight") : grid.cellHeight
            Text {
                anchors.fill: parent
                anchors.leftMargin: FinderAppearance.metric("finder.group.iconHeaderInset")
                visible: groupRow.modelData.header !== undefined
                text: groupRow.modelData.header || ""
                verticalAlignment: Text.AlignVCenter
                font.pixelSize: FinderAppearance.metric("finder.type.body")
                font.weight: Font.DemiBold
                color: root.theme.secondaryText
            }
            Row {
                Repeater {
                    model: groupRow.modelData.indices || []
                    delegate: FileTile { required property var modelData; fileIndex: modelData; width: groupedGrid.width / root.iconColumns; height: grid.cellHeight }
                }
            }
        }
        MouseArea {
            parent: groupedGrid.contentItem
            y: groupedGrid.contentHeight
            width: groupedGrid.width
            height: Math.max(0, groupedGrid.height + groupedGrid.contentY - y)
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onClicked: function(mouse) { root.dismissSelection(); root.forceActiveFocus(); if (mouse.button === Qt.RightButton) root.showNativeMenu(this, mouse.x, mouse.y, true) }
        }
    }
    FileGalleryView {
        id: gallery
        anchors.fill: parent
        visible: root.viewMode === 3
        browser: root
    }
    FinderDropTarget {
        anchors.fill: parent
        z: -1
        nativeShell: root.nativeShell
        folderPath: root.recent || root.computer ? "" : root.currentFolder
        targetRadius: 0
    }
    Column {
        anchors.centerIn: parent
        spacing: FinderAppearance.metric("finder.emptyStateGap")
        visible: root.count === 0
        LineIcon { anchors.horizontalCenter: parent.horizontalCenter; width: FinderAppearance.metric("finder.emptyStateIconSize"); height: FinderAppearance.metric("finder.emptyStateIconSize"); name: "folder"; color: FinderAppearance.palette["finder.mutedText"] }
        Text { anchors.horizontalCenter: parent.horizontalCenter; text: root.fileModel && root.fileModel.searching ? (root.recent ? "正在载入…" : "正在搜索…") : root.sourceModel && root.sourceModel.status === FolderListModel.Loading ? "正在载入…" : root.searchActive ? "没有找到匹配的文件" : root.recent ? "没有最近使用的文件" : "此文件夹为空"; color: root.theme.secondaryText; font.pixelSize: FinderAppearance.metric("finder.type.body") }
    }
}
