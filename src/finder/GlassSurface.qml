import QtQuick 6.5

Rectangle {
    id: root
    property bool highlighted: false
    radius: height / 2
    gradient: Gradient {
        GradientStop { position: 0; color: FinderAppearance.palette[root.highlighted ? "finder.capsuleActiveTop" : "finder.capsuleTop"] }
        GradientStop { position: FinderAppearance.metric("finder.capsuleGradientStop"); color: FinderAppearance.palette[root.highlighted ? "finder.capsuleActiveMiddle" : "finder.capsuleMiddle"] }
        GradientStop { position: 1; color: FinderAppearance.palette[root.highlighted ? "finder.capsuleActiveBottom" : "finder.capsuleBottom"] }
    }
    border.color: FinderAppearance.palette[root.highlighted ? "finder.capsuleActiveRim" : "finder.capsuleRim"]
    border.width: FinderAppearance.metric("finder.stroke")
}
