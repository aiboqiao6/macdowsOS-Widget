import QtQuick 6.5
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
    property bool computer: false
    readonly property bool columnsVisible: viewMode === 2 && !recent && !computer && !searchActive
    property FinderTheme theme: FinderTheme {}
    property int viewMode: 1
    property bool iconView: false
    onIconViewChanged: { if (iconView && viewMode !== 0) viewMode = 0; else if (!iconView && viewMode === 0) viewMode = 1 }
    property var previousController: items
    property var pendingSelection: []
    property var transferredSelection: []
    onViewModeChanged: {
        if (previousController) pendingSelection = previousController.selectedPaths()
        iconView = viewMode === 0
        Qt.callLater(function() {
            root.restorePendingSelection()
            if (root.visible && root.enabled) root.focusBrowser()
        })
    }
    onControllerChanged: { Qt.callLater(restorePendingSelection); queueTransferredSelection() }
    function restoreFileSelection(paths) {
        transferredSelection = Array.from(paths)
        if (transferredSelection.length) Qt.callLater(restoreTransferredSelection)
    }
    function selectionModelReady() {
        return controller && (computer || !controller.sourceModel || controller.sourceModel.status === FolderListModel.Ready)
    }
    function restoreTransferredSelection() {
        if (!transferredSelection.length || !selectionModelReady() || !controller.count) return
        if (controller.restoreSelection(transferredSelection) === transferredSelection.length)
            transferredSelection = []
    }
    function restorePendingSelection() {
        if (!controller) return
        if (pendingSelection.length && selectionModelReady()) {
            controller.restoreSelection(pendingSelection)
            pendingSelection = []
        }
        previousController = controller
    }
    function queueTransferredSelection() {
        if (transferredSelection.length) Qt.callLater(restoreTransferredSelection)
    }
    function reset() {
        transferredSelection = []
        pendingSelection = []
        items.clearSelection()
        columns.reset()
        previousController = items
        viewMode = 1
    }
    Connections {
        target: root.controller ? root.controller.sourceModel : null
        ignoreUnknownSignals: true
        function onStatusChanged() { root.restorePendingSelection(); root.queueTransferredSelection(); if (root.revealPath) revealTimer.restart() }
    }
    readonly property var controller: columnsVisible ? columns.activeBrowser : items
    readonly property int selectedCount: controller ? controller.selectedCount : 0
    readonly property int selectedIndex: controller ? controller.selectedIndex : -1
    readonly property var selectedIndexes: controller ? controller.selectedIndexes : []
    readonly property string selectedPath: controller ? controller.selectedPath : ""
    readonly property string selectedName: controller ? controller.selectedName : ""
    readonly property string selectedKind: controller ? controller.selectedKind : ""
    readonly property string selectedSize: controller ? controller.selectedSize : ""
    readonly property string selectedModified: controller ? controller.selectedModified : ""
    readonly property bool selectedIsDir: controller ? controller.selectedIsDir : false
    readonly property var selectedFolderPaths: controller ? controller.selectedPaths(true) : []
    readonly property int count: controller ? controller.count : 0
    signal folderClicked(string path)
    signal locationChanged(string path)
    signal folderWindowRequested(string path)
    signal renameRequested(string path, string name)
    signal fileClicked(string path)
    function focusBrowser() { if (controller) controller.forceActiveFocus() }
    function selectedPaths() { return controller ? controller.selectedPaths() : [] }
    property string revealFolder: ""
    property string revealPath: ""
    property var groupingRowsToReveal: []
    onRevealPathChanged: if (!revealPath) groupingRowsToReveal = []
    function captureGroupingRows() { return columnsVisible ? [] : items.captureGroupingRows() }
    function revealItem(folder, path, groupingRows) {
        groupingRowsToReveal = groupingRows || []
        transferredSelection = []
        pendingSelection = []
        revealFolder = folder
        revealPath = path
        if (columnsVisible) columns.focusFolder(folder)
        revealTimer.restart()
    }
    function refresh() {
        if (columnsVisible) columns.refresh()
        else if (fileModel && fileModel.refresh) fileModel.refresh()
    }
    function clearSelection() { transferredSelection = []; pendingSelection = []; revealPath = ""; if (controller) controller.clearSelection() }
    Timer { id: selectionTimer; interval: 0; onTriggered: root.restorePendingSelection() }
    Timer {
        id: revealTimer
        interval: 0
        onTriggered: {
            if (!root.revealPath || !root.controller || FileLocations.nativePath(root.controller.currentFolder).toLowerCase() !== FileLocations.nativePath(root.revealFolder).toLowerCase()) return
            var model = root.controller.fileModel
            if (!model || root.controller.sourceModel.status !== FolderListModel.Ready) return
            for (var i = 0; i < model.count; ++i) {
                if (FileLocations.nativePath(model.get(i, "fileUrl")).toLowerCase() !== FileLocations.nativePath(root.revealPath).toLowerCase()) continue
                root.controller.select(i)
                root.controller.positionCurrent()
                if (root.controller === items)
                    items.animateGroupingRows(root.groupingRowsToReveal)
                root.revealPath = ""
                return
            }
        }
    }
    Connections {
        target: root.controller ? root.controller.fileModel : null
        ignoreUnknownSignals: true
        function onGroupingChanged() { root.pendingSelection = root.selectedPaths(); selectionTimer.restart() }
        function onCountChanged() { root.restorePendingSelection(); root.queueTransferredSelection(); if (root.revealPath) revealTimer.restart() }
        function onStatusChanged() { if (root.revealPath) revealTimer.restart() }
        function onModelReset() { root.queueTransferredSelection(); if (root.revealPath) revealTimer.restart() }
        function onRowsInserted() { root.queueTransferredSelection() }
        function onLayoutChanged() { root.queueTransferredSelection() }
    }
    function select(index, modifiers) { if (controller) controller.select(index, modifiers) }
    function selectAll() { if (controller) controller.selectAll() }
    function openSelected() { if (controller) controller.openSelected() }
    function showContextMenu(opener) { if (controller) controller.showContextMenu(opener) }
    function fileIconSource(url) { return items.fileIconSource(url) }
    onActiveFocusChanged: if (activeFocus) focusBrowser()
    Rectangle {
        id: searchStatus
        anchors.top: parent.top
        width: parent.width
        height: root.searchActive || (root.recent && root.fileModel.searchMessage)
            ? FinderAppearance.metric("finder.search.statusHeight") : 0
        visible: height > 0
        color: root.theme.content
        Text {
            anchors.fill: parent
            anchors.leftMargin: FinderAppearance.metric("finder.list.inset")
            anchors.rightMargin: FinderAppearance.metric("finder.list.inset")
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            font.pixelSize: FinderAppearance.metric("finder.type.small")
            color: root.theme.secondaryText
            text: root.fileModel && root.fileModel.searching ? "正在搜索…" : root.fileModel && root.fileModel.searchMessage
                ? root.fileModel.searchMessage : root.count + " 个结果 · " + FileLocations.labelForUrl(root.currentFolder)
                    + (root.fileModel && root.fileModel.recursiveSearch && !root.recent ? "（包括子文件夹）" : "")
        }
    }
    FinderItemsView {
        id: items
        anchors.fill: parent
        anchors.topMargin: searchStatus.height
        visible: !root.columnsVisible
        recent: root.recent
        enabled: visible
        nativeShell: root.nativeShell
        fileModel: root.fileModel
        sourceModel: root.sourceModel
        currentFolder: root.currentFolder
        searchActive: root.searchActive
        theme: root.theme
        viewMode: root.viewMode === 2 ? 1 : root.viewMode
        onFolderClicked: function(path) { root.folderClicked(path) }
        onFolderWindowRequested: function(path) { root.folderWindowRequested(path) }
        onRenameRequested: function(path, name) { root.renameRequested(path, name) }
        onFileClicked: function(path) { root.fileClicked(path) }
        onSelectionEdited: root.transferredSelection = []
    }
    FinderColumnView {
        id: columns
        anchors.fill: parent
        visible: root.columnsVisible
        enabled: visible
        nativeShell: root.nativeShell
        currentFolder: root.currentFolder
        sortModel: root.sourceModel
        theme: root.theme
        onLocationChanged: function(path) { root.locationChanged(path) }
        onFolderClicked: function(path) { root.folderClicked(path) }
        onFolderWindowRequested: function(path) { root.folderWindowRequested(path) }
        onRenameRequested: function(path, name) { root.renameRequested(path, name) }
        onFileClicked: function(path) { root.fileClicked(path) }
        onSelectionEdited: root.transferredSelection = []
    }
}
