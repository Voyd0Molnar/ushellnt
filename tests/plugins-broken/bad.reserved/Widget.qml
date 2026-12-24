import QtQuick
import UShellNT.Theme

Item {
    Text {
        text: qsTr("Broken on purpose")
        color: Theme.colors.text
    }
    function short(n) { return n }
}
