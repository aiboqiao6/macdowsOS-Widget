import QtQuick 6.5

QtObject {
    readonly property color window: { FinderAppearance.dark; return FinderAppearance.color("finder.window") }
    readonly property color sidebar: { FinderAppearance.dark; return FinderAppearance.color("finder.sidebar") }
    readonly property color sidebarGlass: { FinderAppearance.dark; return FinderAppearance.color("finder.sidebarGlass") }
    readonly property color content: { FinderAppearance.dark; return FinderAppearance.color("finder.content") }
    readonly property color stripe: { FinderAppearance.dark; return FinderAppearance.color("finder.stripe") }
    readonly property color separator: { FinderAppearance.dark; return FinderAppearance.color("finder.separator") }
    readonly property color text: { FinderAppearance.dark; return FinderAppearance.color("finder.text") }
    readonly property color secondaryText: { FinderAppearance.dark; return FinderAppearance.color("finder.secondaryText") }
    readonly property color mutedText: { FinderAppearance.dark; return FinderAppearance.color("finder.mutedText") }
    readonly property color accent: { FinderAppearance.dark; return FinderAppearance.color("finder.accent") }
    readonly property color selection: { FinderAppearance.dark; return FinderAppearance.color("finder.selection") }
    readonly property int rowHeight: FinderAppearance.metric("finder.rowHeight")
    readonly property int sidebarRowHeight: FinderAppearance.metric("finder.sidebarRowHeight")
    readonly property int toolbarHeight: FinderAppearance.metric("finder.toolbarHeight")
    readonly property int cornerRadius: FinderAppearance.metric("finder.cornerRadius")
}

