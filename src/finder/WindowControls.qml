import QtQuick 6.5

Row {
    id: root
    property bool windowActive: true
    readonly property bool hovered: closeMouse.containsMouse || minimizeMouse.containsMouse || maximizeMouse.containsMouse
    signal minimizeClicked()
    signal maximizeClicked()
    signal closeClicked()
    spacing: FinderAppearance.metric("finder.trafficGap")
    height: FinderAppearance.metric("finder.trafficDiameter")

    component TrafficLight: Rectangle {
        property color activeColor
        property string symbol
        width: FinderAppearance.metric("finder.trafficDiameter")
        height: FinderAppearance.metric("finder.trafficDiameter")
        radius: width / 2
        color: root.windowActive || root.hovered ? activeColor : FinderAppearance.palette["finder.trafficInactive"]
        border.color: Qt.darker(color, FinderAppearance.metric("finder.trafficBorderFactor"))
        LineIcon {
            anchors.centerIn: parent
            width: FinderAppearance.metric("finder.trafficGlyph")
            height: FinderAppearance.metric("finder.trafficGlyph")
            name: parent.symbol
            color: FinderAppearance.palette["finder.trafficGlyphInk"]
            opacity: root.hovered ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: FinderAppearance.motion ? FinderAppearance.metric("finder.trafficHoverMs") : 0 } }
        }
    }
    TrafficLight {
        activeColor: FinderAppearance.palette["finder.trafficClose"]
        symbol: "close"
        MouseArea { id: closeMouse; anchors.fill: parent; hoverEnabled: true; onClicked: root.closeClicked() }
    }
    TrafficLight {
        activeColor: FinderAppearance.palette["finder.trafficMinimize"]
        symbol: "minus"
        MouseArea { id: minimizeMouse; anchors.fill: parent; hoverEnabled: true; onClicked: root.minimizeClicked() }
    }
    TrafficLight {
        activeColor: FinderAppearance.palette["finder.trafficZoom"]
        symbol: "expand"
        MouseArea { id: maximizeMouse; anchors.fill: parent; hoverEnabled: true; onClicked: root.maximizeClicked() }
    }
}

