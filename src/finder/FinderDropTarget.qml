import QtQuick 6.5

DropArea {
    id: root
    required property var nativeShell
    property string folderPath: ""
    property real targetRadius: FinderAppearance.metric("finder.grid.selectionRadius")
    signal transferCompleted()
    enabled: folderPath.length > 0
    function actionFor(event) {
        if (!event.hasUrls || !event.urls.length) return Qt.IgnoreAction
        for (var i = 0; i < event.urls.length; ++i)
            if (!/^file:/i.test(String(event.urls[i]))) return Qt.IgnoreAction
        var copy = (event.modifiers & Qt.ControlModifier) !== 0
        var move = (event.modifiers & Qt.ShiftModifier) !== 0
        if (copy && move) return Qt.IgnoreAction
        var paths = []
        for (var j = 0; j < event.urls.length; ++j) paths.push(String(event.urls[j]))
        var action = copy ? Qt.CopyAction : move ? Qt.MoveAction : nativeShell.preferredTransferAction(paths, folderPath)
        if (!copy && !move && !(event.supportedActions & action)) action = event.proposedAction
        if (action !== Qt.CopyAction && action !== Qt.MoveAction) action = Qt.CopyAction
        return (event.supportedActions & action) ? action : Qt.IgnoreAction
    }
    onEntered: function(event) { event.accepted = actionFor(event) !== Qt.IgnoreAction }
    onPositionChanged: function(event) { event.accepted = actionFor(event) !== Qt.IgnoreAction }
    onDropped: function(event) {
        var action = actionFor(event)
        var paths = []
        for (var i = 0; i < event.urls.length; ++i) paths.push(String(event.urls[i]))
        if (action !== Qt.IgnoreAction && nativeShell.transferItems(paths, folderPath, action)) {
            event.accept(action)
            transferCompleted()
        } else event.accepted = false
    }
    Rectangle {
        anchors.fill: parent
        visible: root.containsDrag
        color: "transparent"
        radius: root.targetRadius
        border.width: FinderAppearance.metric("finder.drag.targetStroke")
        border.color: FinderAppearance.palette["finder.accent"]
    }
}
