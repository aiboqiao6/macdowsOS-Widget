import QtQuick 6.5
import QtQuick.Effects 6.5

Item {
    id: root

    property string name: ""
    property color color: FinderAppearance.palette["finder.controlInk"]
    implicitWidth: FinderAppearance.metric("finder.iconDefaultSize")
    implicitHeight: FinderAppearance.metric("finder.iconDefaultSize")

    Image {
        anchors.fill: parent
        source: root.name ? "qrc:/finder-glyphs/" + root.name + ".png" : ""
        fillMode: Image.PreserveAspectFit
        mipmap: true
        layer.enabled: root.name !== ""
        layer.effect: MultiEffect { colorization: 1; colorizationColor: root.color }
    }
}
