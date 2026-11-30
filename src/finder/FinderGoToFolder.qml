import QtQuick 6.5
import QtQuick.Controls 6.5
import macdowsOS.Locations 1.0

Dialog {
    id: dialog
    required property FinderTheme theme
    property FinderTab origin: null
    property string basePath: ""
    property int revision: 0
    property int completedRevision: -1
    property bool querying: false
    enum PathAction { NoAction, OpenPath, CompletePath }
    property int pendingAction: FinderGoToFolder.NoAction
    property bool loading: false
    property bool resolveOnly: false
    property string exactPath: ""
    property var suggestions: []
    property string message: ""
    readonly property bool resultsCurrent: completedRevision === revision
    property bool suggestionChosen: false
    readonly property var currentSuggestion: resultsCurrent && matches.currentIndex >= 0
        ? suggestions[matches.currentIndex] : null
    readonly property real collapsedHeight: FinderAppearance.metric("finder.goto.minimumHeight")
    readonly property real rowHeight: FinderAppearance.metric("finder.goto.rowHeight")
    readonly property bool compactResults: rowHeight < 40

    signal folderChosen(string path)

    objectName: "finderGoToFolderDialog"
    title: "前往文件夹"
    modal: true
    closePolicy: Popup.CloseOnEscape
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? Math.min(FinderAppearance.metric("finder.goto.topOffset"),
                         Math.max(0, parent.height - collapsedHeight)) : 0
    width: parent ? Math.min(FinderAppearance.metric("finder.goto.width"), parent.width) : 0
    padding: 0
    dim: false
    header: Item { implicitHeight: 0 }
    background: Rectangle {
        color: FinderAppearance.palette["finder.dialog"]
        radius: FinderAppearance.metric("finder.dialog.radius")
        border.color: FinderAppearance.palette["finder.dialogBorder"]
    }

    function begin(tab) {
        origin = tab
        basePath = tab.virtualLocation ? FileLocations.homeUrl() : tab.currentPath
        field.clear()
        open()
    }

    function refresh(immediate) {
        ++revision
        exactPath = ""
        matches.currentIndex = -1
        suggestionChosen = false
        message = ""
        queryDelay.stop()
        loading = false
        busyDelay.restart()
        if (immediate) request()
        else queryDelay.restart()
    }

    function request() {
        if (!visible || !origin || querying || resultsCurrent)
            return
        querying = true
        FileLocations.queryFolders(field.text, basePath, resolveOnly, dialog, revision)
    }

    function submit() {
        if (currentSuggestion && (suggestionChosen || !exactPath)) {
            openSuggestion(currentSuggestion)
            return
        }
        pendingAction = FinderGoToFolder.OpenPath
        if (completedRevision === revision) finish()
        else {
            queryDelay.stop()
            request()
        }
    }

    function openSuggestion(suggestion) {
        if (!suggestion) return
        field.text = suggestion.path
        pendingAction = FinderGoToFolder.OpenPath
        resolveOnly = true
        refresh(true)
    }

    function finish() {
        pendingAction = FinderGoToFolder.NoAction
        const path = exactPath
        if (!path && !resolveOnly && suggestions.length > 0 && field.text.trim()) {
            openSuggestion(suggestions[0])
            return
        }
        resolveOnly = false
        if (!path) {
            message = "找不到此文件夹。"
            return
        }
        folderChosen(path)
        accept()
    }

    function moveSelection(step) {
        if (!resultsCurrent || matches.count === 0) return
        const next = matches.currentIndex + step
        if (next < 0 || next >= matches.count) return
        matches.currentIndex = next
        suggestionChosen = true
        matches.positionViewAtIndex(next, ListView.Contain)
    }

    function requestCompletion() {
        if (completedRevision === revision) {
            completeSelection()
            return
        }
        pendingAction = FinderGoToFolder.CompletePath
        queryDelay.stop()
        request()
    }

    function completeSelection() {
        pendingAction = FinderGoToFolder.NoAction
        if (suggestions.length === 0) return
        const suggestion = suggestions[Math.max(0, matches.currentIndex)]
        const separator = FileLocations.nativePath("/")
        field.text = suggestion.path.endsWith(separator) ? suggestion.path : suggestion.path + separator
        field.cursorPosition = field.length
        resolveOnly = false
        refresh(true)
    }

    function clearOrClose() {
        if (field.length === 0) {
            reject()
            return
        }
        field.clear()
        field.forceActiveFocus()
        pendingAction = FinderGoToFolder.NoAction
        resolveOnly = false
        refresh(false)
    }

    onOpened: {
        field.forceActiveFocus()
        refresh(true)
    }
    onAboutToHide: {
        queryDelay.stop()
        busyDelay.stop()
        loading = false
        ++revision
        pendingAction = FinderGoToFolder.NoAction
        resolveOnly = false
        origin = null
    }

    onClosed: suggestions = []

    Timer {
        id: queryDelay
        interval: 100
        onTriggered: dialog.request()
    }

    Timer {
        id: busyDelay
        interval: 1000
        onTriggered: dialog.loading = true
    }

    Connections {
        target: FileLocations
        function onFolderQueryFinished(recipient, requestRevision, result) {
            if (recipient !== dialog) return
            dialog.querying = false
            if (!dialog.visible || !dialog.origin) return
            if (requestRevision !== dialog.revision) {
                if (!queryDelay.running) dialog.request()
                return
            }
            busyDelay.stop()
            dialog.loading = false
            dialog.exactPath = result.exact || ""
            dialog.suggestions = result.suggestions || []
            dialog.completedRevision = requestRevision
            matches.currentIndex = field.text.trim() && dialog.suggestions.length > 0 ? 0 : -1
            matches.positionViewAtBeginning()
            if (dialog.pendingAction === FinderGoToFolder.OpenPath)
                dialog.finish()
            else if (dialog.pendingAction === FinderGoToFolder.CompletePath)
                dialog.completeSelection()
        }
    }

    contentItem: Column {
        Accessible.name: dialog.title

        Item {
            width: parent.width
            height: dialog.collapsedHeight

            TextField {
                id: field
                objectName: "finderGoToFolderPath"
                anchors.left: parent.left
                anchors.leftMargin: FinderAppearance.metric("finder.goto.fieldInset")
                anchors.right: clearButton.left
                anchors.verticalCenter: parent.verticalCenter
                height: FinderAppearance.metric("finder.goto.headerHeight")
                maximumLength: 4096
                padding: 2
                rightPadding: padding + (progress.running ? progress.width + padding : 0)
                placeholderText: dialog.currentSuggestion && !text
                    ? dialog.currentSuggestion.path : "输入路径"
                Accessible.name: "输入路径"
                color: dialog.theme.text
                placeholderTextColor: dialog.theme.secondaryText
                selectionColor: dialog.theme.accent
                font.pixelSize: FinderAppearance.metric("finder.goto.fieldFont")
                selectByMouse: true
                background: Item {}
                Text {
                    readonly property var suggestion: dialog.currentSuggestion
                    x: field.cursorRectangle.x + field.cursorRectangle.width
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.max(0, field.width - field.rightPadding - x)
                    visible: text.length > 0 && width > 0 && field.activeFocus && !field.inputMethodComposing
                        && field.selectionStart === field.selectionEnd && field.cursorPosition === field.length
                        && field.effectiveHorizontalAlignment === TextInput.AlignLeft
                    text: suggestion && field.text.length > 0 && field.text === field.text.trim()
                        ? suggestion.completion : ""
                    color: dialog.theme.mutedText
                    font: field.font
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                }
                BusyIndicator {
                    id: progress
                    anchors.right: parent.right
                    anchors.rightMargin: field.padding
                    anchors.verticalCenter: parent.verticalCenter
                    width: FinderAppearance.metric("finder.list.iconSize")
                    height: width
                    padding: 0
                    running: dialog.loading
                    visible: running
                    Accessible.name: "正在查找文件夹"
                }
                onTextEdited: {
                    dialog.pendingAction = FinderGoToFolder.NoAction
                    dialog.resolveOnly = false
                    dialog.refresh(false)
                }
                onAccepted: dialog.submit()
                Keys.onUpPressed: dialog.moveSelection(-1)
                Keys.onDownPressed: dialog.moveSelection(1)
                Keys.onTabPressed: dialog.requestCompletion()
            }

            AbstractButton {
                id: clearButton
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: FinderAppearance.metric("finder.goto.closeWidth")
                height: FinderAppearance.metric("finder.goto.headerHeight")
                focusPolicy: Qt.NoFocus
                hoverEnabled: true
                Accessible.name: field.length ? "清除路径" : "关闭"
                onClicked: dialog.clearOrClose()
                contentItem: Item {
                    Rectangle {
                        anchors.centerIn: parent
                        width: 16
                        height: width
                        radius: width / 2
                        color: clearButton.hovered ? dialog.theme.secondaryText : dialog.theme.mutedText
                        LineIcon {
                            anchors.centerIn: parent
                            width: 9
                            height: width
                            name: "close"
                            color: FinderAppearance.palette["finder.dialog"]
                        }
                    }
                }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                visible: matches.height > 0
                color: dialog.theme.separator
            }
        }

        ListView {
            id: matches
            width: parent.width
            implicitHeight: count === 0 ? 0
                            : dialog.compactResults
                              ? Math.min(FinderAppearance.metric("finder.goto.maxResultsHeight"),
                                         Math.max(FinderAppearance.metric("finder.goto.minResultsHeight"),
                                                  count * dialog.rowHeight + topMargin + bottomMargin))
                              : Math.min(count, FinderAppearance.metric("finder.goto.visibleRows")) * dialog.rowHeight
            height: dialog.parent ? Math.min(implicitHeight,
                Math.max(0, dialog.parent.height - dialog.y - dialog.collapsedHeight - errorLabel.height)) : 0
            topMargin: dialog.compactResults ? 6 : 0
            bottomMargin: topMargin
            visible: height > 0
            clip: true
            keyNavigationEnabled: false
            model: dialog.suggestions
            Behavior on height {
                enabled: !dialog.compactResults && dialog.opened && FinderAppearance.motion
                NumberAnimation {
                    duration: FinderAppearance.metric("finder.goto.resizeMs")
                    easing.type: Easing.BezierSpline
                    easing.bezierCurve: [0, 0, 0.58, 1, 1, 1]
                }
            }
            delegate: ItemDelegate {
                id: row
                required property int index
                required property var modelData
                width: ListView.view.width
                height: dialog.rowHeight
                leftPadding: 16
                rightPadding: 16
                topPadding: 0
                bottomPadding: 0
                enabled: dialog.resultsCurrent
                focusPolicy: Qt.NoFocus
                highlighted: enabled && ListView.isCurrentItem
                Accessible.name: modelData.name
                Accessible.description: modelData.path
                background: Item {
                    Rectangle {
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        radius: FinderAppearance.metric("finder.dialog.fieldRadius")
                        color: row.highlighted ? dialog.theme.selection : row.hovered ? dialog.theme.content : "transparent"
                    }
                }
                contentItem: Row {
                    spacing: 8
                    Image {
                        id: folderIcon
                        anchors.verticalCenter: parent.verticalCenter
                        width: dialog.compactResults ? 16 : 24
                        height: width
                        source: "qrc:/icons/entity-folder.png"
                        fillMode: Image.PreserveAspectFit
                    }
                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.max(0, parent.width - folderIcon.width - parent.spacing)
                        Text {
                            width: parent.width
                            text: dialog.compactResults
                                  ? row.modelData.path.split(/[\\/]+/).filter(part => part.length > 0).join(" › ")
                                  : row.modelData.name
                            color: dialog.theme.text
                            elide: dialog.compactResults ? Text.ElideMiddle : Text.ElideRight
                            font.pixelSize: FinderAppearance.metric("finder.type.list")
                        }
                        Text {
                            width: parent.width
                            visible: !dialog.compactResults
                            text: row.modelData.path
                            color: dialog.theme.secondaryText
                            elide: Text.ElideMiddle
                            font.pixelSize: FinderAppearance.metric("finder.type.small")
                        }
                    }
                }
                onClicked: {
                    matches.currentIndex = index
                    dialog.suggestionChosen = true
                    field.forceActiveFocus()
                }
                onDoubleClicked: dialog.openSuggestion(modelData)
            }
            ScrollBar.vertical: ScrollBar {}
        }

        Label {
            id: errorLabel
            visible: text.length > 0
            height: visible ? implicitHeight : 0
            width: parent.width
            leftPadding: 16
            rightPadding: 16
            bottomPadding: 8
            text: dialog.message
            color: FinderAppearance.palette["finder.error"]
            wrapMode: Text.Wrap
        }
    }
}
