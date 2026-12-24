import QtQuick
import UShellNT.Theme

Item {
    Text {
        text: qsTr("Broken on purpose")
        color: Theme.colors.text
    }
    function load() {
        const x = new XMLHttpRequest()
        x.open("GET", "https://elsewhere.example.org/")
    }
}
