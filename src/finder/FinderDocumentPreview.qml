import QtQuick 6.5
import QtQuick.Controls 6.5

Item {
    id: root
    required property url fileUrl
    required property string fileName
    required property var theme
    property bool requested: visible
    property var document: ({})
    property int revision: 0
    property bool busy: false
    readonly property bool canRead: requested && String(fileUrl) !== ""
        && /\.(xlsx|txt|md|markdown|csv|tsv|log|json|xml|yaml|yml|ini|toml|command|sh|ps1|py|js|css|html?)$/i.test(fileName)
    readonly property bool showing: !!document.format || busy
    readonly property bool sheet: document.format === "sheet"
    readonly property real inset: FinderAppearance.metric("finder.preview.inset")
    readonly property real cellPadding: FinderAppearance.metric("finder.document.cellPadding")
    readonly property color grid: FinderAppearance.palette["finder.document.grid"]
    readonly property real stroke: FinderAppearance.metric("finder.stroke")
    readonly property string statusText: [document.sheet, document.clipped ? "仅显示部分内容" : ""]
        .filter(Boolean).join(" · ")
    implicitWidth: editor.implicitWidth + 2 * inset
    implicitHeight: editor.contentHeight + 2 * inset + (footer.visible ? footer.implicitHeight + inset : 0)

    function reload() {
        revision++
        document = ({})
        busy = canRead
        if (!loading)
            return
        loading.stop()
        if (busy)
            loading.restart()
    }
    function acceptDocument(ticket, result) {
        if (ticket !== revision)
            return
        document = result
        busy = false
        if (scroller.contentItem) {
            scroller.contentItem.contentX = 0
            scroller.contentItem.contentY = 0
        }
    }

    onFileUrlChanged: reload()
    onCanReadChanged: reload()
    Component.onCompleted: reload()

    Timer {
        id: loading
        interval: FinderAppearance.metric("finder.document.loadDelayMs")
        onTriggered: FinderAppearance.requestDocument(root.fileUrl, root, root.revision)
    }

    Rectangle {
        anchors.fill: parent
        color: root.sheet ? FinderAppearance.palette["finder.document.paper"] : root.theme.content
        radius: FinderAppearance.metric("finder.grid.selectionRadius")
        border.color: root.theme.separator
        border.width: FinderAppearance.metric("finder.stroke")
        visible: !!root.document.format
    }

    ScrollView {
        id: scroller
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: footer.visible ? footer.top : parent.bottom
        anchors.margins: root.inset
        visible: !!root.document.format
        clip: true
        contentWidth: root.sheet ? Math.max(availableWidth, editor.implicitWidth) : availableWidth

        TextArea {
            id: editor
            objectName: "documentPreviewText"
            padding: 0
            readOnly: true
            selectByMouse: true
            textFormat: root.sheet ? TextEdit.RichText : TextEdit.PlainText
            wrapMode: root.sheet ? TextEdit.NoWrap : TextEdit.WrapAnywhere
            color: root.sheet ? FinderAppearance.palette["finder.document.ink"] : root.theme.text
            font.pixelSize: FinderAppearance.metric("finder.type.body")
            font.family: root.sheet ? Qt.application.font.family : "Consolas"
            text: root.sheet
                ? "<table border='" + root.stroke + "' cellspacing='0' cellpadding='" + root.cellPadding
                    + "' style='border-color:" + root.grid + "'>" + (root.document.body || "") + "</table>"
                : root.document.body || ""
            background: null
        }
    }
    Label {
        id: footer
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: root.inset
        text: root.statusText
        visible: text.length > 0
        color: root.sheet ? FinderAppearance.palette["finder.document.ink"] : root.theme.secondaryText
        font.pixelSize: FinderAppearance.metric("finder.type.caption")
        elide: Text.ElideRight
    }
}
