import QtQuick 6.5
import QtQuick.Controls 6.5

Column {
    id: root
    required property string title
    property bool expanded: true
    default property alias contents: body.data
    width: parent.width
    Rectangle { width: parent.width; height: FinderAppearance.metric("finder.stroke"); color: FinderAppearance.palette["finder.separator"] }
    Item {
        width: parent.width
        height: FinderAppearance.metric("finder.info.sectionHeight")
        LineIcon { x: FinderAppearance.metric("finder.info.disclosureInset"); anchors.verticalCenter: parent.verticalCenter; width: FinderAppearance.metric("finder.info.disclosureSize"); height: FinderAppearance.metric("finder.info.disclosureSize"); name: root.expanded ? "chevron-down" : "chevron-right"; color: FinderAppearance.palette["finder.secondaryText"] }
        Text { x: FinderAppearance.metric("finder.info.sectionTitleInset"); anchors.verticalCenter: parent.verticalCenter; text: root.title + "："; font.pixelSize: FinderAppearance.metric("finder.type.list"); font.weight: Font.DemiBold; color: FinderAppearance.palette["finder.text"] }
        MouseArea { anchors.fill: parent; onClicked: root.expanded = !root.expanded }
    }
    Column { id: body; x: FinderAppearance.metric("finder.info.sectionBodyInset"); width: parent.width - 2 * FinderAppearance.metric("finder.info.sectionBodyInset"); spacing: FinderAppearance.metric("finder.info.sectionSpacing"); visible: root.expanded }
    Item { width: 1; height: root.expanded ? FinderAppearance.metric("finder.info.sectionBottom") : 0 }
}
