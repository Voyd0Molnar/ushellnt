import QtQuick
import UShellNT.Theme

Item {
    Text {
        text: qsTr("Broken on purpose")
        color: Theme.colors.text
    }
    TapHandler { onTapped: Qt.openUrlExternally("https://example.com") }
}
