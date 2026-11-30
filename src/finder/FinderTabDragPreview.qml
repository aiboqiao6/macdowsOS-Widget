import QtQuick 6.5
import QtQuick.Effects 6.5
import QtQuick.Window 6.5

Window {
    id: preview
    required property var tab
    required property var nativeShell
    required property FinderTheme theme
    required property size sourceSize
    required property real sourceSidebarWidth
    required property size labelSize
    required property real layoutWidth

    property point anchorPoint
    property bool miniature: false
    property bool returning: false
    property real blend: miniature ? 1 : 0
    readonly property real displayedBlend: returning ? 0 : blend
    readonly property int transitionDuration: 150
    readonly property int shadowPadding: 12
    readonly property real miniatureWidth: Math.max(1, Math.round(Math.min(layoutWidth * 0.75, 225)))
    readonly property real miniatureScale: miniatureWidth / Math.max(1, sourceSize.width)
    readonly property real miniatureHeight: sourceSize.height * miniatureScale

    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
        | Qt.WindowTransparentForInput | Qt.WindowDoesNotAcceptFocus | Qt.NoDropShadowWindowHint
    color: "transparent"
    width: Math.ceil(Math.max(labelSize.width, miniatureWidth)) + 2 * shadowPadding
    height: Math.ceil(Math.max(labelSize.height, miniatureHeight)) + 2 * shadowPadding
    x: Math.round(anchorPoint.x - width / 2)
    y: Math.round(anchorPoint.y - height / 2)

    function returnTo(point) {
        if (!visible || !FinderAppearance.motion) {
            destroy()
            return
        }
        returning = true
        returnMotion.from = anchorPoint
        returnMotion.to = point
        returnMotion.start()
    }

    PropertyAnimation {
        id: returnMotion
        target: preview
        property: "anchorPoint"
        duration: preview.transitionDuration
        easing.type: Easing.Linear
        onFinished: preview.destroy()
    }
    Behavior on blend {
        enabled: FinderAppearance.motion && preview.visible
        NumberAnimation { duration: preview.transitionDuration; easing.type: Easing.Linear }
    }

    Item {
        anchors.centerIn: parent
        width: preview.labelSize.width + (preview.miniatureWidth - preview.labelSize.width) * preview.displayedBlend
        height: preview.labelSize.height + (preview.miniatureHeight - preview.labelSize.height) * preview.displayedBlend
        layer.enabled: true
        layer.effect: MultiEffect {
            shadowEnabled: true
            shadowColor: Qt.rgba(0, 0, 0, 0.8)
            blurMax: 5
            shadowBlur: 1
            shadowHorizontalOffset: 0
            shadowVerticalOffset: 1
        }

        Rectangle {
            anchors.fill: parent
            radius: preview.theme.cornerRadius * preview.miniatureScale * preview.displayedBlend
            color: preview.theme.content
        }
        Text {
            anchors.fill: parent
            anchors.leftMargin: FinderAppearance.metric("finder.tabs.labelInset")
            anchors.rightMargin: FinderAppearance.metric("finder.tabs.closeWidth")
            opacity: 1 - preview.displayedBlend
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignHCenter
            text: preview.tab ? preview.tab.label : ""
            font.pixelSize: FinderAppearance.metric("finder.type.small")
            color: preview.theme.text
            elide: Text.ElideMiddle
        }
        Loader {
            active: preview.tab !== null && !preview.returning && (preview.miniature || preview.displayedBlend > 0)
            anchors.centerIn: parent
            width: preview.miniatureWidth
            height: preview.miniatureHeight
            opacity: preview.displayedBlend
            sourceComponent: FinderTabThumbnail {
                tab: preview.tab
                nativeShell: preview.nativeShell
                theme: preview.theme
                sourceSize: preview.sourceSize
                sourceSidebarWidth: preview.sourceSidebarWidth
            }
        }
    }
}
