import QtQuick 6.5
import QtQuick.Window 6.5
import QtQuick.Controls 6.5
import QtQuick.Layouts 6.5
import QtQuick.Effects 6.5
import QtQml.Models 6.5
import Qt.labs.folderlistmodel 6.5
import macdowsOS.Locations 1.0

Window {
    id: window
    objectName: "finderWindow"
    width: FinderAppearance.metric("finder.windowWidth")
    height: FinderAppearance.metric("finder.windowHeight")
    minimumWidth: Math.min(workArea.width || width, FinderAppearance.metric("finder.minimumWidth"))
    minimumHeight: Math.min(workArea.height || height, FinderAppearance.metric("finder.minimumHeight"))
    property rect workArea
    title: FileLocations.labelForUrl(nav.currentPath)
    color: "transparent"
    flags: Qt.Window | Qt.FramelessWindowHint | Qt.WindowSystemMenuHint | Qt.WindowMinMaxButtonsHint
    property string initialPath: FileLocations.homeUrl()
    property var initialTransferredTab: null
    NativeShellBackend { id: shell }
    onClosing: {
        if (draggedTab) cancelTabDrag(false)
        WindowManager.releaseWindow(window)
    }
    onVisibilityChanged: {
        if (window.visibility !== Window.Hidden && window.visibility !== Window.Minimized) return
        if (draggedTab) cancelTabDrag(false)
        else dismissTabDragPreview(false)
        if (goToFolder.visible) goToFolder.reject()
    }
    onActiveChanged: if (active) WindowsIntegration.refresh()
    property int sidebarWidth: FinderAppearance.metric("finder.sidebarWidth")
    property bool previewRequested: false
    property bool searchExpanded: false
    onActiveTabChanged: {
        pendingRecentFolder = ""
        if (goToFolder.visible) goToFolder.reject()
        if (activeTab) searchExpanded = activeTab.searchExpanded
    }
    Connections {
        target: window.activeTab
        function onCurrentPathChanged() { window.pendingRecentFolder = "" }
        function onSearchExpandedChanged() { window.searchExpanded = window.activeTab.searchExpanded }
    }
    onSearchExpandedChanged: if (activeTab && activeTab.searchExpanded !== searchExpanded) activeTab.searchExpanded = searchExpanded
    property bool statusBarVisible: false
    property bool sidebarRequested: true
    property bool frostedSidebar: false
    property bool toolbarVisible: true
    readonly property bool sidebarShown: toolbarVisible && sidebarRequested
    readonly property bool canToggleToolbar: visibility !== Window.FullScreen
        && (!toolbarVisible || tabs.length < 2)
    property real sidebarProgress: sidebarShown ? 1 : 0
    Behavior on sidebarProgress {
        enabled: window.visible
        NumberAnimation {
            duration: 250
            easing.type: Easing.BezierSpline
            easing.bezierCurve: [0.42, 0, 0.58, 1, 1, 1]
        }
    }
    property bool locationBarVisible: false
    property int lastGrouping: 1
    readonly property real minimumBrowserWidth: FinderAppearance.metric("finder.columns.width")
    readonly property bool canShowPreview: !nav.trash && files.viewMode !== 3
        && content.width >= FinderAppearance.metric("finder.preview.minimumWidth") + minimumBrowserWidth
    readonly property bool previewVisible: previewRequested && canShowPreview
    readonly property string currentIcon: {
        if (nav.trash) return "trash"
        var entries = FileLocations.sidebarLocations()
        for (var i = 0; i < entries.length; ++i)
            if (entries[i].path === nav.currentPath) return entries[i].icon
        return "folder"
    }
    FinderTheme { id: shellTheme }
    readonly property int windowCornerRadius: shellTheme.cornerRadius
    // Keep the backdrop at full width until the content has covered it.
    readonly property int sidebarBackdropWidth: sidebarShown || sidebarProgress > 0 ? sidebarWidth : 0
    onSidebarBackdropWidthChanged: shell.attachWindow(window)

    property var tabs: [initialTab]
    onTabsChanged: {
        if (draggedTab && tabs.indexOf(draggedTab) < 0) cancelTabDrag(false)
        if (tabOverviewOpen && !canShowTabOverview) exitTabOverview()
    }
    property var activeTab: initialTab
    property int recentFolderRevision: 0
    property string pendingRecentFolder: ""
    readonly property var nav: activeTab
    readonly property var folderModel: activeTab.folderModel
    readonly property var filteredModel: activeTab.filteredModel
    readonly property var files: activeTab.browser
    property var backgroundActions: ({})
    property Item creationTab: null
    property var groupingRows: []
    function createFolder(selection, folder) {
        if (nav.virtualLocation && !folder) return
        if (shell.createFolder(folder || nav.currentPath, selection || [])) {
            creationTab = activeTab
            groupingRows = selection && selection.length ? files.captureGroupingRows() : []
        }
    }
    readonly property bool canGroupSelection: files.selectedCount > 0 && !nav.virtualLocation && !nav.searchActive
    function createSelectionCopies(asAliases) {
        if (!files.selectedCount || nav.computer) return
        var tab = activeTab
        var location = tab.currentPath
        var paths = files.selectedPaths()
        var copies = asAliases ? shell.createAliases(paths) : shell.duplicateItems(paths)
        if (copies.length && activeTab === tab && tab.currentPath === location)
            tab.browser.restoreFileSelection(copies)
    }
    property bool showTabBar: false
    property bool pathEditing: false
    readonly property bool tabsVisible: tabs.length > 1 || showTabBar
    readonly property bool canCreateTab: !serverDialog.visible && !renameDialog.visible && !goToFolder.visible
    readonly property var goDestinations: [
        { icon: "recent", label: "最近使用", key: "⇧⌘F", sequence: "Ctrl+Shift+F" },
        { icon: "document", label: "文稿", key: "⇧⌘O", sequence: "Ctrl+Shift+O" },
        { icon: "desktop", label: "桌面", key: "⇧⌘D", sequence: "Ctrl+Shift+D" },
        { icon: "download", label: "下载", key: "⌥⌘L", sequence: "Ctrl+Alt+L" },
        { icon: "home", label: "个人", key: "⇧⌘H", sequence: "Ctrl+Shift+H" },
        { icon: "computer", label: "电脑", key: "⇧⌘C", sequence: "Ctrl+Shift+C" },
        { icon: "people", label: "共享", key: "⇧⌘S", sequence: "Ctrl+Shift+S" }
    ]
    readonly property string parentFolderPath: nav.recent ? "" : FileLocations.parentFolder(nav.currentPath)
    readonly property bool canGoToParent: !!parentFolderPath && parentFolderPath !== nav.currentPath
    property var draggedTab: null
    readonly property int draggedTabIndex: draggedTab ? tabs.indexOf(draggedTab) : -1
    property FinderTabDragPreview tabDragPreview: null
    property FinderTabDragPreview returningTabPreview: null
    property int tabDropIndicator: -1
    property int tabSettleIndex: -1
    property real tabDragX: 0
    property real tabDragGrabOffset: 0
    readonly property int tabLayoutDuration: 150
    readonly property int tabReorderIndex: {
        if (tabSettleIndex >= 0) return tabSettleIndex
        if (draggedTabIndex < 0 || tabDropIndicator < 0) return -1
        return tabDropIndicator > draggedTabIndex ? tabDropIndicator - 1 : tabDropIndicator
    }
    property bool tabOverviewOpen: false
    readonly property bool canShowTabOverview: canCreateTab && tabs.length > 1
    function exitTabOverview() {
        tabOverviewOpen = false
        nav.focusBrowser()
    }
    function toggleTabOverview() {
        if (tabOverviewOpen) {
            exitTabOverview()
        } else if (canShowTabOverview) {
            if (draggedTab) cancelTabDrag(false)
            pathEditing = false
            tabOverviewOpen = true
        }
    }
    function activateTab(tab) {
        if (tabs.indexOf(tab) < 0) return
        tabOverviewOpen = false
        activeTab = tab
        pathEditing = false
        nav.focusBrowser()
    }
    function addTab(path) {
        var tab
        if (initialTab.retired) {
            tab = initialTab
            tab.historyStack = []
            tab.historyIndex = -1
            tab.navigateTo(path || FileLocations.homeUrl())
            tab.retired = false
        } else tab = tabComponent.createObject(browserStack, { initialPath: path || FileLocations.homeUrl() })
        if (!tab) return
        tabs = tabs.concat([tab])
        activateTab(tab)
        return tab
    }
    function openSmartFolder(path) {
        var saved = shell.readSmartFolder(path)
        if (saved.invalid) {
            FinderAppearance.showOperationError(window, "无法打开智能文件夹。请检查文件格式和搜索位置。")
            return true
        }
        if (!saved.scope) return false
        const computerScope = saved.scope === FileLocations.computerUrl()
        var tab = addTab(computerScope ? FileLocations.homeUrl() : saved.scope)
        if (!tab) return true
        tab.searchComputer = computerScope
        tab.searchText = saved.query
        tab.searchKind = saved.kind
        tab.filteredModel.recursiveSearch = saved.recursive
        toolbarVisible = true
        searchExpanded = true
        return true
    }
    function fileActivated(path) {
        if (!openSmartFolder(path)) Qt.openUrlExternally(path)
    }
    function initializeExplorerTabs(locations, selectedTab) {
        if (locations.length === 0 || selectedTab < 0 || selectedTab >= locations.length)
            return false
        for (var i = 0; i < locations.length; ++i) {
            var tab = i === 0 ? initialTab : addTab(locations[i].path)
            if (!tab) return false
            tab.restoreTabState(locations[i])
        }
        activateTab(tabs[selectedTab])
        return true
    }
    function tabTransferStates() {
        return tabs.map(function(tab) { return tab.transferState() })
    }
    function insertTransferredTabs(states, index) {
        var added = []
        for (var i = 0; i < states.length; ++i) {
            var tab = tabComponent.createObject(browserStack, { initialTransferState: states[i] })
            if (!tab) {
                for (var j = 0; j < added.length; ++j) added[j].destroy()
                return null
            }
            added.push(tab)
        }
        tabs = tabs.slice(0, index).concat(added, tabs.slice(index))
        return added
    }
    function appendTransferredTabs(states) {
        return insertTransferredTabs(states, tabs.length) !== null
    }
    function insertDraggedTab(state, index) {
        if (!canCreateTab || index < 0 || index > tabs.length) return false
        const added = insertTransferredTabs([state], index)
        if (!added) return false
        activateTab(added[0])
        requestActivate()
        return true
    }
    function tabDropIndexAt(point, fromAnotherWindow, scrollAtEdge) {
        if (!canCreateTab || pathEditing) return { index: -1, inStrip: false }
        const fallback = { index: fromAnotherWindow ? tabs.length : -1, inStrip: false }
        if (!tabsVisible) return fallback
        const local = pathBar.mapFromItem(null, point.x, point.y)
        if (local.x < 0 || local.x >= pathBar.width || local.y < 0 || local.y >= pathBar.height)
            return fallback
        const stripX = Math.min(local.x, tabStrip.width)
        if (scrollAtEdge && local.x < tabStrip.width && tabStrip.maximumOffset > 0) {
            const edgeWidth = Math.min(24, tabStrip.width / 2)
            if (stripX < edgeWidth)
                tabStrip.contentX = Math.max(0, tabStrip.contentX - 10)
            else if (stripX >= tabStrip.width - edgeWidth)
                tabStrip.contentX = Math.min(tabStrip.maximumOffset, tabStrip.contentX + 10)
        }
        const pointerX = stripX + tabStrip.contentX
        const position = fromAnotherWindow ? pointerX : pointerX + tabStrip.tabWidth / 2 - tabDragGrabOffset
        return { index: Math.max(0, Math.min(tabs.length, Math.round(position / tabStrip.tabWidth))),
                 inStrip: true }
    }
    function outsideTabDragBoundary(point) {
        const local = pathBar.mapFromItem(null, point.x, point.y)
        const margin = 80
        return local.x < -margin || local.x > pathBar.width + margin
            || local.y < -margin || local.y > pathBar.height + margin
    }
    function updateTabDrag(scrollAtEdge) {
        const drop = WindowManager.updateTabDrag(window, scrollAtEdge)
        if (!drop.tracking || !canCreateTab) {
            dismissTabDragPreview(false)
            return drop
        }
        const scenePoint = drop.sourcePosition
        tabDragX = pathBar.mapFromItem(null, scenePoint.x, scenePoint.y).x
        const acrossWindows = drop.index >= 0 && drop.window !== window
        const detached = tabs.length > 1 && (!drop.window || drop.window === window)
            && outsideTabDragBoundary(scenePoint)
        if (acrossWindows || detached) {
            if (!tabDragPreview)
                tabDragPreview = tabDragPreviewComponent.createObject(window, { tab: draggedTab })
            if (tabDragPreview) {
                tabDragPreview.anchorPoint = drop.position
                tabDragPreview.miniature = !drop.inStrip
                tabDragPreview.visible = true
            }
        } else {
            dismissTabDragPreview(false)
        }
        return drop
    }
    function dismissTabDragPreview(animateReturn) {
        if (returningTabPreview) {
            returningTabPreview.destroy()
            returningTabPreview = null
        }
        const preview = tabDragPreview
        tabDragPreview = null
        if (!preview) return
        if (animateReturn && visible && draggedTabIndex >= 0 && tabStrip.width > 0) {
            const center = (draggedTabIndex + 0.5) * tabStrip.tabWidth - tabStrip.contentX
            returningTabPreview = preview
            preview.returnTo(tabStrip.mapToGlobal(Math.max(0, Math.min(tabStrip.width, center)), tabStrip.height / 2))
        } else {
            preview.hide()
            preview.destroy()
        }
    }
    function cancelTabDrag(animateReturn) {
        dismissTabDragPreview(animateReturn)
        tabSettleTimer.stop()
        draggedTab = null
        tabSettleIndex = -1
        WindowManager.clearTabDropIndicator(window)
    }
    function commitTabReorder() {
        const tab = draggedTab
        const from = draggedTabIndex
        const to = tabSettleIndex
        cancelTabDrag(false)
        if (!visible || !canCreateTab || from < 0 || to < 0 || to >= tabs.length) return
        if (to !== from) {
            const scrollOffset = tabStrip.contentX
            const order = tabs.slice()
            order.splice(from, 1)
            order.splice(to, 0, tab)
            tabs = order
            tabStrip.contentX = Math.max(0, Math.min(tabStrip.maximumOffset, scrollOffset))
        }
        activateTab(tab)
    }
    function finishTabDrag(canDetach, offset) {
        const tab = draggedTab
        if (!tab) return
        const drop = updateTabDrag(false)
        if (!drop.tracking || !canCreateTab) {
            cancelTabDrag(true)
            return
        }
        if (drop.index >= 0 && drop.window === window && draggedTabIndex >= 0) {
            tabSettleIndex = tabReorderIndex
            WindowManager.clearTabDropIndicator(window)
            tabSettleTimer.start()
            return
        }

        const transfer = drop.index >= 0 && drop.window
        const detach = canDetach && tabs.length > 1 && !transfer && (!drop.window || drop.window === window)
        if (!transfer && !detach) {
            cancelTabDrag(true)
            return
        }
        cancelTabDrag(false)
        Qt.callLater(function() {
            if (!window.visible || !canCreateTab || tabs.indexOf(tab) < 0) return
            if (transfer && drop.window) {
                if (drop.window.insertDraggedTab(tab.transferState(), drop.index))
                    closeTab(tab)
            } else if (detach && tabs.length > 1) {
                if (WindowManager.detachDraggedTab(window, tab.transferState(), drop.position, offset))
                    closeTab(tab)
            }
        })
    }
    function closeTab(tab) {
        var index = tabs.indexOf(tab)
        if (index < 0) return
        if (tabs.length === 1) { window.close(); return }
        var next = tabs.slice()
        next.splice(index, 1)
        tabs = next
        if (activeTab === tab) activateTab(next[Math.min(index, next.length - 1)])
        if (tab === initialTab) tab.retired = true
        else tab.destroy()
    }
    function cycleTab(delta) {
        activateTab(tabs[(tabs.indexOf(activeTab) + delta + tabs.length) % tabs.length])
    }
    function focusedTextEditor() {
        var editor = window.activeFocusItem
        return editor && typeof editor.paste === "function" && typeof editor.selectAll === "function" ? editor : null
    }
    readonly property var sidebarFavoriteCandidates: {
        if (nav.trash || files.selectedCount < 1 || files.selectedCount > 10)
            return []
        const favoriteCount = FileLocations.favoriteCount
        const folders = files.selectedFolderPaths
        return favoriteCount === 0 ? folders
            : folders.filter(function(path) { return FileLocations.favoriteIndex(path) < 0 })
    }
    function finderMenuEntries(name) {
        return buildFinderMenuEntries(name, false)
    }
    function finderTrackedMenu(name) {
        let path = ""
        if (name === "file" && files.selectedCount === 1 && !files.selectedIsDir)
            path = files.selectedPath
        else if (name === "edit" && !focusedTextEditor() && !nav.virtualLocation && shell.canReadBackgroundMenu())
            path = nav.currentPath
        return { entries: buildFinderMenuEntries(name, true), nativeDetailsPath: path }
    }
    function buildFinderMenuEntries(name, deferNative) {
        function action(text, command, shortcut, enabled, checked) {
            return { text: text + (shortcut ? "\t" + shortcut : ""), command: command,
                enabled: enabled === undefined || enabled, checkable: checked !== undefined, checked: !!checked }
        }
        function submenu(text, items, enabled) {
            return { text: text, children: items, enabled: enabled === undefined || enabled }
        }
        var separator = { separator: true }
        var selected = files.selectedCount
        var editableFolder = !nav.virtualLocation
        if (name === "app") return [
            action("关于访达", "shell:settings:About"), separator,
            action("设置…", "finderSettings", "⌘,"), separator,
            action("清倒废纸篓…", "emptyTrash", "⇧⌘⌫", FinderAppearance.canEmptyTrash()), separator,
            action("隐藏访达", "shell:hideApp", "⌘H"), action("隐藏其他", "shell:hideOthers", "⌥⌘H"),
            action("全部显示", "shell:showAll")]
        if (name === "file") {
            var canOpenWith = selected === 1 && !files.selectedIsDir
            var handlers = canOpenWith && !deferNative ? shell.openWithApplications(files.selectedPath) : []
            var openWith = handlers.map(function(handler) { return action(handler.name, "openWith:" + handler.id) })
            if (openWith.length) openWith.push(separator)
            openWith.push(action("其他…", "openWith:"))
            return [
            action("新建访达窗口", "newWindow", "⌘N"), action("新建文件夹", "newFolder", "⇧⌘N", editableFolder),
            action("用所选项目新建文件夹", "groupSelection", "⌃⌘N", canGroupSelection),
            action("新建智能文件夹", "newSmartFolder"),
            action("新建标签页", "newTab", "⌘T", canCreateTab), action("打开", "open", "⌘O", selected > 0),
            action(!toolbarVisible ? "在此窗口中打开"
                   : FinderAppearance.preferFolderTabs() ? "在新标签页中打开" : "在新窗口中打开",
                   "openAlternate", "⌃⌘O", files.selectedFolderPaths.length > 0),
            action("在新窗口中打开并关闭旧窗口", "openReplacingWindow", "⌥⌘O", selected === 1 && files.selectedIsDir),
            submenu("打开方式", openWith, canOpenWith),
            action(tabs.length > 1 ? "关闭标签页" : "关闭窗口", "closeTab", "⌘W"),
            action("全部关闭", "closeAll", "⌥⌘W"), separator,
            action("显示简介", "info", "⌘I", selected === 1),
            action("重新命名", "rename", "", selected === 1),
            action("复制", "duplicate", "⌘D", selected > 0 && !nav.computer),
            action("制作替身", "makeAlias", "⌃⌘A", selected > 0 && !nav.computer),
            action("快速查看", "quickLook", "⌘Y", canQuickLook), separator,
            action("在上层文件夹中显示", "reveal", "⌘R", selected === 1),
            action("添加到边栏", "favorite", "⌃⌘T", sidebarFavoriteCandidates.length > 0), separator,
            nav.trash ? action("放回原处", "putBack", "⌘⌫", nav.trashBrowser.selectedKeys.length > 0)
                      : action("移到废纸篓", "trash", "⌘⌫", selected > 0) ]
        }
        if (name === "edit") {
            var editor = focusedTextEditor()
            var commands = editor ? {} : deferNative ? { paste: shell.canPasteFiles() }
                                                    : shell.backgroundCommands(nav.currentPath)
            var hasText = editor && editor.selectedText.length > 0
            return [action((editor ? "撤销" : commands.undo || "撤销"), "undo", "⌘Z", editor ? editor.canUndo : !!commands.undo),
                action((editor ? "重做" : commands.redo || "重做"), "redo", "⇧⌘Z", editor ? editor.canRedo : !!commands.redo), separator,
                action("剪切", "cut", "⌘X", editor ? !editor.readOnly && hasText : false),
                action("拷贝", "copy", "⌘C", editor ? hasText : selected > 0),
                action(selected === 1 ? "将“" + files.selectedName + "”拷贝为路径名称" : "拷贝为路径名称",
                    "copyPath", "⌥⌘C", !editor && selected > 0),
                action("粘贴", "paste", "⌘V", editor ? editor.canPaste : editableFolder && !!commands.paste),
                action("将项目移到这里", "moveHere", "⌥⌘V", !editor && editableFolder && !!commands.paste),
                action("全选", "all", "⌘A", editor ? editor.length > 0 : files.count > 0),
                action("取消全选", "clearSelection", "⌥⌘A", editor ? hasText : selected > 0),
                separator, action("搜索", "search", "⌘F")]
        }
        if (name === "view") {
            var grouping = [
                action("种类", "group:1", "", true, filteredModel.grouping === 1),
                action("修改日期", "group:2", "", true, filteredModel.grouping === 2)]
            var sorting = [
                action("名称", "sort:" + FolderListModel.Name, "", true, folderModel.sortField === FolderListModel.Name),
                action("种类", "sort:" + FolderListModel.Type, "", true, folderModel.sortField === FolderListModel.Type),
                action("上次打开日期", "sort:" + FolderListModel.Unsorted, "", nav.recent, folderModel.sortField === FolderListModel.Unsorted),
                action("修改日期", "sort:" + FolderListModel.Time, "", true, folderModel.sortField === FolderListModel.Time),
                action("大小", "sort:" + FolderListModel.Size, "", true, folderModel.sortField === FolderListModel.Size)]
            return [action("图标视图", "view:0", "⌘1", true, files.viewMode === 0),
                action("列表视图", "view:1", "⌘2", true, files.viewMode === 1),
                action("分栏视图", "view:2", "⌘3", editableFolder, files.viewMode === 2),
                action("画廊视图", "view:3", "⌘4", true, files.viewMode === 3), separator,
                action("使用群组", "toggleGrouping", "⌃⌘0", files.viewMode < 2, filteredModel.grouping !== 0),
                submenu("整理方式", grouping, files.viewMode < 2 && filteredModel.grouping !== 0),
                submenu("排序方式", sorting), separator,
                action(tabsVisible ? "隐藏标签页栏" : "显示标签页栏", "tabBar", "⇧⌘T", tabs.length === 1),
                action(tabOverviewOpen ? "退出标签页总览" : "显示所有标签页",
                    "tabOverview", "⇧⌘\\", tabOverviewOpen || canShowTabOverview), separator,
                action(sidebarShown ? "隐藏边栏" : "显示边栏", "sidebar", "⌃⌘S", toolbarVisible),
                action(previewVisible ? "隐藏预览" : "显示预览", "preview", "⇧⌘P", canShowPreview), separator,
                action(toolbarVisible ? "隐藏工具栏" : "显示工具栏", "toolbar", "⌥⌘T", canToggleToolbar),
                action(locationBarVisible ? "隐藏路径栏" : "显示路径栏", "locationBar", "⌥⌘P"),
                action(statusBarVisible ? "隐藏状态栏" : "显示状态栏", "status", "⌘/"), separator,
                action(visibility === Window.FullScreen ? "退出全屏幕" : "进入全屏幕", "fullscreen", "⌃⌘F")]
        }
        if (name === "go") {
            var entries = [action("返回", "back", "⌘[", nav.historyIndex > 0),
                action("前进", "forward", "⌘]", nav.historyIndex + 1 < nav.historyStack.length),
                action("上层文件夹", "up", "⌘↑", canGoToParent),
                action("新窗口中的上层文件夹", "parentInWindow", "⌃⌘↑", canGoToParent), separator]
            for (var i = 0; i < goDestinations.length; ++i) {
                var destination = goDestinations[i]
                if (FileLocations.navigationLocation(destination.icon))
                    entries.push(action(destination.label, "go:" + destination.icon, destination.key, canCreateTab))
            }
            var recentFolders = FileLocations.recentFolders()
            var recentEntries = recentFolders.map(function(path) {
                return action(FileLocations.recentFolderLabel(path), "recentFolder:" + path)
            })
            if (recentEntries.length) recentEntries.push(separator, action("清除菜单", "clearRecentFolders"))
            entries.push(separator, submenu("最近使用的文件夹", recentEntries, recentEntries.length > 0))
            entries.push(separator, action("前往文件夹…", "path", "⇧⌘G", canCreateTab),
                         action("连接服务器…", "connectServer", "⌘K", canCreateTab))
            return entries
        }
        if (name === "window") {
            var windows = [action("最小化", "minimize", "⌘M"), action("全部最小化", "minimizeAll", "⌥⌘M"),
                action("缩放", "zoom"), action("全部缩放", "zoomAll"),
                action("填充", "shell:window:maximize"), action("居中", "shell:window:center"), separator,
                submenu("移动与调整大小", [
                    action("二等分", "", "", false),
                    action("左侧", "shell:window:left"), action("右侧", "shell:window:right"),
                    action("顶部", "shell:window:top"), action("底部", "shell:window:bottom"),
                    separator, action("四等分", "", "", false),
                    action("左上", "shell:window:topLeft"), action("右上", "shell:window:topRight"),
                    action("左下", "shell:window:bottomLeft"), action("右下", "shell:window:bottomRight"),
                    separator, action("恢复上一个大小", "shell:window:restore")]),
                separator, action("前置全部窗口", "bringAll"), separator,
                action("显示上一个标签页", "previousTab", "⌃⇧⇥", tabs.length > 1),
                action("显示下一个标签页", "nextTab", "⌃⇥", tabs.length > 1),
                action("将标签页移到新窗口", "detachTab", "", canCreateTab && tabs.length > 1),
                action("合并所有窗口", "mergeWindows", "", WindowManager.canMergeFinderWindows(window)),
                separator, action("显示进度窗口", "showTransferWindow", "", shell.hasTransferWindow())]
            var owned = WindowManager.windowMenuEntries(window)
            if (owned.length) windows.push(separator)
            return windows.concat(owned)
        }
        if (name === "help") return [action("访达使用手册", "shell:help")]
        return []
    }
    function acceptRecentFolder(revision, target) {
        if (revision !== recentFolderRevision) return
        var requestedPath = pendingRecentFolder
        pendingRecentFolder = ""
        if (!window.visible || !requestedPath) return
        if (target) nav.navigateToResolved(target)
        else FinderAppearance.showOperationError(window, "无法打开文件夹“" + FileLocations.recentFolderLabel(requestedPath) + "”。")
    }
    function performFinderCommand(command) {
        if (!window.visible) return
        if (command === "emptyTrash" || command === "emptyTrashSilently") {
            FinderAppearance.emptyTrash(window, command === "emptyTrashSilently")
            return
        }
        if (command === "finderSettings") { FinderAppearance.openSettings(); return }
        if (command === "clearRecentFolders") { FileLocations.clearRecentFolders(); return }
        if (command === "putBack" && nav.trash) { nav.trashBrowser.restoreSelection(); return }
        if (command.indexOf("openWith:") === 0) {
            if (files.selectedCount === 1 && !files.selectedIsDir)
                shell.openWithApplication(files.selectedPath, command.slice("openWith:".length))
            return
        }
        if (command.indexOf("window:") === 0) { WindowManager.activateWindow(command.slice(7)); return }
        if (command === "clearSelection") {
            var focused = focusedTextEditor()
            if (focused) focused.deselect()
            else files.clearSelection()
            return
        }
        if (command.indexOf("sort:") === 0) {
            var field = Number(command.slice(5))
            folderModel.sortField = field
            folderModel.sortReversed = field === FolderListModel.Time || field === FolderListModel.Size
                || (field === FolderListModel.Unsorted && nav.recent)
            return
        }
        if (command === "bringAll") { WindowManager.bringAllToFront(); return }
        if (command === "detachTab") {
            var original = activeTab
            if (canCreateTab && tabs.length > 1 && WindowManager.openTransferredTab(window, original.transferState()))
                closeTab(original)
            return
        }
        if (command === "mergeWindows") { WindowManager.mergeFinderWindows(window); return }
        var editor = focusedTextEditor()
        if (command === "undo" || command === "redo" || command === "cut" || command === "copy" || command === "paste" || command === "all") {
            if (editor) {
                if (command === "all") editor.selectAll()
                else editor[command]()
                return
            }
            if (command === "all") {
                if (nav.trash) nav.trashBrowser.selectAll()
                else files.selectAll()
                nav.focusBrowser()
            }
            else if (command === "cut" || command === "copy") { if (files.selectedCount) shell.queueFileCommand(command, files.selectedPaths()) }
            else if (command !== "paste" || !nav.virtualLocation) shell.queueFileCommand(command, [nav.currentPath], true)
            return
        }
        if (command.indexOf("view:") === 0) { var mode = Number(command.slice(5)); if (mode >= 0 && mode <= 3 && (mode !== 2 || !nav.virtualLocation)) files.viewMode = mode; return }
        if (command.indexOf("group:") === 0) { var group = Number(command.slice(6)); if (files.viewMode < 2 && group >= 0 && group <= 2) filteredModel.grouping = group; return }
        if (command.indexOf("recentFolder:") === 0) {
            var recentPath = command.slice("recentFolder:".length)
            pendingRecentFolder = recentPath
            FinderAppearance.resolveRecentFolder(recentPath, window, ++recentFolderRevision)
            return
        }
        if (command.indexOf("go:") === 0) {
            var destinationPath = FileLocations.navigationLocation(command.slice(3))
            if (canCreateTab && destinationPath) nav.navigateTo(destinationPath)
            return
        }
        if (command.indexOf("tab:") === 0) { var index = Number(command.slice(4)); if (index >= 0 && index < tabs.length) activateTab(tabs[index]); return }
        switch (command) {
        case "closeAll": case "minimizeAll": case "zoomAll":
            WindowManager.applyToFinderWindows(command)
            break
        case "openReplacingWindow":
            if (files.selectedCount === 1 && files.selectedIsDir && WindowManager.openWindow(files.selectedPath))
                window.close()
            break
        case "parentInWindow":
            if (canCreateTab && canGoToParent)
                WindowManager.openWindow(parentFolderPath)
            break
        case "copyPath":
            if (!editor && files.selectedCount)
                FileLocations.copyPathsToClipboard(files.selectedPaths())
            break
        case "moveHere":
            if (!editor && !nav.virtualLocation)
                shell.queueFileCommand("movehere", [nav.currentPath], true)
            break
        case "newWindow": WindowManager.openWindow(); break
        case "newFolder": createFolder(); break
        case "newSmartFolder":
            if (addTab(nav.virtualLocation ? FileLocations.homeUrl() : nav.currentPath))
                performFinderCommand("search")
            break
        case "groupSelection": if (canGroupSelection) createFolder(files.selectedPaths()); break
        case "duplicate": createSelectionCopies(false); break
        case "makeAlias": createSelectionCopies(true); break
        case "newTab": if (canCreateTab) addTab(FileLocations.defaultWindowUrl()); break
        case "closeTab": closeTab(activeTab); break
        case "open": files.openSelected(); break
        case "quickLook": showQuickLook(); break
        case "info": if (files.selectedCount === 1) fileInfo.showFile(files.selectedPath); break
        case "rename": if (files.selectedCount === 1) renameDialog.beginRename(files.selectedPath, files.selectedName); break
        case "trash": if (files.selectedCount) shell.queueFileCommand("delete", files.selectedPaths()); break
        case "preview": if (canShowPreview) previewRequested = !previewRequested; break
        case "openAlternate": {
            var folders = files.selectedFolderPaths.slice()
            var openHere = !toolbarVisible
            var useTabs = toolbarVisible && FinderAppearance.preferFolderTabs()
            for (var i = 0; i < folders.length; ++i) {
                if (openHere) {
                    if (nav.navigateTo(folders[i])) openHere = false
                } else if (useTabs) {
                    addTab(folders[i])
                } else {
                    WindowManager.openWindow(folders[i])
                }
            }
            break
        }
        case "reveal": if (files.selectedCount === 1) revealInEnclosingFolder(files.selectedPath); break
        case "favorite":
            if (sidebarFavoriteCandidates.length > 0)
                FileLocations.addFavorites(sidebarFavoriteCandidates)
            break
        case "search": window.toolbarVisible = true; window.searchExpanded = true; searchInput.forceActiveFocus(); break
        case "toggleGrouping":
            if (files.viewMode < 2) {
                if (filteredModel.grouping) { lastGrouping = filteredModel.grouping; filteredModel.grouping = 0 }
                else filteredModel.grouping = lastGrouping
            }
            break
        case "sidebar": if (toolbarVisible) sidebarRequested = !sidebarRequested; break
        case "toolbar": if (canToggleToolbar) toolbarVisible = !toolbarVisible; break
        case "locationBar": locationBarVisible = !locationBarVisible; break
        case "fullscreen": if (visibility === Window.FullScreen) showNormal(); else showFullScreen(); break
        case "status": statusBarVisible = !statusBarVisible; break
        case "tabBar": if (tabs.length === 1) showTabBar = !showTabBar; break
        case "tabOverview": toggleTabOverview(); break
        case "hidden": folderModel.showHidden = !folderModel.showHidden; break
        case "back": nav.goBack(); break
        case "forward": nav.goForward(); break
        case "up": nav.goUp(); break
        case "nextTab": cycleTab(1); break
        case "previousTab": cycleTab(-1); break
        case "connectServer": if (canCreateTab) serverDialog.open(); break
        case "path": if (canCreateTab) goToFolder.begin(activeTab); break
        case "showTransferWindow": shell.showTransferWindow(); break
        case "minimize": showMinimized(); break
        case "zoom": if (visibility === Window.Maximized) showNormal(); else showMaximized(); break
        }
    }
    Component {
        id: tabComponent
        FinderTab {
            anchors.fill: parent
            nativeShell: shell
            theme: shellTheme
            visible: window.activeTab === this
            enabled: visible
            onRenameRequested: function(path, name) { renameDialog.beginRename(path, name) }
            onFolderWindowRequested: function(path) { WindowManager.openWindow(path) }
            onFileClicked: function(path) { window.fileActivated(path) }
        }
    }
    Connections {
        target: window.activeTab
        function onCurrentPathChanged() { pathInput.text = FileLocations.nativePath(nav.currentPath); pathInput.pathValid = true }
    }

    Shortcut { sequence: "Ctrl+,"; autoRepeat: false; onActivated: window.performFinderCommand("finderSettings") }
    Shortcut { sequences: ["Alt+Left", "Ctrl+["]; onActivated: nav.goBack() }
    Shortcut { sequence: "Ctrl+O"; enabled: files.selectedCount > 0 && !window.focusedTextEditor(); onActivated: files.openSelected() }
    Shortcut { sequence: "Ctrl+Alt+A"; onActivated: window.performFinderCommand("clearSelection") }
    Shortcut { sequences: ["Ctrl+Meta+0", "Ctrl+Alt+0"]; enabled: files.viewMode < 2; autoRepeat: false; onActivated: window.performFinderCommand("toggleGrouping") }
    Shortcut {
        sequences: ["Ctrl+Meta+S", "Ctrl+Alt+S"]
        enabled: window.toolbarVisible
        autoRepeat: false
        onActivated: window.performFinderCommand("sidebar")
    }
    Shortcut { sequences: ["Ctrl+Meta+F", "F11"]; autoRepeat: false; onActivated: window.performFinderCommand("fullscreen") }
    Shortcut { sequences: ["Alt+Right", "Ctrl+]"]; onActivated: nav.goForward() }
    Shortcut {
        sequences: ["Alt+Up", "Ctrl+Up"]
        enabled: window.canCreateTab && window.canGoToParent
        onActivated: window.performFinderCommand("up")
    }
    Shortcut { sequence: "Ctrl+I"; onActivated: window.performFinderCommand("info") }
    Shortcut { sequence: "Ctrl+Shift+N"; onActivated: window.createFolder() }
    Shortcut { sequence: "Ctrl+Shift+Backspace"; enabled: !window.focusedTextEditor(); onActivated: window.performFinderCommand("emptyTrash") }
    Shortcut {
        sequence: "Ctrl+Alt+Shift+Backspace"
        enabled: !window.focusedTextEditor()
        autoRepeat: false
        onActivated: window.performFinderCommand("emptyTrashSilently")
    }
    Shortcut { sequence: "Ctrl+N"; onActivated: window.performFinderCommand("newWindow") }
    Shortcut { sequence: "Ctrl+D"; enabled: !window.focusedTextEditor(); onActivated: window.performFinderCommand("duplicate") }
    Shortcut { sequence: "Ctrl+Meta+A"; enabled: files.selectedCount > 0 && !nav.computer && !window.focusedTextEditor(); onActivated: window.performFinderCommand("makeAlias") }
    Shortcut { sequence: "Ctrl+Meta+N"; autoRepeat: false; enabled: window.canGroupSelection && !window.focusedTextEditor(); onActivated: window.performFinderCommand("groupSelection") }
    Component {
        id: tabDragPreviewComponent
        FinderTabDragPreview {
            transientParent: window
            nativeShell: shell
            theme: shellTheme
            sourceSize: Qt.size(window.width, window.height)
            sourceSidebarWidth: sidebarPanel.width
            labelSize: Qt.size(tabStrip.tabWidth, tabStrip.height)
            layoutWidth: tabStrip.width
        }
    }
    Timer {
        interval: 50
        repeat: true
        running: window.visible && window.draggedTabIndex >= 0 && window.tabSettleIndex < 0
        onTriggered: window.updateTabDrag(true)
    }
    Timer { id: tabSettleTimer; interval: window.tabLayoutDuration; onTriggered: window.commitTabReorder() }
    Shortcut { sequence: "Escape"; enabled: window.draggedTab !== null; onActivated: window.cancelTabDrag(true) }
    Shortcut { sequence: "Ctrl+W"; onActivated: window.closeTab(window.activeTab) }
    Shortcut { sequence: "Ctrl+T"; enabled: window.canCreateTab; onActivated: window.performFinderCommand("newTab") }
    Shortcut {
        sequence: "Ctrl+Meta+T"
        enabled: window.sidebarFavoriteCandidates.length > 0 && !window.focusedTextEditor()
        autoRepeat: false
        onActivated: window.performFinderCommand("favorite")
    }
    Shortcut { sequence: "Ctrl+Tab"; onActivated: window.cycleTab(1) }
    Shortcut { sequence: "Ctrl+Shift+Tab"; onActivated: window.cycleTab(-1) }
    Shortcut { sequence: "Ctrl+Shift+W"; onActivated: window.close() }
    Shortcut { sequence: "Ctrl+Alt+W"; onActivated: window.performFinderCommand("closeAll") }
    Shortcut {
        sequence: "Ctrl+Meta+O"
        enabled: files.selectedFolderPaths.length > 0 && !window.focusedTextEditor()
        onActivated: window.performFinderCommand("openAlternate")
    }
    Shortcut { sequence: "Ctrl+Alt+O"; onActivated: window.performFinderCommand("openReplacingWindow") }
    Shortcut { sequence: "Ctrl+Alt+V"; enabled: !window.focusedTextEditor(); onActivated: window.performFinderCommand("moveHere") }
    Shortcut { sequence: "Ctrl+Alt+M"; onActivated: window.performFinderCommand("minimizeAll") }
    Shortcut { sequence: "Ctrl+L"; enabled: window.canCreateTab; onActivated: { window.pathEditing = true; pathInput.forceActiveFocus(); pathInput.selectAll() } }
    Shortcut { sequence: "Ctrl+F"; onActivated: window.performFinderCommand("search") }
    Shortcut { sequence: "Ctrl+Shift+G"; enabled: window.canCreateTab; autoRepeat: false; onActivated: window.performFinderCommand("path") }
    Shortcut { sequence: "Ctrl+K"; enabled: window.canCreateTab && !window.focusedTextEditor(); onActivated: window.performFinderCommand("connectServer") }
    Shortcut {
        sequence: "Ctrl+Shift+\\"
        enabled: window.tabOverviewOpen || window.canShowTabOverview
        autoRepeat: false
        onActivated: window.performFinderCommand("tabOverview")
    }
    Shortcut { sequence: "Ctrl+Shift+T"; enabled: tabs.length === 1; onActivated: window.performFinderCommand("tabBar") }
    Shortcut { sequence: "Ctrl+Alt+T"; enabled: window.canToggleToolbar; autoRepeat: false; onActivated: window.performFinderCommand("toolbar") }
    Shortcut { sequence: "Ctrl+Alt+P"; onActivated: window.performFinderCommand("locationBar") }
    Shortcut { sequence: "Ctrl+/"; onActivated: window.performFinderCommand("status") }
    Shortcut { sequence: "Ctrl+Y"; enabled: window.canQuickLook; onActivated: window.showQuickLook() }
    Shortcut { sequence: "F5"; onActivated: nav.trash ? nav.trashBrowser.refresh() : files.refresh() }
    Shortcut { sequence: "Ctrl+1"; onActivated: files.viewMode = 0 }
    Shortcut { sequence: "Ctrl+2"; onActivated: files.viewMode = 1 }
    Shortcut { sequence: "Ctrl+3"; enabled: !nav.virtualLocation; onActivated: files.viewMode = 2 }
    Instantiator {
        model: window.goDestinations
        delegate: Shortcut {
            required property var modelData
            sequence: modelData.sequence
            enabled: window.canCreateTab && !!FileLocations.navigationLocation(modelData.icon)
            autoRepeat: false
            onActivated: window.performFinderCommand("go:" + modelData.icon)
        }
    }
    Shortcut {
        sequence: "Ctrl+Meta+Up"
        enabled: window.canCreateTab && window.canGoToParent
        autoRepeat: false
        onActivated: window.performFinderCommand("parentInWindow")
    }
    Shortcut { sequence: "Ctrl+4"; onActivated: files.viewMode = 3 }
    Shortcut { sequence: "Ctrl+Shift+P"; enabled: window.canShowPreview; onActivated: window.performFinderCommand("preview") }
    readonly property bool canQuickLook: files.selectedCount === 1 && !files.selectedIsDir
    function showQuickLook() {
        if (canQuickLook)
            quickLook.showFile(files.selectedPath, files.selectedName, files.fileIconSource(files.selectedPath))
    }
    Shortcut {
        sequence: "Space"
        enabled: window.active && window.canQuickLook && !window.tabOverviewOpen
            && !window.focusedTextEditor() && !quickLook.visible
        onActivated: window.showQuickLook()
    }
    function revealInEnclosingFolder(path) {
        var parent = FileLocations.enclosingFolder(path)
        if (parent && nav.navigateTo(parent))
            files.revealItem(parent, path)
    }
    Shortcut {
        sequence: "Ctrl+Alt+C"
        enabled: window.files.selectedCount > 0 && !window.focusedTextEditor()
        onActivated: window.performFinderCommand("copyPath")
    }
    FinderQuickLook { id: quickLook; transientParent: window; theme: shellTheme }
    FileInfoWindow { id: fileInfo; transientParent: window; newWindowPath: nav.currentPath }

    // Match the native input mask and alpha mask to one large silhouette.
    Rectangle {
        id: windowMask
        width: frame.width
        height: frame.height
        radius: window.visibility === Window.Maximized || window.visibility === Window.FullScreen ? 0 : shellTheme.cornerRadius
        layer.enabled: true
        visible: false
        color: "white"
    }
    Rectangle {
        id: frame
        anchors.fill: parent
        radius: windowMask.radius
        color: "transparent"
        layer.enabled: true
        layer.effect: MultiEffect { maskEnabled: true; maskSource: windowMask }

        Rectangle {
            id: sidebarPanel
            width: Math.min(window.sidebarWidth, Math.max(0, parent.width - window.minimumBrowserWidth))
                * window.sidebarProgress
            visible: width > 0
            enabled: window.sidebarShown
            clip: true
            height: parent.height
            readonly property color materialTint: window.frostedSidebar ? "transparent" : shellTheme.sidebarGlass
            color: materialTint
            gradient: Gradient {
                GradientStop { position: 0; color: windowMask.radius === 0 ? sidebarPanel.materialTint : shellTheme.sidebar }
                GradientStop { position: windowMask.radius === 0 ? 0 : windowMask.radius / sidebarPanel.height; color: windowMask.radius === 0 ? sidebarPanel.materialTint : shellTheme.sidebar }
                GradientStop { position: (windowMask.radius + FinderAppearance.metric("finder.sidebar.gradientExtent")) / sidebarPanel.height; color: sidebarPanel.materialTint }
                GradientStop { position: 1 - (windowMask.radius + FinderAppearance.metric("finder.sidebar.gradientExtent")) / sidebarPanel.height; color: sidebarPanel.materialTint }
                GradientStop { position: windowMask.radius === 0 ? 1 : 1 - windowMask.radius / sidebarPanel.height; color: windowMask.radius === 0 ? sidebarPanel.materialTint : shellTheme.sidebar }
                GradientStop { position: 1; color: windowMask.radius === 0 ? sidebarPanel.materialTint : shellTheme.sidebar }
            }
            MouseArea { width: parent.width; height: shellTheme.toolbarHeight; onPressed: window.startSystemMove(); onDoubleClicked: window.visibility === Window.Maximized ? window.showNormal() : window.showMaximized() }
            SidebarList {
                id: sidebar
                anchors.top: parent.top
                anchors.topMargin: shellTheme.toolbarHeight
                anchors.bottom: parent.bottom
                anchors.bottomMargin: FinderAppearance.metric("finder.sidebar.bottomInset")
                anchors.left: parent.left
                anchors.leftMargin: FinderAppearance.metric("finder.sidebar.inset")
                width: window.sidebarWidth - 2 * anchors.leftMargin
                model: FileLocations.sidebarModel
                onFolderWindowRequested: function(path) { WindowManager.openWindow(path) }
                onFolderTabRequested: function(path) { window.addTab(path) }
                currentPath: nav.currentPath
                onItemClicked: function(path) { nav.navigateTo(path) }
            }
            Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: shellTheme.separator }
        }

        Item {
            id: content
            anchors.left: sidebarPanel.right
            anchors.right: parent.right
            height: parent.height
            Rectangle { anchors.fill: parent; color: shellTheme.window }

            Item {
                id: titlebar
                width: parent.width
                height: shellTheme.toolbarHeight
                readonly property real inset: FinderAppearance.metric("finder.toolbar.inset")

                MouseArea {
                    anchors.fill: parent
                    onPressed: window.startSystemMove()
                    onDoubleClicked: window.performFinderCommand("zoom")
                }
                RowLayout {
                    id: toolbarLayout
                    objectName: "finderToolbarLayout"
                    clip: true
                    visible: window.toolbarVisible
                    enabled: window.toolbarVisible
                    readonly property real navigationWidth: FinderAppearance.metric("finder.toolbar.navigationWidth")
                    readonly property real viewWidth: FinderAppearance.metric("finder.toolbar.viewsWidth")
                    readonly property real sortWidth: FinderAppearance.metric("finder.toolbar.sortWidth")
                    readonly property real buttonWidth: FinderAppearance.metric("finder.toolbar.buttonWidth")
                    readonly property real compactOptionsWidth: FinderAppearance.metric("finder.toolbar.compactOptionsWidth")
                    readonly property real titleWidth: FinderAppearance.metric("finder.toolbar.minimumTitleWidth")
                    readonly property real titleGap: FinderAppearance.metric("finder.toolbar.titleGap")
                    readonly property real locationWidth: FinderAppearance.metric("finder.toolbar.locationIconSize")
                        + FinderAppearance.metric("finder.toolbar.locationIconGap")
                    readonly property real fixedWidth: navigationWidth + titleGap
                        + compactOptionsWidth + buttonWidth + 3 * spacing
                    readonly property real baseWidth: fixedWidth + titleWidth
                    readonly property real searchMinimumExtra: window.searchExpanded
                        ? Math.max(0, searchHint.advanceWidth + searchInput.anchors.leftMargin
                                   + searchInput.anchors.rightMargin - buttonWidth) : 0
                    readonly property real optionalWidth: Math.max(0, width - baseWidth - searchMinimumExtra)
                    readonly property bool showSort: optionalWidth >= sortWidth + spacing
                    readonly property real sortSlot: showSort ? sortWidth + spacing : 0
                    readonly property bool showViews: optionalWidth - sortSlot >= viewWidth + spacing
                    readonly property real viewSlot: showViews ? viewWidth + spacing : 0
                    readonly property bool showShare: optionalWidth - sortSlot - viewSlot >= buttonWidth
                    readonly property bool showLocation: !window.searchExpanded
                        && optionalWidth - sortSlot - viewSlot - (showShare ? buttonWidth : 0) >= locationWidth + spacing
                    readonly property real searchWidth: buttonWidth + Math.max(0, Math.min(
                        width - fixedWidth - sortSlot - viewSlot - (showShare ? buttonWidth : 0)
                            - Math.min(titleWidth, Math.max(0, width - fixedWidth - searchMinimumExtra)),
                        FinderAppearance.metric("finder.toolbar.searchWidth") - buttonWidth))

                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: titlebar.height
                    anchors.leftMargin: titlebar.inset + Math.max(0, windowControls.x + windowControls.width - content.x)
                    anchors.rightMargin: titlebar.inset
                    spacing: FinderAppearance.metric("finder.toolbar.gap")
                    GlassSurface {
                        Layout.preferredWidth: toolbarLayout.navigationWidth
                        Layout.preferredHeight: FinderAppearance.metric("finder.toolbar.capsuleHeight")
                        Row {
                            anchors.fill: parent
                            FinderButton { width: parent.width / 2; height: parent.height; capsule: false; iconName: "chevron-left"; tooltip: "后退 (Alt+←)"; enabled: nav.historyIndex > 0; onClicked: nav.goBack() }
                            FinderButton { width: parent.width / 2; height: parent.height; capsule: false; iconName: "chevron-right"; tooltip: "前进 (Alt+→)"; enabled: nav.historyIndex < nav.historyStack.length - 1; onClicked: nav.goForward() }
                        }
                        Rectangle {
                            anchors.centerIn: parent
                            width: 1
                            height: FinderAppearance.metric("finder.toolbar.navigationSeparatorHeight")
                            color: shellTheme.separator
                        }
                    }
                    LineIcon { visible: toolbarLayout.showLocation; Layout.preferredWidth: FinderAppearance.metric("finder.toolbar.locationIconSize"); Layout.preferredHeight: FinderAppearance.metric("finder.toolbar.locationIconSize"); Layout.leftMargin: FinderAppearance.metric("finder.toolbar.locationIconGap"); name: window.currentIcon; color: window.currentIcon === "home" ? shellTheme.accent : FinderAppearance.palette["finder.secondaryText"] }
                    Text {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.leftMargin: FinderAppearance.metric("finder.toolbar.titleGap")
                        text: FileLocations.labelForUrl(nav.currentPath)
                        font.pixelSize: FinderAppearance.metric("finder.type.title")
                        font.weight: Font.DemiBold
                        color: shellTheme.text
                        elide: Text.ElideMiddle
                    }
                    GlassSurface {
                        visible: toolbarLayout.showViews
                        Layout.preferredWidth: FinderAppearance.metric("finder.toolbar.viewsWidth")
                        Layout.preferredHeight: FinderAppearance.metric("finder.toolbar.capsuleHeight")
                        Row {
                            anchors.centerIn: parent
                            FinderButton { objectName: "gridButton"; width: FinderAppearance.metric("finder.toolbar.viewButtonWidth"); height: FinderAppearance.metric("finder.toolbar.viewButtonHeight"); capsule: false; checked: files.viewMode === 0; iconName: "grid"; tooltip: "图标视图 (Ctrl+1)"; onClicked: files.viewMode = 0 }
                            FinderButton { objectName: "listButton"; width: FinderAppearance.metric("finder.toolbar.viewButtonWidth"); height: FinderAppearance.metric("finder.toolbar.viewButtonHeight"); capsule: false; checked: files.viewMode === 1; iconName: "list"; tooltip: "列表视图 (Ctrl+2)"; onClicked: files.viewMode = 1 }
                            FinderButton { objectName: "columnButton"; enabled: !nav.virtualLocation; width: FinderAppearance.metric("finder.toolbar.viewButtonWidth"); height: FinderAppearance.metric("finder.toolbar.viewButtonHeight"); capsule: false; checked: files.viewMode === 2; iconName: "columns"; tooltip: "分栏视图 (Ctrl+3)"; onClicked: files.viewMode = 2 }
                            FinderButton { objectName: "galleryButton"; width: FinderAppearance.metric("finder.toolbar.viewButtonWidth"); height: FinderAppearance.metric("finder.toolbar.viewButtonHeight"); capsule: false; checked: files.viewMode === 3; iconName: "gallery"; tooltip: "画廊视图 (Ctrl+4)"; onClicked: files.viewMode = 3 }
                        }
                    }
                    GlassSurface {
                        visible: toolbarLayout.showSort
                        Layout.preferredWidth: FinderAppearance.metric("finder.toolbar.sortWidth")
                        Layout.preferredHeight: FinderAppearance.metric("finder.toolbar.capsuleHeight")
                        FinderButton { id: sortButton; width: FinderAppearance.metric("finder.toolbar.sortWidth"); height: FinderAppearance.metric("finder.toolbar.capsuleHeight"); capsule: false; iconName: "sort"; tooltip: "排序方式"; onClicked: sortMenu.popup(sortButton) }
                        LineIcon { x: FinderAppearance.metric("finder.toolbar.sortArrowX"); y: FinderAppearance.metric("finder.toolbar.sortArrowY"); width: FinderAppearance.metric("finder.toolbar.sortArrowSize"); height: FinderAppearance.metric("finder.toolbar.sortArrowSize"); name: "chevron-down"; color: FinderAppearance.palette["finder.text"] }
                        FinderMenu {
                            id: sortMenu
                            FinderMenuItem { text: "名称"; checkable: true; checked: folderModel.sortField === FolderListModel.Name; onTriggered: { folderModel.sortField = FolderListModel.Name; folderModel.sortReversed = false } }
                            FinderMenuItem { text: "种类"; checkable: true; checked: folderModel.sortField === FolderListModel.Type; onTriggered: { folderModel.sortField = FolderListModel.Type; folderModel.sortReversed = false } }
                            FinderMenuItem { text: "上次打开日期"; visible: nav.recent; checkable: true; checked: folderModel.sortField === FolderListModel.Unsorted; onTriggered: { folderModel.sortField = FolderListModel.Unsorted; folderModel.sortReversed = true } }
                            FinderMenuItem { text: "修改日期"; checkable: true; checked: folderModel.sortField === FolderListModel.Time; onTriggered: { folderModel.sortField = FolderListModel.Time; folderModel.sortReversed = true } }
                            FinderMenuItem { text: "大小"; checkable: true; checked: folderModel.sortField === FolderListModel.Size; onTriggered: { folderModel.sortField = FolderListModel.Size; folderModel.sortReversed = true } }
                            FinderMenuItem { separator: true }
                            FinderMenuItem { text: "不分组"; enabled: files.viewMode < 2; checkable: true; checked: filteredModel.grouping === 0; onTriggered: filteredModel.grouping = 0 }
                            FinderMenuItem { text: "按种类分组"; enabled: files.viewMode < 2; checkable: true; checked: filteredModel.grouping === 1; onTriggered: filteredModel.grouping = 1 }
                            FinderMenuItem { text: "按修改日期分组"; enabled: files.viewMode < 2; checkable: true; checked: filteredModel.grouping === 2; onTriggered: filteredModel.grouping = 2 }
                            FinderMenuItem { separator: true }
                            FinderMenuItem { text: "倒序排列"; checkable: true; checked: folderModel.sortReversed; onTriggered: folderModel.sortReversed = !folderModel.sortReversed }
                        }
                    }
                    GlassSurface {
                        Layout.preferredWidth: toolbarLayout.compactOptionsWidth + (toolbarLayout.showShare ? toolbarLayout.buttonWidth : 0)
                        Layout.preferredHeight: FinderAppearance.metric("finder.toolbar.capsuleHeight")
                        Row {
                            anchors.centerIn: parent
                            FinderButton { id: fileActionsButton; visible: toolbarLayout.showShare; width: FinderAppearance.metric("finder.toolbar.buttonWidth"); height: FinderAppearance.metric("finder.toolbar.buttonHeight"); capsule: false; iconName: "share"; tooltip: "文件操作"; enabled: files.selectedPath !== ""; onClicked: files.showContextMenu(fileActionsButton) }
                            FinderButton { id: optionsButton; width: FinderAppearance.metric("finder.toolbar.buttonWidth"); height: FinderAppearance.metric("finder.toolbar.buttonHeight"); capsule: false; iconName: "more"; tooltip: "更多选项"; onClicked: optionsMenu.popup(optionsButton) }
                        }
                        FinderMenu {
                            id: optionsMenu
                            onAboutToShow: window.backgroundActions = shell.backgroundCommands(nav.currentPath)
                            FinderMenuItem { text: (window.backgroundActions.undo || "撤销") + " (Ctrl+Z)"; enabled: !!window.backgroundActions.undo; onTriggered: shell.queueFileCommand("undo", [nav.currentPath], true) }
                            FinderMenuItem { text: (window.backgroundActions.redo || "重做") + " (Ctrl+Shift+Z)"; enabled: !!window.backgroundActions.redo; onTriggered: shell.queueFileCommand("redo", [nav.currentPath], true) }
                            FinderMenuItem { separator: true }
                            FinderMenuItem { text: "新建文件夹 (Ctrl+Shift+N)"; enabled: !nav.virtualLocation; onTriggered: window.createFolder() }
                            FinderMenuItem { text: "将当前文件夹加入个人收藏"; onTriggered: FileLocations.addFavorite(nav.currentPath) }
                            FinderMenuItem { separator: true }
                            FinderMenuItem { text: "新建窗口 (Ctrl+N)"; onTriggered: window.performFinderCommand("newWindow") }
                            FinderMenuItem { text: "新建标签页 (Ctrl+T)"; enabled: window.canCreateTab; onTriggered: window.performFinderCommand("newTab") }
                            FinderMenuItem { text: "关闭标签页 (Ctrl+W)"; onTriggered: window.closeTab(window.activeTab) }
                            FinderMenuItem { text: "显示标签栏"; checkable: true; checked: window.tabsVisible; enabled: window.tabs.length === 1; onTriggered: window.showTabBar = !window.showTabBar }
                            FinderMenuItem { text: "为图标"; visible: !toolbarLayout.showViews; checkable: true; checked: files.viewMode === 0; onTriggered: files.viewMode = 0 }
                            FinderMenuItem { text: "为列表"; visible: !toolbarLayout.showViews; checkable: true; checked: files.viewMode === 1; onTriggered: files.viewMode = 1 }
                            FinderMenuItem { text: "为分栏"; visible: !toolbarLayout.showViews; enabled: !nav.virtualLocation; checkable: true; checked: files.viewMode === 2; onTriggered: files.viewMode = 2 }
                            FinderMenuItem { text: "为画廊"; visible: !toolbarLayout.showViews; checkable: true; checked: files.viewMode === 3; onTriggered: files.viewMode = 3 }
                            FinderMenuItem { text: "排序方式…"; visible: !toolbarLayout.showSort; onTriggered: sortMenu.popup(optionsButton) }
                            FinderMenuItem { separator: true; visible: !toolbarLayout.showViews || !toolbarLayout.showSort }
                            FinderMenuItem { text: "显示预览 (Ctrl+Shift+P)"; enabled: window.canShowPreview; checkable: true; checked: window.previewVisible; onTriggered: window.performFinderCommand("preview") }
                            FinderMenuItem { text: "前往上一级 (Alt+↑)"; onTriggered: nav.goUp() }
                            FinderMenuItem {
                                text: WindowsIntegration.enabled ? "在新窗口中打开" : "在资源管理器中打开"
                                enabled: WindowsIntegration.enabled || !nav.virtualLocation
                                onTriggered: {
                                    if (WindowsIntegration.enabled) WindowManager.openWindow(nav.currentPath)
                                    else FileLocations.revealInFileManager(nav.currentPath)
                                }
                            }
                            FinderMenuItem { text: "复制当前文件夹路径"; enabled: !nav.virtualLocation; onTriggered: FileLocations.copyToClipboard(nav.currentPath) }
                            FinderMenuItem { text: "刷新 (F5)"; onTriggered: files.refresh() }
                            FinderMenuItem { separator: true }
                            FinderMenuItem { text: "搜索子文件夹"; checkable: true; checked: filteredModel.recursiveSearch; onTriggered: filteredModel.recursiveSearch = !filteredModel.recursiveSearch }
                            FinderMenuItem { text: "显示隐藏文件"; checkable: true; checked: folderModel.showHidden; onTriggered: folderModel.showHidden = !folderModel.showHidden }
                            FinderMenuItem { text: "显示状态栏"; checkable: true; checked: window.statusBarVisible; onTriggered: window.statusBarVisible = !window.statusBarVisible }
                            FinderMenuItem { separator: true }
                            FinderMenuItem {
                                text: "在 Windows 右键菜单中显示访达命令"
                                checkable: true
                                checked: WindowsIntegration.folderMenuEnabled
                                onTriggered: {
                                    if (!WindowsIntegration.setFolderMenuEnabled(!WindowsIntegration.folderMenuEnabled))
                                        FinderAppearance.showOperationError(window, WindowsIntegration.lastError)
                                }
                            }
                            FinderMenuItem {
                                text: "接管文件资源管理器窗口"
                                checkable: true
                                checked: WindowsIntegration.enabled
                                enabled: !WindowsIntegration.canRestore || WindowsIntegration.enabled
                                onTriggered: {
                                    if (!WindowsIntegration.setEnabled(!WindowsIntegration.enabled)) {
                                        FinderAppearance.showOperationError(window, WindowsIntegration.lastError)
                                    }
                                }
                            }
                            FinderMenuItem {
                                text: "恢复旧版文件夹关联"
                                visible: WindowsIntegration.canRestore
                                onTriggered: {
                                    if (!WindowsIntegration.setEnabled(false)) {
                                        FinderAppearance.showOperationError(window, WindowsIntegration.lastError)
                                    }
                                }
                            }
                        }
                    }
                    GlassSurface {
                        Layout.preferredWidth: window.searchExpanded ? toolbarLayout.searchWidth : toolbarLayout.buttonWidth
                        Layout.preferredHeight: FinderAppearance.metric("finder.toolbar.capsuleHeight")
                        highlighted: searchInput.activeFocus
                        TextMetrics {
                            id: searchHint
                            font: searchInput.font
                            text: searchInput.placeholderText
                        }
                        FinderButton {
                            width: FinderAppearance.metric("finder.toolbar.buttonWidth"); height: FinderAppearance.metric("finder.toolbar.capsuleHeight"); capsule: false; iconName: "search"; tooltip: "搜索当前文件夹 (Ctrl+F)"
                            onClicked: { window.searchExpanded = !window.searchExpanded; if (window.searchExpanded) searchInput.forceActiveFocus(); else { nav.searchText = ""; nav.searchKind = -1 } }
                        }
                        TextField {
                            id: searchInput
                            objectName: "searchInput"
                            text: nav.searchText
                            onTextEdited: nav.searchText = text
                            visible: window.searchExpanded
                            anchors.left: parent.left; anchors.leftMargin: Math.max(toolbarLayout.buttonWidth,
                                FinderAppearance.metric("finder.toolbar.searchTextInset"))
                            anchors.right: parent.right; anchors.rightMargin: FinderAppearance.metric("finder.toolbar.inset")
                            height: parent.height
                            padding: 0
                            color: shellTheme.text
                            placeholderText: "搜索当前文件夹"
                            placeholderTextColor: shellTheme.secondaryText
                            font.pixelSize: FinderAppearance.metric("finder.type.body")
                            selectByMouse: true
                            background: Item {}
                            Keys.onEscapePressed: { nav.searchText = ""; nav.searchKind = -1; window.searchExpanded = false; files.focusBrowser() }
                        }
                    }
                }
            }

            RowLayout {
                id: searchActions
                visible: window.toolbarVisible && window.searchExpanded && !nav.virtualLocation
                y: titlebar.height
                x: FinderAppearance.metric("finder.toolbar.inset")
                width: parent.width - 2 * x
                height: visible ? implicitHeight : 0
                spacing: FinderAppearance.metric("finder.toolbar.gap")
                Label {
                    text: "搜索："
                    color: shellTheme.secondaryText
                    font.pixelSize: FinderAppearance.metric("finder.type.body")
                }
                ButtonGroup { id: searchScope }
                RadioButton {
                    objectName: "finderSearchComputer"
                    text: "这台电脑"
                    ButtonGroup.group: searchScope
                    checked: nav.searchComputer
                    font.pixelSize: FinderAppearance.metric("finder.type.body")
                    onClicked: nav.searchComputer = true
                }
                RadioButton {
                    objectName: "finderSearchCurrentFolder"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: FileLocations.labelForUrl(nav.currentPath)
                    ButtonGroup.group: searchScope
                    checked: !nav.searchComputer
                    clip: true
                    font.pixelSize: FinderAppearance.metric("finder.type.body")
                    onClicked: nav.searchComputer = false
                }
                Button {
                    id: searchKind
                    objectName: "finderSearchKind"
                    Accessible.name: "种类：" + text
                    font.pixelSize: FinderAppearance.metric("finder.type.body")
                    readonly property var kinds: ["任何种类", "文件夹", "应用程序", "文稿", "图像", "音频", "影片", "归档", "其他"]
                    readonly property int currentIndex: nav.searchKind + 1
                    text: kinds[currentIndex]
                    onClicked: FinderAppearance.openMenu(searchKind, kinds.map(function(kind, index) {
                        return { text: kind, enabled: true, checkable: true, checked: index === searchKind.currentIndex }
                    }), searchKind)
                    function activate(index) {
                        if (index >= 0 && index < kinds.length)
                            nav.searchKind = index - 1
                    }
                }
                Button {
                    objectName: "finderSaveSmartFolder"
                    text: "存储"
                    enabled: nav.searchKind >= 0 || !!nav.searchText.trim()
                    onClicked: shell.saveSmartFolder(nav.searchComputer ? FileLocations.computerUrl() : nav.currentPath,
                                                     nav.searchText, nav.searchKind,
                                                     nav.searchComputer || nav.filteredModel.recursiveSearch)
                }
            }

            Item {
                id: pathBar
                y: searchActions.y + searchActions.height
                width: parent.width
                height: window.pathEditing ? FinderAppearance.metric("finder.path.height") : window.tabsVisible ? FinderAppearance.metric("finder.tabs.height") : 0
                visible: height > 0
                GlassSurface {
                    visible: window.pathEditing
                    x: FinderAppearance.metric("finder.path.inset"); y: FinderAppearance.metric("finder.path.topInset")
                    width: parent.width - FinderAppearance.metric("finder.path.rightOffset")
                    height: FinderAppearance.metric("finder.path.fieldHeight")
                    highlighted: pathInput.activeFocus
                    TextInput {
                        id: pathInput
                        objectName: "pathInput"
                        anchors.fill: parent
                        anchors.leftMargin: FinderAppearance.metric("finder.path.textInset")
                        anchors.rightMargin: FinderAppearance.metric("finder.path.textInset")
                        verticalAlignment: TextInput.AlignVCenter
                        color: pathValid ? shellTheme.text : FinderAppearance.palette["finder.error"]
                        property bool pathValid: true
                        selectionColor: shellTheme.selection
                        font.pixelSize: FinderAppearance.metric("finder.type.small")
                        selectByMouse: true
                        clip: true
                        onAccepted: {
                            if (nav.navigateTo(text)) { pathValid = true; window.pathEditing = false; nav.focusBrowser() }
                            else pathValid = false
                        }
                        Keys.onEscapePressed: { text = FileLocations.nativePath(nav.currentPath); pathValid = true; files.forceActiveFocus() }
                        onActiveFocusChanged: {
                            text = FileLocations.nativePath(nav.currentPath)
                            pathValid = true
                            if (activeFocus) selectAll()
                            else cursorPosition = 0
                        }
                        onTextEdited: pathValid = true
                        Accessible.name: "文件夹路径"
                    }
                }
                Flickable {
                    id: tabStrip
                    objectName: "finderTabStrip"
                    anchors.left: parent.left
                    anchors.right: addTabButton.left
                    height: parent.height
                    visible: !window.pathEditing
                    flickableDirection: Flickable.HorizontalFlick
                    contentWidth: tabWidth * window.tabs.length
                    contentHeight: height
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    readonly property real maximumOffset: Math.max(0, contentWidth - width)
                    readonly property real tabWidth: Math.max(FinderAppearance.metric("finder.tabs.minimumWidth"),
                        Math.min(FinderAppearance.metric("finder.tabs.maximumWidth"), width / window.tabs.length))
                    Repeater {
                        model: window.tabs
                        delegate: Rectangle {
                            id: tabCell
                            required property var modelData
                            required property int index
                            readonly property bool dragging: window.draggedTab === modelData
                            readonly property bool followsPointer: dragging && window.tabReorderIndex >= 0 && window.tabSettleIndex < 0
                            x: index * width
                            width: tabStrip.tabWidth
                            height: tabStrip.height
                            z: dragging ? 2 : 1
                            color: followsPointer || window.activeTab === modelData ? shellTheme.content : "transparent"
                            opacity: dragging && window.tabReorderIndex < 0 ? 0.55 : 1

                            transform: Translate {
                                x: {
                                    const from = window.draggedTabIndex
                                    const to = window.tabReorderIndex
                                    if (from < 0 || to < 0) return 0
                                    if (tabCell.followsPointer) {
                                        const left = window.tabDragX - window.tabDragGrabOffset + tabStrip.contentX
                                        return Math.max(0, Math.min((window.tabs.length - 1) * tabCell.width, left))
                                            - tabCell.index * tabCell.width
                                    }
                                    if (tabCell.dragging) return (to - from) * tabCell.width
                                    if (from < tabCell.index && tabCell.index <= to) return -tabCell.width
                                    if (to <= tabCell.index && tabCell.index < from) return tabCell.width
                                    return 0
                                }
                                Behavior on x {
                                    enabled: !tabCell.followsPointer
                                    NumberAnimation { duration: window.tabLayoutDuration; easing.type: Easing.Linear }
                                }
                            }
                            Text { anchors.fill: parent; anchors.leftMargin: FinderAppearance.metric("finder.tabs.labelInset"); anchors.rightMargin: FinderAppearance.metric("finder.tabs.closeWidth"); verticalAlignment: Text.AlignVCenter; horizontalAlignment: Text.AlignHCenter; text: tabCell.modelData.label; font.pixelSize: FinderAppearance.metric("finder.type.small"); color: shellTheme.text; elide: Text.ElideMiddle }
                            Rectangle { anchors.right: parent.right; width: FinderAppearance.metric("finder.separatorWidth"); height: parent.height; color: shellTheme.separator }
                            MouseArea {
                                id: tabMouse
                                anchors.fill: parent
                                acceptedButtons: Qt.LeftButton | Qt.MiddleButton
                                preventStealing: true
                                property point cursorOffset
                                property real grabOffset
                                property bool started: false
                                property bool canDetach: false

                                onPressed: function(mouse) {
                                    started = false
                                    canDetach = false
                                    grabOffset = mouse.x
                                    cursorOffset = mapToItem(null, mouse.x, mouse.y)
                                }
                                onPositionChanged: function(mouse) {
                                    if (!(mouse.buttons & Qt.LeftButton) || !window.canCreateTab) return
                                    const scene = mapToItem(null, mouse.x, mouse.y)
                                    if (!started) {
                                        if (window.draggedTab) return
                                        const delta = Math.max(Math.abs(scene.x - cursorOffset.x),
                                                               Math.abs(scene.y - cursorOffset.y))
                                        if (delta < WindowManager.tabDragDistance) return
                                        started = true
                                        window.tabDragGrabOffset = grabOffset
                                        window.draggedTab = tabCell.modelData
                                    }
                                    if (window.draggedTab !== tabCell.modelData) return

                                    if (window.outsideTabDragBoundary(scene))
                                        canDetach = true
                                    window.updateTabDrag(false)
                                }
                                onReleased: function(mouse) {
                                    if (mouse.button === Qt.LeftButton && started)
                                        window.finishTabDrag(canDetach, cursorOffset)
                                }
                                onCanceled: if (started && window.draggedTab === tabCell.modelData) window.cancelTabDrag(true)
                                onClicked: function(mouse) {
                                    if (mouse.button === Qt.MiddleButton) window.closeTab(tabCell.modelData)
                                    else if (!started) window.activateTab(tabCell.modelData)
                                }
                            }
                            FinderButton { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; width: FinderAppearance.metric("finder.tabs.closeWidth"); height: parent.height; capsule: false; iconName: "close"; tooltip: "关闭标签页"; onClicked: window.closeTab(tabCell.modelData) }
                        }
                    }
                    ScrollBar.horizontal: ScrollBar { height: FinderAppearance.metric("finder.scrollbarWidth") }
                }
                Rectangle {
                    visible: !window.draggedTab && window.tabDropIndicator >= 0 && window.tabsVisible && !window.pathEditing
                    x: tabStrip.x + Math.max(0, Math.min(tabStrip.width - width,
                        window.tabDropIndicator * tabStrip.tabWidth - tabStrip.contentX - width / 2))
                    y: 0
                    width: 2 * FinderAppearance.metric("finder.separatorWidth")
                    height: tabStrip.height
                    color: shellTheme.accent
                }
                FinderButton {
                    id: addTabButton
                    objectName: "newTabButton"
                    visible: !window.pathEditing
                    anchors.right: parent.right
                    width: FinderAppearance.metric("finder.tabs.addWidth")
                    height: parent.height
                    capsule: false
                    iconName: "plus"
                    tooltip: "新建标签页 (Ctrl+T)"
                    enabled: window.canCreateTab
                    onClicked: window.performFinderCommand("newTab")
                }
            }
            Rectangle {
                anchors.top: pathBar.bottom
                anchors.bottom: parent.bottom
                width: parent.width
                color: shellTheme.content
                Item {
                    id: browserStack
                    anchors.top: parent.top
                    anchors.bottom: locationStrip.top
                    objectName: "finderBrowserStack"
                    width: parent.width - (preview.visible ? preview.width : 0)
                    FinderTab {
                        id: initialTab
                        anchors.fill: parent
                        initialPath: window.initialPath
                        initialTransferState: window.initialTransferredTab
                        nativeShell: shell
                        theme: shellTheme
                        visible: window.activeTab === this && !retired
                        enabled: visible
                        onRenameRequested: function(path, name) { renameDialog.beginRename(path, name) }
                        onFolderWindowRequested: function(path) { WindowManager.openWindow(path) }
                        onFileClicked: function(path) { window.fileActivated(path) }
                    }
                }
                Rectangle {
                    id: preview
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.right: parent.right
                    objectName: "finderPreviewPane"
                    readonly property real preferredWidth: Math.max(FinderAppearance.metric("finder.preview.minimumWidth"),
                        Math.min(FinderAppearance.metric("finder.preview.maximumWidth"),
                                 content.width * FinderAppearance.metric("finder.preview.widthRatio")))
                    width: Math.max(0, Math.min(preferredWidth, content.width - window.minimumBrowserWidth))
                    visible: window.previewVisible
                    clip: true
                    color: shellTheme.window
                    Rectangle { width: FinderAppearance.metric("finder.separatorWidth"); height: parent.height; color: shellTheme.separator }
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: FinderAppearance.metric("finder.preview.inset")
                        spacing: FinderAppearance.metric("finder.preview.gap")
                        visible: files.selectedPath !== ""
                        Item { Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumHeight: FinderAppearance.metric("finder.preview.minimumSpacer") }
                        Image {
                            id: previewImage
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.min(parent.height / 2,
                                FinderAppearance.metric("finder.preview.imageHeight"))
                            source: files.selectedCount === 1 && files.selectedPath && !files.selectedIsDir && /\.(png|jpe?g|gif|webp|bmp)$/i.test(files.selectedName) ? files.selectedPath : ""
                            asynchronous: true
                            autoTransform: true
                            sourceSize.width: FinderAppearance.metric("finder.preview.rasterWidth")
                            sourceSize.height: FinderAppearance.metric("finder.preview.rasterHeight")
                            fillMode: Image.PreserveAspectFit
                            visible: status === Image.Ready
                        }
                        FinderDocumentPreview {
                            id: documentView
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.min(preview.height / 2, Math.max(
                                FinderAppearance.metric("finder.preview.minimumSpacer"), implicitHeight))
                            fileUrl: files.selectedCount === 1 && !files.selectedIsDir ? files.selectedPath : ""
                            fileName: files.selectedName
                            theme: shellTheme
                            requested: preview.visible
                            visible: showing
                        }
                        Image {
                            Layout.alignment: Qt.AlignHCenter
                            Layout.preferredWidth: FinderAppearance.metric("finder.preview.iconSize")
                            Layout.preferredHeight: FinderAppearance.metric("finder.preview.iconSize")
                            source: !files.selectedPath || files.selectedCount > 1 ? "" : files.selectedIsDir ? "qrc:/icons/entity-folder.png" : files.fileIconSource(files.selectedPath)
                            sourceSize.width: FinderAppearance.metric("finder.preview.iconRasterSize")
                            sourceSize.height: FinderAppearance.metric("finder.preview.iconRasterSize")
                            fillMode: Image.PreserveAspectFit
                            visible: !documentView.showing && previewImage.status !== Image.Ready
                        }
                        Text { Layout.fillWidth: true; text: files.selectedCount > 1 ? "已选中 " + files.selectedCount + " 个项目" : files.selectedName; color: shellTheme.text; font.pixelSize: FinderAppearance.metric("finder.type.previewTitle"); font.weight: Font.DemiBold; wrapMode: Text.WrapAnywhere; maximumLineCount: FinderAppearance.metric("finder.preview.titleLines"); elide: Text.ElideMiddle; horizontalAlignment: Text.AlignHCenter }
                        Text { Layout.fillWidth: true; text: files.selectedCount > 1 ? "多个项目" : files.selectedKind + (files.selectedIsDir ? "" : " · " + files.selectedSize); color: shellTheme.secondaryText; font.pixelSize: FinderAppearance.metric("finder.type.small"); horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap }
                        Rectangle { Layout.fillWidth: true; height: 1; color: shellTheme.separator; Layout.topMargin: FinderAppearance.metric("finder.preview.separatorGap") }
                        Text { visible: files.selectedCount === 1; text: "修改日期"; color: shellTheme.secondaryText; font.pixelSize: FinderAppearance.metric("finder.type.caption") }
                        Text { Layout.fillWidth: true; text: files.selectedCount === 1 ? files.selectedModified : ""; color: shellTheme.text; font.pixelSize: FinderAppearance.metric("finder.type.small"); wrapMode: Text.Wrap }
                        Item { Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumHeight: FinderAppearance.metric("finder.preview.minimumSpacer") }
                    }
                    Text { anchors.bottom: parent.bottom; anchors.bottomMargin: FinderAppearance.metric("finder.preview.emptyBottomInset"); anchors.horizontalCenter: parent.horizontalCenter; text: "选择文件以查看预览"; color: shellTheme.mutedText; font.pixelSize: FinderAppearance.metric("finder.type.caption"); visible: files.selectedPath === "" }
                }
                Rectangle {
                    id: locationStrip
                    anchors.bottom: statusBar.top
                    width: browserStack.width
                    height: visible ? pathLabel.implicitHeight + 2 * FinderAppearance.metric("finder.path.topInset") : 0
                    visible: window.locationBarVisible
                    color: shellTheme.window
                    Text {
                        id: pathLabel
                        anchors.fill: parent
                        anchors.leftMargin: FinderAppearance.metric("finder.path.inset")
                        anchors.rightMargin: anchors.leftMargin
                        verticalAlignment: Text.AlignVCenter
                        text: FileLocations.nativePath(nav.currentPath)
                        color: shellTheme.secondaryText
                        font.pixelSize: FinderAppearance.metric("finder.type.small")
                        elide: Text.ElideMiddle
                    }
                }
                Rectangle {
                    id: statusBar
                    anchors.bottom: parent.bottom
                    width: browserStack.width
                    readonly property bool showSelectionPath: files.viewMode === 3 && files.selectedCount === 1
                    visible: window.statusBarVisible || showSelectionPath
                    height: visible ? Math.max(FinderAppearance.metric("finder.statusHeight"), statusContents.implicitHeight) : 0
                    color: shellTheme.window
                    Rectangle { width: parent.width; height: FinderAppearance.metric("finder.separatorWidth"); color: shellTheme.separator }
                    RowLayout {
                        id: statusContents
                        anchors.fill: parent
                        anchors.leftMargin: FinderAppearance.metric("finder.list.inset")
                        anchors.rightMargin: anchors.leftMargin
                        spacing: FinderAppearance.metric("finder.toolbar.gap")
                        Text {
                            visible: statusBar.showSelectionPath
                            Layout.fillWidth: true
                            text: visible ? FileLocations.nativePath(files.selectedPath) : ""
                            elide: Text.ElideMiddle
                            color: shellTheme.secondaryText
                            font.pixelSize: FinderAppearance.metric("finder.type.caption")
                        }
                        Text {
                            visible: window.statusBarVisible
                            Layout.fillWidth: !statusBar.showSelectionPath
                            horizontalAlignment: statusBar.showSelectionPath ? Text.AlignRight : Text.AlignHCenter
                            text: files.count + " 个项目" + (files.selectedCount ? "，已选中 " + files.selectedCount + " 个" : "")
                            color: shellTheme.secondaryText
                            font.pixelSize: FinderAppearance.metric("finder.type.caption")
                        }
                    }
                }
            }
        }
        Text {
            visible: !window.toolbarVisible
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: windowControls.x + windowControls.width + titlebar.inset
            anchors.rightMargin: anchors.leftMargin
            height: titlebar.height
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            text: window.title
            font.pixelSize: FinderAppearance.metric("finder.type.title")
            font.weight: Font.DemiBold
            color: shellTheme.text
            elide: Text.ElideMiddle
        }
        FinderTabOverview {
            anchors.fill: parent
            z: 10
            opened: window.tabOverviewOpen
            tabs: window.tabs
            activeTabIndex: tabs.indexOf(window.activeTab)
            nativeShell: shell
            theme: shellTheme
            sourceSize: Qt.size(window.width, window.height)
            sourceSidebarWidth: sidebarPanel.width
            transitionDuration: window.tabLayoutDuration
            onDismissed: window.exitTabOverview()
            onTabChosen: function(tab) { window.activateTab(tab) }
        }
        WindowControls {
            id: windowControls
            z: 11
            x: FinderAppearance.metric("finder.trafficInset")
            y: FinderAppearance.metric("finder.trafficTop")
            windowActive: window.active
            onMinimizeClicked: window.showMinimized()
            onMaximizeClicked: window.performFinderCommand("zoom")
            onCloseClicked: window.close()
        }

        // A narrow hit target changes the sidebar width without moving the window.
        MouseArea {
            visible: window.sidebarShown && window.sidebarProgress === 1
            x: sidebarPanel.width - FinderAppearance.metric("finder.sidebar.resizeHitWidth") / 2; width: FinderAppearance.metric("finder.sidebar.resizeHitWidth"); height: parent.height
            property real previousX
            cursorShape: Qt.SplitHCursor
            onPressed: function(mouse) { previousX = mapToItem(frame, mouse.x, mouse.y).x }
            onPositionChanged: function(mouse) {
                if (!pressed) return
                var currentX = mapToItem(frame, mouse.x, mouse.y).x
                window.sidebarWidth = Math.max(FinderAppearance.metric("finder.sidebar.minimumWidth"), Math.min(FinderAppearance.metric("finder.sidebar.maximumWidth"), window.sidebarWidth + currentX - previousX))
                previousX = currentX
            }
        }
        Rectangle { anchors.fill: parent; visible: frame.radius > 0; radius: frame.radius; color: "transparent"; border.color: FinderAppearance.palette["finder.windowBorder"]; border.width: FinderAppearance.metric("finder.stroke") }
    }
    Connections {
        target: shell
        function onFilesChanged() { FileLocations.notifyFilesChanged() }
        function onServerConnectionFinished(folder) {
            var tab = serverDialog.requestTab
            serverDialog.requestTab = null
            serverDialog.connecting = false
            if (!serverDialog.visible || !tab || window.tabs.indexOf(tab) < 0)
                return
            if (!folder || !tab.navigateTo(folder)) {
                serverDialog.message = "无法打开服务器上的共享文件夹。"
                serverAddress.forceActiveFocus()
                return
            }
            window.activateTab(tab)
            serverDialog.accept()
        }
        function onNewFolderRequested(parentPath) { window.createFolder([], parentPath) }
        function onFolderCreated(parentPath, createdPath) {
            var tab = window.creationTab
            const rows = window.groupingRows
            window.creationTab = null
            window.groupingRows = []
            if (!tab || window.tabs.indexOf(tab) < 0 || FileLocations.nativePath(tab.currentPath).toLowerCase() !== FileLocations.nativePath(parentPath).toLowerCase()) return
            tab.searchText = ""
            tab.browser.revealItem(parentPath, createdPath, rows)
            if (window.activeTab === tab) renameDialog.beginRename(createdPath, FileLocations.labelForUrl(createdPath))
        }
        function onItemOpenRequested(path) {
            if (FileLocations.normalizeFolder(path)) WindowManager.openWindow(path)
            else window.fileActivated(path)
        }
        function onInfoRequested(path) { fileInfo.showFile(path) }
        function onEnclosingFolderRequested(path) { window.revealInEnclosingFolder(path) }
        function onQuickLookRequested(path, name) { quickLook.showFile(path, name, files.fileIconSource(path)) }
        function onRenameRequested(path, name) { renameDialog.beginRename(path, name) }
        function onOperationFailed(message) {
            FinderAppearance.showOperationError(window, message)
        }
    }
    Connections {
        target: FileLocations
        function onFilesChanged() {
            for (var i = 0; i < window.tabs.length; ++i)
                if (window.tabs[i].searchActive) window.tabs[i].filteredModel.refresh()
        }
        function onOperationFailed(message) { FinderAppearance.showOperationError(window, message) }
    }
    FinderGoToFolder {
        id: goToFolder
        parent: Overlay.overlay
        theme: shellTheme
        onFolderChosen: function(path) {
            if (goToFolder.origin && goToFolder.origin === window.activeTab) {
                window.pathEditing = false
                goToFolder.origin.navigateToResolved(path)
            }
        }
    }
    Dialog {
        id: serverDialog
        objectName: "finderServerDialog"
        property bool connecting: false
        property Item requestTab: null
        property string message: ""
        title: "连接服务器"
        x: (window.width - width) / 2
        y: (window.height - height) / 2
        width: Math.min(window.width - 2 * padding,
                        Math.max(contentItem.implicitWidth, footer.implicitWidth, header ? header.implicitWidth : 0) + 2 * padding)
        modal: true
        palette.windowText: shellTheme.text
        palette.buttonText: shellTheme.text
        palette.button: FinderAppearance.palette["finder.dialogButton"]
        background: Rectangle { color: FinderAppearance.palette["finder.dialog"]; radius: FinderAppearance.metric("finder.dialog.radius"); border.color: FinderAppearance.palette["finder.dialogBorder"] }
        onOpened: {
            serverAddress.forceActiveFocus()
            serverAddress.selectAll()
        }
        onClosed: {
            requestTab = null
            message = ""
        }
        function connectToAddress() {
            if (connecting || !serverAddress.text.trim().length) return
            message = ""
            if (!shell.connectToServer(serverAddress.text)) {
                message = "请输入 SMB 共享地址，例如 smb://服务器/共享文件夹。"
                return
            }
            requestTab = window.activeTab
            connecting = true
        }
        contentItem: ColumnLayout {
            spacing: FinderAppearance.metric("finder.toolbar.gap")
            Label {
                text: "服务器地址："
                color: shellTheme.text
                font: serverAddress.font
            }
            TextField {
                id: serverAddress
                objectName: "finderServerAddress"
                Layout.fillWidth: true
                Layout.preferredWidth: serverAddressMetrics.advanceWidth + leftPadding + rightPadding
                placeholderText: "smb://服务器/共享文件夹"
                color: shellTheme.text
                placeholderTextColor: shellTheme.secondaryText
                font.pixelSize: FinderAppearance.metric("finder.type.list")
                readOnly: serverDialog.connecting
                selectByMouse: true
                background: Rectangle { color: shellTheme.content; radius: FinderAppearance.metric("finder.dialog.fieldRadius"); border.color: serverAddress.activeFocus ? shellTheme.accent : shellTheme.separator }
                Keys.onReturnPressed: function(event) {
                    event.accepted = true
                    serverDialog.connectToAddress()
                }
                Keys.onEnterPressed: function(event) {
                    event.accepted = true
                    serverDialog.connectToAddress()
                }
            }
            TextMetrics {
                id: serverAddressMetrics
                font: serverAddress.font
                text: serverAddress.placeholderText
            }
            Label {
                visible: text.length > 0
                Layout.fillWidth: true
                Layout.preferredWidth: 0
                text: serverDialog.connecting ? "正在连接…" : serverDialog.message
                wrapMode: Text.Wrap
                color: shellTheme.secondaryText
                font: serverAddress.font
            }
        }
        footer: DialogButtonBox {
            alignment: Qt.AlignRight
            Button {
                text: "取消"
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                objectName: "finderServerConnect"
                text: "连接"
                enabled: !serverDialog.connecting && !!serverAddress.text.trim()
                onClicked: serverDialog.connectToAddress()
            }
            onRejected: serverDialog.reject()
        }
    }
    Dialog {
        id: renameDialog
        function beginRename(path, name) {
            targetPath = path
            renameInput.text = name
            open()
            renameInput.forceActiveFocus()
            var dot = name.lastIndexOf(".")
            renameInput.select(0, dot > 0 ? dot : name.length)
        }
        property string targetPath
        title: "重命名"
        x: (window.width - width) / 2
        y: (window.height - height) / 2
        width: Math.min(window.width - 2 * padding,
                        Math.max(FinderAppearance.metric("finder.dialog.renameWidth"),
                                 renameMetrics.advanceWidth + renameInput.leftPadding + renameInput.rightPadding + 2 * padding))
        TextMetrics {
            id: renameMetrics
            font: renameInput.font
            text: renameInput.text
        }
        modal: true
        palette.windowText: shellTheme.text
        palette.buttonText: shellTheme.text
        palette.button: FinderAppearance.palette["finder.dialogButton"]
        standardButtons: Dialog.Ok | Dialog.Cancel
        background: Rectangle { color: FinderAppearance.palette["finder.dialog"]; radius: FinderAppearance.metric("finder.dialog.radius"); border.color: FinderAppearance.palette["finder.dialogBorder"] }
        contentItem: TextField {
            id: renameInput
            selectByMouse: true
            color: shellTheme.text
            font.pixelSize: FinderAppearance.metric("finder.type.list")
            background: Rectangle { color: shellTheme.content; radius: FinderAppearance.metric("finder.dialog.fieldRadius"); border.color: renameInput.activeFocus ? shellTheme.accent : shellTheme.separator }
            onAccepted: renameDialog.accept()
        }
        onAccepted: {
            if (!shell.renameItem(targetPath, renameInput.text)) {
                FinderAppearance.showOperationError(window, "无法重命名该项目。请检查名称和文件权限。")
            }
        }
    }
    Component.onCompleted: {
        shell.attachWindow(window)
        pathInput.text = FileLocations.nativePath(nav.currentPath)
    }

    // Edge and corner targets retain native resizing for the frameless window.
    Repeater {
        model: [Qt.LeftEdge, Qt.RightEdge, Qt.TopEdge, Qt.BottomEdge,
                Qt.TopEdge | Qt.LeftEdge, Qt.TopEdge | Qt.RightEdge,
                Qt.BottomEdge | Qt.LeftEdge, Qt.BottomEdge | Qt.RightEdge]
        delegate: MouseArea {
            required property int modelData
            readonly property bool isLeft: (modelData & Qt.LeftEdge) !== 0
            readonly property bool isRight: (modelData & Qt.RightEdge) !== 0
            readonly property bool isTop: (modelData & Qt.TopEdge) !== 0
            readonly property bool isBottom: (modelData & Qt.BottomEdge) !== 0
            x: isRight ? window.width - width : 0
            y: isBottom ? window.height - height : 0
            width: isLeft || isRight ? FinderAppearance.metric("finder.resizeHitWidth") : window.width
            height: isTop || isBottom ? FinderAppearance.metric("finder.resizeHitWidth") : window.height
            enabled: window.visibility !== Window.Maximized
            cursorShape: (isLeft && isTop) || (isRight && isBottom) ? Qt.SizeFDiagCursor : (isRight && isTop) || (isLeft && isBottom) ? Qt.SizeBDiagCursor : isLeft || isRight ? Qt.SizeHorCursor : Qt.SizeVerCursor
            onPressed: window.startSystemResize(modelData)
        }
    }
}

