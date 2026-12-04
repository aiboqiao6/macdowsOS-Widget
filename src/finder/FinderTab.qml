import QtQuick 6.5
import Qt.labs.folderlistmodel 6.5
import macdowsOS.Locations 1.0

Item {
    id: tab
    required property var nativeShell
    property FinderTheme theme: FinderTheme {}
    property bool retired: false
    onRetiredChanged: if (retired) {
        searchText = ""
        searchKind = -1
        searchComputer = false
        searchExpanded = false
        historyStack = []
        historyIndex = -1
        folderModel.sortField = FolderListModel.Name
        folderModel.sortReversed = false
        folderModel.showHidden = false
        filteredModel.recursiveSearch = true
        filteredModel.grouping = 0
        browser.reset()
    }
    property string initialPath: FileLocations.homeUrl()
    property var initialTransferState: null
    property string currentPath: FileLocations.homeUrl()
    readonly property string recentPath: FileLocations.recentUrl()
    readonly property bool recent: currentPath === recentPath && recentPath !== ""
    readonly property bool computer: currentPath === FileLocations.computerUrl()
    readonly property bool trash: currentPath === FileLocations.trashUrl()
    readonly property bool virtualLocation: recent || computer || trash
    readonly property alias trashBrowser: trashBrowser
    property string searchText: ""
    property int searchKind: -1
    property bool searchComputer: false
    readonly property bool searchActive: searchText.length > 0 || searchKind >= 0
    property bool searchExpanded: false
    property var historyStack: []
    property int historyIndex: -1
    readonly property alias browser: browser
    readonly property alias folderModel: folderModel
    readonly property alias filteredModel: filteredModel
    readonly property string label: FileLocations.labelForUrl(currentPath)
    signal renameRequested(string path, string name)
    signal folderWindowRequested(string path)
    signal fileClicked(string path)
    function focusBrowser() {
        if (trash) trashBrowser.forceActiveFocus()
        else browser.focusBrowser()
    }
    function transferState() {
        return {
            path: currentPath, selection: trash ? trashBrowser.selectedKeys : browser.selectedPaths(),
            history: historyStack.slice(), historyIndex: historyIndex,
            search: searchText, searchKind: searchKind, searchComputer: searchComputer, searchExpanded: searchExpanded,
            viewMode: browser.viewMode, iconView: browser.iconView,
            sortField: folderModel.sortField, sortReversed: folderModel.sortReversed,
            showHidden: folderModel.showHidden, grouping: filteredModel.grouping,
            recursiveSearch: filteredModel.recursiveSearch
        }
    }
    function restoreTabState(state) {
        if (state.history !== undefined) {
            historyStack = state.history
            historyIndex = state.historyIndex
            folderModel.sortField = state.sortField
            folderModel.sortReversed = state.sortReversed
            filteredModel.grouping = state.grouping
            browser.viewMode = state.viewMode
            browser.iconView = state.iconView
        }
        if (state.search !== undefined) {
            searchComputer = state.searchComputer === true
            searchKind = state.searchKind === undefined ? -1 : state.searchKind
            searchExpanded = state.searchExpanded === true
            filteredModel.recursiveSearch = state.recursiveSearch === true
            searchText = state.search
        }
        if (state.showHidden !== undefined)
            folderModel.showHidden = state.showHidden
        if (trash) trashBrowser.selectedKeys = state.selection || []
        else browser.restoreFileSelection(state.selection)
    }
    function setCurrent(path, remember) {
        searchText = ""
        searchKind = -1
        searchComputer = false
        var wasRecent = recent
        var wasComputer = computer
        currentPath = path
        if (remember !== false && !virtualLocation) FileLocations.rememberFolder(currentPath)
        if (computer && !wasComputer)
            browser.viewMode = 0
        if (wasRecent !== recent) {
            folderModel.sortField = recent ? FolderListModel.Unsorted : FolderListModel.Name
            folderModel.sortReversed = recent
            if (recent && browser.viewMode === 2)
                browser.viewMode = 1
        }
        browser.clearSelection()
        trashBrowser.selectedKeys = []
    }
    function navigateTo(path, push) {
        var target = FileLocations.normalizeFolder(path)
        if (!target) return false
        navigateToResolved(target, push)
        return true
    }
    function navigateToResolved(target, push) {
        if (push === undefined) push = true
        if (push && target !== historyStack[historyIndex]) {
            historyStack = historyStack.slice(0, historyIndex + 1).concat([target])
            historyIndex = historyStack.length - 1
        }
        setCurrent(target)
    }
    function goBack() { if (historyIndex > 0) { --historyIndex; setCurrent(historyStack[historyIndex]) } }
    function goForward() { if (historyIndex < historyStack.length - 1) { ++historyIndex; setCurrent(historyStack[historyIndex]) } }
    function goUp() { if (!recent) navigateTo(FileLocations.parentFolder(currentPath)) }
    FolderListModel {
        id: folderModel
        objectName: "folderModel"
        folder: tab.retired || tab.computer || tab.trash ? "file:///__macdows_closed_tab__" : tab.currentPath
        showDirs: true
        showFiles: true
        showDotAndDotDot: false
        showHidden: false
        nameFilters: ["*"]
        showDirsFirst: true
        sortField: FolderListModel.Name
        sortCaseSensitive: false
    }
    FileFilterModel { id: filteredModel; sourceModel: folderModel; searchText: tab.searchText; searchKind: tab.searchKind; searchComputer: tab.searchComputer; recent: !tab.retired && tab.recent; computer: !tab.retired && tab.computer }
    FileListView {
        id: browser
        objectName: "fileBrowser"
        anchors.fill: parent
        visible: !tab.trash
        enabled: visible
        nativeShell: tab.nativeShell
        fileModel: filteredModel
        sourceModel: folderModel
        currentFolder: tab.currentPath
        recent: tab.recent
        computer: tab.computer
        searchActive: tab.searchActive
        theme: tab.theme
        onFolderClicked: function(path) { tab.navigateTo(path) }
        onLocationChanged: function(path) {
            var target = FileLocations.normalizeFolder(path)
            if (!target) return
            if (target !== tab.historyStack[tab.historyIndex]) {
                tab.historyStack = tab.historyStack.slice(0, tab.historyIndex + 1).concat([target])
                tab.historyIndex = tab.historyStack.length - 1
            }
            tab.currentPath = target
            if (!tab.virtualLocation) FileLocations.rememberFolder(target)
        }
        onFolderWindowRequested: function(path) { tab.folderWindowRequested(path) }
        onRenameRequested: function(path, name) { tab.renameRequested(path, name) }
        onFileClicked: function(path) {
            // The folder model can report a Windows shortcut as a file.
            if (!tab.navigateTo(path)) tab.fileClicked(path)
        }
    }
    FinderTrashView {
        id: trashBrowser
        anchors.fill: parent
        visible: tab.trash && !tab.retired
        enabled: visible
        nativeShell: tab.nativeShell
        theme: tab.theme
    }
    Component.onCompleted: {
        if (initialTransferState) {
            const state = initialTransferState
            initialTransferState = null
            setCurrent(state.path, false)
            restoreTabState(state)
        } else {
            navigateTo(initialPath)
            if (computer) browser.viewMode = 0
        }
    }
}
