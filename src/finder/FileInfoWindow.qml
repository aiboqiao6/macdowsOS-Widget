import QtQuick 6.5
import QtQuick.Window 6.5
import QtQuick.Controls 6.5
import QtQuick.Layouts 6.5
import QtQuick.Effects 6.5
import macdowsOS.Locations 1.0

Window {
    id: info
    objectName: "fileInfoWindow"
    width: FinderAppearance.metric("finder.info.width")
    height: FinderAppearance.metric("finder.info.height")
    minimumWidth: Math.min(workArea.width || width, FinderAppearance.metric("finder.info.minimumWidth"))
    minimumHeight: Math.min(workArea.height || height, FinderAppearance.metric("finder.info.minimumHeight"))
    property rect workArea: transientParent ? transientParent.workArea : Qt.rect(0, 0, 0, 0)
    onWorkAreaChanged: if (visible && (width > workArea.width || height > workArea.height)) constrainToWorkArea()
    color: "transparent"
    flags: Qt.Window | Qt.FramelessWindowHint | Qt.WindowSystemMenuHint
    title: "“" + (details.name || "") + "” 简介"
    property string filePath: ""
    property string newWindowPath: FileLocations.homeUrl()
    property var details: ({})
    readonly property int windowCornerRadius: FinderAppearance.metric("finder.info.radius")
    readonly property int sidebarWidth: 0
    FinderTheme { id: shellTheme }
    NativeShellBackend { id: native }
    function showFile(path) {
        WindowManager.registerWindow(info)
        filePath = path
        refresh()
        if (!visible && transientParent) {
            x = transientParent.x + FinderAppearance.metric("finder.info.cascadeX")
            y = transientParent.y + FinderAppearance.metric("finder.info.cascadeY")
        }
        constrainToWorkArea()
        show()
        native.attachWindow(info)
        requestActivate()
    }
    function constrainToWorkArea() {
        var area = workArea
        if (!area.width || !area.height) return
        width = Math.min(width, area.width)
        height = Math.min(height, area.height)
        x = Math.max(area.x, Math.min(x, area.x + area.width - width))
        y = Math.max(area.y, Math.min(y, area.y + area.height - height))
    }
    function refresh() { details = FileLocations.fileInfo(filePath); nameInput.text = details.name || "" }
    function focusedTextEditor() {
        var editor = info.activeFocusItem
        return editor && typeof editor.paste === "function" && typeof editor.selectAll === "function" ? editor : null
    }
    function newFinderWindow() {
        WindowManager.openWindow(newWindowPath)
    }
    function toggleExpanded() {
        height = height < Math.min(workArea.height, FinderAppearance.metric("finder.info.expandThreshold"))
            ? FinderAppearance.metric("finder.info.expandedHeight") : FinderAppearance.metric("finder.info.collapsedHeight")
        constrainToWorkArea()
    }
    function finderMenuEntries(name) {
        function action(text, command, enabled) {
            return {text: text, command: command, enabled: enabled === undefined ? true : !!enabled}
        }
        var separator = {separator: true}
        if (name === "file") return [action("新建访达窗口\tCtrl+N", "newWindow"), separator,
            action("打开", "open", !!filePath), action("重命名", "rename", !!filePath && details.writable), separator,
            action("关闭窗口\tCtrl+W", "close")]
        if (name === "edit") {
            var editor = focusedTextEditor()
            return [action("撤销\tCtrl+Z", "undo", editor && !editor.readOnly && editor.canUndo),
                action("重做\tCtrl+Shift+Z", "redo", editor && !editor.readOnly && editor.canRedo), separator,
                action("剪切\tCtrl+X", "cut", editor && !editor.readOnly && editor.selectedText.length),
                action("复制\tCtrl+C", "copy", editor && editor.selectedText.length),
                action("粘贴\tCtrl+V", "paste", editor && !editor.readOnly && editor.canPaste), separator,
                action("全选\tCtrl+A", "all", editor && editor.length)]
        }
        if (name === "view") return [action("展开简介", "zoom"), action("刷新", "refresh", !!filePath)]
        if (name === "go") {
            var entries = []
            var locations = FileLocations.sidebarLocations()
            for (var i = 0; i < locations.length; ++i) entries.push(action(locations[i].name, "go:" + locations[i].path))
            return entries
        }
        if (name === "window") {
            var windows = [action("最小化", "minimize"), action("缩放", "zoom"), separator,
                action("全部置于顶层", "bringAll")]
            var owned = WindowManager.windowMenuEntries(info)
            if (owned.length) windows.push(separator)
            for (var j = 0; j < owned.length; ++j) windows.push(owned[j])
            return windows
        }
        return []
    }
    function performFinderCommand(command) {
        if (!visible) return
        if (command.indexOf("window:") === 0) { WindowManager.activateWindow(command.slice(7)); return }
        if (command.indexOf("go:") === 0) { WindowManager.openWindow(command.slice(3)); return }
        var editor = focusedTextEditor()
        if (command === "undo" || command === "redo" || command === "cut" || command === "copy" || command === "paste" || command === "all") {
            if (!editor) return
            if (command === "all") editor.selectAll()
            else if (typeof editor[command] === "function") editor[command]()
            return
        }
        switch (command) {
        case "newWindow": newFinderWindow(); break
        case "open": if (details.directory) WindowManager.openWindow(filePath); else Qt.openUrlExternally(filePath); break
        case "rename": nameInput.forceActiveFocus(); nameInput.selectAll(); break
        case "refresh": refresh(); break
        case "close": close(); break
        case "minimize": showMinimized(); break
        case "zoom": toggleExpanded(); break
        case "bringAll": WindowManager.bringAllToFront(); break
        }
    }
    Shortcut { enabled: info.visible && info.active; sequence: "Ctrl+N"; onActivated: info.newFinderWindow() }
    Shortcut { enabled: info.visible && info.active; sequence: "Ctrl+W"; onActivated: info.close() }
    Shortcut { enabled: info.visible && info.active; sequence: "Escape"; onActivated: info.close() }
    Rectangle {
        id: mask
        anchors.fill: parent
        radius: info.windowCornerRadius
        color: "white"
        layer.enabled: true
        visible: false
    }
    Rectangle {
        anchors.fill: parent
        color: FinderAppearance.palette["finder.content"]
        radius: info.windowCornerRadius
        layer.enabled: true
        layer.effect: MultiEffect { maskEnabled: true; maskSource: mask }
        Rectangle {
            id: titlebar
            width: parent.width; height: FinderAppearance.metric("finder.info.titlebarHeight"); color: FinderAppearance.palette["finder.window"]
            MouseArea { anchors.fill: parent; onPressed: info.startSystemMove() }
            WindowControls { x: FinderAppearance.metric("finder.info.trafficInset"); anchors.verticalCenter: parent.verticalCenter; windowActive: info.active; onCloseClicked: info.close(); onMinimizeClicked: info.showMinimized(); onMaximizeClicked: info.toggleExpanded() }
            Text { x: FinderAppearance.metric("finder.info.titleInset"); width: parent.width - x - FinderAppearance.metric("finder.info.titleRightInset"); anchors.verticalCenter: parent.verticalCenter; text: info.title; elide: Text.ElideMiddle; color: FinderAppearance.palette["finder.secondaryText"]; font.pixelSize: FinderAppearance.metric("finder.type.list"); font.weight: Font.DemiBold }
            Rectangle { y: parent.height - 1; width: parent.width; height: 1; color: FinderAppearance.palette["finder.separator"] }
        }
        ScrollView {
            anchors.top: titlebar.bottom
            anchors.bottom: parent.bottom
            width: parent.width
            clip: true
            contentWidth: availableWidth
            Column {
                width: parent.width
                Item {
                    width: parent.width; height: FinderAppearance.metric("finder.info.summaryHeight")
                    Image { x: FinderAppearance.metric("finder.info.summaryIconInset"); y: FinderAppearance.metric("finder.info.summaryIconTop"); width: FinderAppearance.metric("finder.info.summaryIconSize"); height: FinderAppearance.metric("finder.info.summaryIconHeight"); source: info.filePath ? "image://file-icons/" + encodeURIComponent(info.filePath) : ""; sourceSize.width: FinderAppearance.metric("finder.info.summaryRasterSize"); sourceSize.height: FinderAppearance.metric("finder.info.summaryRasterSize"); fillMode: Image.PreserveAspectFit }
                    Text { x: FinderAppearance.metric("finder.info.summaryTextInset"); y: FinderAppearance.metric("finder.info.summaryTextTop"); width: parent.width - FinderAppearance.metric("finder.info.summaryNameRightOffset"); text: info.details.name || ""; color: FinderAppearance.palette["finder.text"]; font.pixelSize: FinderAppearance.metric("finder.type.title"); font.weight: Font.Bold; elide: Text.ElideMiddle }
                    Text { anchors.right: parent.right; anchors.rightMargin: FinderAppearance.metric("finder.info.summaryRightInset"); y: FinderAppearance.metric("finder.info.summaryNameTop"); text: info.details.size || ""; color: FinderAppearance.palette["finder.text"]; font.pixelSize: FinderAppearance.metric("finder.type.sidebar") }
                    Text { x: FinderAppearance.metric("finder.info.summaryTextInset"); y: FinderAppearance.metric("finder.info.summaryDetailTop"); width: parent.width - FinderAppearance.metric("finder.info.summaryDetailRightOffset"); text: "修改时间：" + (info.details.modified || "—"); color: FinderAppearance.palette["finder.mutedText"]; font.pixelSize: FinderAppearance.metric("finder.type.small"); wrapMode: Text.Wrap }
                }
                InfoSection {
                    title: "通用"
                    Repeater {
                        model: [{label: "种类", value: info.details.kind}, {label: "大小", value: info.details.directory ? "—" : Number(info.details.bytes || 0).toLocaleString(Qt.locale(), 'f', 0) + " 字节"},
                                {label: "位置", value: info.details.location}, {label: "创建时间", value: info.details.created}, {label: "修改时间", value: info.details.modified}]
                        delegate: RowLayout {
                            required property var modelData
                            width: parent.width; spacing: FinderAppearance.metric("finder.info.rowGap")
                            Text { Layout.preferredWidth: FinderAppearance.metric("finder.info.labelWidth"); Layout.alignment: Qt.AlignTop; horizontalAlignment: Text.AlignRight; text: modelData.label + "："; color: FinderAppearance.palette["finder.secondaryText"]; font.pixelSize: FinderAppearance.metric("finder.type.body") }
                            Text { Layout.fillWidth: true; text: modelData.value || "—"; color: FinderAppearance.palette["finder.text"]; font.pixelSize: FinderAppearance.metric("finder.type.body"); wrapMode: Text.WrapAnywhere }
                        }
                    }
                    Text { x: FinderAppearance.metric("finder.info.flagsInset"); topPadding: FinderAppearance.metric("finder.info.flagsTopPadding"); text: (info.details.readOnly ? "☑" : "☐") + " 只读    " + (info.details.hidden ? "☑" : "☐") + " 隐藏"; color: FinderAppearance.palette["finder.secondaryText"]; font.pixelSize: FinderAppearance.metric("finder.type.body") }
                }
                InfoSection {
                    title: "更多信息"
                    Text { width: parent.width; text: "上次访问时间：" + (info.details.accessed || "—"); color: FinderAppearance.palette["finder.secondaryText"]; font.pixelSize: FinderAppearance.metric("finder.type.body"); wrapMode: Text.Wrap }
                }
                InfoSection {
                    title: "名称与扩展名"
                    TextField {
                        id: nameInput
                        objectName: "infoNameInput"
                        width: parent.width; height: FinderAppearance.metric("finder.info.fieldHeight"); color: FinderAppearance.palette["finder.text"]; font.pixelSize: FinderAppearance.metric("finder.type.sidebar"); selectByMouse: true
                        background: Rectangle { radius: FinderAppearance.metric("finder.info.fieldRadius"); color: FinderAppearance.palette["finder.field"]; border.color: nameInput.activeFocus ? FinderAppearance.palette["finder.accent"] : FinderAppearance.palette["finder.separator"] }
                        onAccepted: {
                            if (text === info.details.name) return
                            const renamedPath = native.renameItem(info.filePath, text)
                            if (renamedPath) {
                                info.filePath = renamedPath
                                info.refresh()
                                errorText.text = ""
                            } else errorText.text = "无法重命名，请检查名称和文件权限。"
                        }
                    }
                    Text { id: errorText; width: parent.width; color: FinderAppearance.palette["finder.error"]; font.pixelSize: FinderAppearance.metric("finder.type.small"); wrapMode: Text.Wrap; visible: text.length > 0 }
                }
                InfoSection {
                    title: "打开方式"
                    visible: !info.details.directory
                    Rectangle {
                        width: parent.width; height: FinderAppearance.metric("finder.info.fieldHeight"); radius: FinderAppearance.metric("finder.info.applicationRadius"); color: FinderAppearance.palette["finder.field"]
                        Image { x: FinderAppearance.metric("finder.info.applicationIconInset"); y: FinderAppearance.metric("finder.info.applicationIconTop"); width: FinderAppearance.metric("finder.info.applicationIconSize"); height: FinderAppearance.metric("finder.info.applicationIconSize"); source: info.filePath ? "image://file-icons/" + encodeURIComponent(info.filePath) : ""; fillMode: Image.PreserveAspectFit }
                        Text { x: FinderAppearance.metric("finder.info.applicationTextInset"); width: parent.width - FinderAppearance.metric("finder.info.applicationRightOffset"); anchors.verticalCenter: parent.verticalCenter; text: (info.details.application || "未关联应用") + (info.details.application ? "（默认）" : ""); color: FinderAppearance.palette["finder.secondaryText"]; font.pixelSize: FinderAppearance.metric("finder.type.body"); elide: Text.ElideRight }
                    }
                    Text { width: parent.width; text: "使用系统默认应用打开此类文件。"; color: FinderAppearance.palette["finder.secondaryText"]; font.pixelSize: FinderAppearance.metric("finder.type.small"); wrapMode: Text.Wrap }
                    Button { text: "打开文件"; enabled: !!info.details.application; onClicked: Qt.openUrlExternally(info.filePath) }
                }
                InfoSection {
                    title: "预览"
                    Item {
                        width: parent.width; height: FinderAppearance.metric("finder.info.previewHeight")
                        Image { id: previewImage; anchors.centerIn: parent; width: parent.width - 2 * FinderAppearance.metric("finder.info.sectionBodyInset"); height: FinderAppearance.metric("finder.info.previewImageHeight"); source: /\.(png|jpe?g|webp|bmp|gif)$/i.test(info.details.name || "") ? info.filePath : ""; asynchronous: true; autoTransform: true; fillMode: Image.PreserveAspectFit; sourceSize.width: FinderAppearance.metric("finder.info.previewRasterWidth"); sourceSize.height: FinderAppearance.metric("finder.info.previewRasterHeight") }
                        FinderDocumentPreview {
                            id: infoDocument
                            anchors.fill: parent
                            fileUrl: info.details.directory ? "" : info.filePath
                            fileName: info.details.name || ""
                            theme: shellTheme
                        }
                        Image { anchors.centerIn: parent; width: FinderAppearance.metric("finder.info.previewIconWidth"); height: FinderAppearance.metric("finder.info.previewIconHeight"); source: info.filePath ? "image://file-icons/" + encodeURIComponent(info.filePath) : ""; visible: !infoDocument.showing && previewImage.status !== Image.Ready; sourceSize.width: FinderAppearance.metric("finder.info.previewIconRasterSize"); sourceSize.height: FinderAppearance.metric("finder.info.previewIconRasterSize"); fillMode: Image.PreserveAspectFit }
                    }
                }
                InfoSection {
                    title: "访问权限"
                    Text { width: parent.width; text: info.details.readable ? (info.details.writable && !info.details.readOnly ? "你可以读与写" : "你可以只读") : "当前用户无读取权限"; color: FinderAppearance.palette["finder.secondaryText"]; font.pixelSize: FinderAppearance.metric("finder.type.body") }
                    Text { width: parent.width; text: "完整的 Windows 权限可在系统属性中查看。"; color: FinderAppearance.palette["finder.mutedText"]; font.pixelSize: FinderAppearance.metric("finder.type.small"); wrapMode: Text.Wrap }
                }
            }
        }
        Rectangle { anchors.fill: parent; radius: info.windowCornerRadius; color: "transparent"; border.width: FinderAppearance.metric("finder.stroke"); border.color: FinderAppearance.palette["finder.windowBorder"] }
    }
}
