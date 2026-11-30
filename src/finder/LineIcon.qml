import QtQuick 6.5

Item {
    id: root

    property string name: ""
    property color color: FinderAppearance.palette["finder.controlInk"]
    implicitWidth: FinderAppearance.metric("finder.iconDefaultSize")
    implicitHeight: FinderAppearance.metric("finder.iconDefaultSize")

    Image {
        anchors.fill: parent
        source: root.name ? "image://finder-glyphs/" + String(root.color).slice(1) + "/" + root.name : ""
        fillMode: Image.PreserveAspectFit
        mipmap: true
    }
}
