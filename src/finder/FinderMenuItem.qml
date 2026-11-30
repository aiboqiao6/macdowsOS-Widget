import QtQuick 6.5

QtObject {
    property string text
    property bool separator: false
    property bool enabled: true
    property bool visible: true
    property bool checkable: false
    property bool checked: false

    signal triggered()
}
