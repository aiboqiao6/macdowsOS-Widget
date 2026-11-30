import QtQuick 6.5
import QtQuick.Controls 6.5

AbstractButton {
    id: root
    property string iconName: ""
    property string tooltip: ""
    property bool capsule: true
    property int iconSize: FinderAppearance.metric("finder.controlIcon")
    implicitWidth: FinderAppearance.metric("finder.controlSize")
    implicitHeight: FinderAppearance.metric("finder.controlSize")
    hoverEnabled: true
    opacity: enabled ? 1 : FinderAppearance.metric("finder.disabledOpacity")
    background: Item {
        GlassSurface {
            anchors.fill: parent
            visible: root.capsule
            highlighted: root.checked || root.down || root.hovered
        }
        Rectangle {
            anchors.fill: parent
            visible: !root.capsule && (root.hovered || root.checked || root.down)
            radius: height / 2
            color: FinderAppearance.palette[root.checked || root.down ? "finder.controlSelected" : "finder.controlHover"]
        }
    }
    contentItem: Item {
        LineIcon { anchors.centerIn: parent; width: root.iconSize; height: root.iconSize; name: root.iconName; color: FinderAppearance.palette["finder.controlInk"] }
    }
    ToolTip.visible: hovered && tooltip.length > 0
    ToolTip.delay: FinderAppearance.metric("finder.tooltipDelayMs")
    ToolTip.text: tooltip
    Accessible.name: tooltip
}

