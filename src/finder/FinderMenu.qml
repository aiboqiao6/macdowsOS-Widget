import QtQuick 6.5

QtObject {
    id: root
    default property list<QtObject> entries

    signal aboutToShow()

    function popup(anchor) {
        aboutToShow()
        const items = []
        for (let i = 0; i < entries.length; ++i) {
            const entry = entries[i]
            items.push({ text: entry.text, separator: entry.separator,
                         enabled: entry.enabled, checkable: entry.checkable,
                         checked: entry.checked, visible: entry.visible })
        }
        FinderAppearance.openMenu(anchor, items, root)
    }

    function activate(index) {
        if (index >= 0 && index < entries.length && entries[index].enabled
                && !entries[index].separator)
            entries[index].triggered()
    }
}
