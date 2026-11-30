import QtQuick 6.5
import QtQuick.Controls 6.5
import QtQuick.Layouts 6.5
import QtQuick.Window 6.5
import macdowsOS.Locations 1.0

Window {
    id: root
    objectName: "quickLookWindow"
    required property var theme
    property url fileUrl
    property string fileName
    property string iconSource
    readonly property int windowCornerRadius: theme.cornerRadius
    readonly property int sidebarWidth: 0
    title: fileName
    color: "transparent"
    flags: Qt.Tool | Qt.FramelessWindowHint
    readonly property rect screenArea: transientParent && transientParent.workArea.width > 0
        ? transientParent.workArea : FinderAppearance.availableScreenArea(transientParent)
    onScreenAreaChanged: if (visible) Qt.callLater(root.fitToContent)
    readonly property real inset: FinderAppearance.metric("finder.preview.inset")
    readonly property real gap: FinderAppearance.metric("finder.preview.gap")
    readonly property real usableFraction: FinderAppearance.metric("finder.quickLook.screenFraction")
    readonly property real maximumOpenWidth: Math.floor(screenArea.width * usableFraction)
    readonly property real maximumOpenHeight: Math.floor(screenArea.height * usableFraction)
    minimumWidth: Math.min(maximumOpenWidth, closeButton.implicitWidth + openButton.implicitWidth
                           + FinderAppearance.metric("finder.toolbar.minimumTitleWidth") + 2 * (inset + gap))
    minimumHeight: Math.min(maximumOpenHeight, header.implicitHeight + 2 * (inset + gap)
                            + FinderAppearance.metric("finder.preview.iconSize"))

    NativeShellBackend { id: native }

    function showFile(path, name, icon) {
        fileUrl = path
        fileName = name
        iconSource = icon
        fitToContent()
        show()
        native.attachWindow(root)
        requestActivate()
    }

    function fitToContent() {
        var bodyWidth = documentView.document.format ? documentView.implicitWidth : photo.implicitWidth
        var bodyHeight = documentView.document.format ? documentView.implicitHeight : photo.implicitHeight
        var hasContent = !!documentView.document.format || photo.status === Image.Ready
        var preferredWidth = hasContent ? Math.max(header.implicitWidth, bodyWidth) + 2 * inset : transientParent.width
        var preferredHeight = hasContent ? bodyHeight + header.height + 2 * (inset + gap) : transientParent.height
        width = Math.max(minimumWidth, Math.min(maximumOpenWidth, Math.ceil(preferredWidth)))
        height = Math.max(minimumHeight, Math.min(maximumOpenHeight, Math.ceil(preferredHeight)))
        x = Math.max(screenArea.x, Math.min(screenArea.x + screenArea.width - width,
                    Math.round(transientParent.x + (transientParent.width - width) / 2)))
        y = Math.max(screenArea.y, Math.min(screenArea.y + screenArea.height - height,
                    Math.round(transientParent.y + (transientParent.height - height) / 2)))
    }

    Shortcut { sequence: "Space"; enabled: root.active && root.visible; onActivated: root.close() }
    Shortcut { sequence: "Escape"; enabled: root.active && root.visible; onActivated: root.close() }
    Shortcut { sequence: "Ctrl+W"; enabled: root.active && root.visible; onActivated: root.close() }

    Rectangle {
        anchors.fill: parent
        radius: root.windowCornerRadius
        border.width: FinderAppearance.metric("finder.stroke")
        border.color: root.theme.separator
        color: root.theme.window

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: root.inset
            spacing: root.gap

            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(header.implicitHeight, FinderAppearance.metric("finder.toolbar.capsuleHeight"))
                DragHandler { target: null; onActiveChanged: if (active) root.startSystemMove() }
                RowLayout {
                    id: header
                    anchors.fill: parent
                    spacing: root.gap
                    FinderButton {
                        id: closeButton
                        iconName: "close"
                        tooltip: "关闭快速查看"
                        onClicked: root.close()
                    }
                    Label {
                        Layout.fillWidth: true
                        color: root.theme.text
                        text: root.fileName
                        elide: Text.ElideMiddle
                        font.pixelSize: FinderAppearance.metric("finder.type.previewTitle")
                        font.weight: Font.DemiBold
                    }
                    ToolButton {
                        id: openButton
                        text: "通过默认应用打开"
                        font.pixelSize: FinderAppearance.metric("finder.type.body")
                        background: GlassSurface { highlighted: openButton.hovered || openButton.down }
                        contentItem: Text {
                            text: openButton.text
                            color: root.theme.text
                            font: openButton.font
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                        onClicked: Qt.openUrlExternally(root.fileUrl)
                    }
                }
            }
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Image {
                    id: photo
                    anchors.fill: parent
                    source: root.visible && /\.(png|jpe?g|gif|webp|bmp|ico|tiff?)$/i.test(root.fileName) ? root.fileUrl : ""
                    sourceSize.width: FinderAppearance.metric("finder.gallery.rasterSize")
                    sourceSize.height: FinderAppearance.metric("finder.gallery.rasterSize")
                    asynchronous: true
                    autoTransform: true
                    fillMode: Image.PreserveAspectFit
                    onStatusChanged: if (status === Image.Ready && root.visible) root.fitToContent()
                }
                FinderDocumentPreview {
                    id: documentView
                    anchors.fill: parent
                    fileUrl: root.fileUrl
                    fileName: root.fileName
                    theme: root.theme
                    requested: root.visible
                    onDocumentChanged: if (root.visible && document.format) Qt.callLater(root.fitToContent)
                }
                Image {
                    anchors.centerIn: parent
                    width: FinderAppearance.metric("finder.preview.iconSize")
                    height: width
                    source: visible ? root.iconSource : ""
                    fillMode: Image.PreserveAspectFit
                    visible: !documentView.showing && photo.status !== Image.Ready
                }
            }
        }
    }
}
