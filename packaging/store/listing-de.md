# Store listing (de-DE)

Text for Partner Center, German. Translated from listing-en.md, which is the
reference: when that changes, change this too. Limits: short description
1000 characters, each feature 200 characters, up to 20 features, up to 7
keywords. UI names follow i18n/ushellnt_de.ts and i18n/glossary-de.md.
Draft - to be read by a native speaker before the first submission.

## Product name

µShellNT

## Short description

Eine schlanke Desktop-Oberfläche für Windows: Dock, Menüleiste, Infobereich
und Widgets auf jedem Monitor, zusammengestellt aus Plugins Ihrer Wahl. Ohne
Werbung, und nichts geht online, solange Sie es nicht einschalten.

## Description

µShellNT ist ein Dock, eine Menüleiste und Widgets für Windows. Es läuft auf
jedem Monitor für sich, und Sie richten sich den Desktop so ein, wie Sie ihn
haben wollen: ohne Werbung, ohne Telemetrie und ohne Eingriffe ins System.

- Aufbau. Unten Ihr eigenes Dock, oben eine Leiste. Uhr, Lautstärke, Akku,
  Wetter, Kalender, Infobereich und App-Schaltflächen lassen sich
  verschieben, hinzufügen und rauswerfen. Und wenn es doch nicht passt,
  machen Sie es rückgängig.

- Vorlagen. Keine Lust, bei null anzufangen? Vorlage aussuchen, ausprobieren
  und den ganzen Desktop auf einmal umstellen.

- Aussehen. Durchsichtig, glänzend oder schlicht, mit Farben aus Ihrem
  Hintergrundbild. Stört der Hintergrund, bleibt der Text lesbar, statt im
  Glaseffekt unterzugehen.

- Suche. Ein Feld für Programme, offene Fenster, Dateien und Einstellungen.
  Gesucht wird nur auf Ihrem Computer.

- Modi. „Nicht stören“ (für eine Stunde oder bis morgen), dazu Modi für
  Filme, Spiele und Präsentationen.

- Plugins. Plugins anderer Entwickler fügen Sie aus einer Datei hinzu. Jedes
  zeigt vor dem Einschalten, worauf es zugreifen will, und Sie sagen Ja oder
  Nein. Nehmen Sie nur solche, denen Sie vertrauen.

µShellNT ist eine ganz normale App ohne Administratorrechte. Systemdateien
rührt es nicht an. Die Windows-Taskleiste blendet es nur aus, wenn Sie das
möchten, und beim Beenden (auch nach einem Absturz) ist sie wieder da. Es
gibt keine Werbung und keine Telemetrie. Ins Internet geht es nur für
Funktionen, die es brauchen, zum Beispiel das Wetter.

Version 1.0 haben wir hauptsächlich unter Windows 11 in einer virtuellen
Maschine getestet, auf Touchscreens, mit Stiften und HDR noch nicht. Falls
etwas schiefgeht, startet Strg+Alt+Umschalt+F11 µShellNT nur mit den
eingebauten Plugins.

Die Symbole aus dem Infobereich erscheinen auf den Leisten von µShellNT,
Windows-Benachrichtigungen erst, wenn Sie es erlauben. Mit Windows startet
es nur auf Ihren Wunsch.

µShellNT ist Open Source (MPL 2.0). Den Quellcode finden Sie unter
github.com/Voyd0Molnar/ushellnt

## Features

1. Dock und Menüleiste auf jedem Monitor, jeweils mit eigener Uhr, eigenem Infobereich und eigenen Apps.
2. Angeheftete Apps und offene Fenster an einem Ort, mit Fenstervorschau und Sprunglisten.
3. Taskleistenmodus: Fenster einzeln mit ihren Titeln, wie in der Windows-Taskleiste.
4. Der Infobereich mit angehefteten Symbolen und Überlaufmenü; App-Benachrichtigungen im eigenen Benachrichtigungscenter.
5. Fortschritt beim Herunterladen und Kopieren, Signale und Mediensteuerung auf den App-Schaltflächen, wenn die Oberfläche die Taskleiste ersetzt.
6. Widgets: Uhr und Kalender, Lautstärke, Akku, Netzwerk, Datenträger, CPU und Speicher, Wetter, nächster Termin, KI-Nutzung.
7. Eine Suche nach Programmen, Fenstern, Dateien, Einstellungen und Befehlen, die nur auf diesem Computer sucht und lernt, was Sie verwenden.
8. Bearbeitungsmodus: Widgets zwischen Leisten verschieben; jede Änderung ist umkehrbar; eine Sperre hält das Layout fest.
9. Vorlagen: ein ganzer Desktop mit einer Auswahl, erst ausprobiert und nur behalten, wenn Sie bestätigen.
10. Modi wie „Nicht stören“ (auch für eine Stunde oder bis morgen), Kino, Spiel und Präsentation.
11. Schnellfenster: Ein Tastenkürzel holt das Fenster einer beliebigen App herein und wieder weg.
12. Designs als Materialien: Glas, das undurchsichtig wird, wenn Text schwer lesbar wäre, Glanz, schlicht.
13. Farbschemata als Dateien, Akzentfarbe aus dem Hintergrundbild, eigene Schriften für Oberfläche und Code.
14. Tastaturbedienung: Win+1…0 für Apps, Navigation in den Leisten, Namen für die Bildschirmsprachausgabe.
15. Plugins aus Dateien Ihrer Wahl, ihre Berechtigungen vorher in klaren Worten angezeigt.
16. Apps holen: Programme mit winget finden, installieren und aktualisieren; die Lizenz jeder App wird zuerst gezeigt.
17. Kioskmodus für Geschäfte, Empfangstheken und Schulen, mit einem Code zum Verlassen.
18. Übersetzt ins Englische, Polnische, Deutsche, Dänische und Russische.
19. Schlank: keine Telemetrie, keine Werbung, nichts online, solange Sie es nicht einschalten.

## Keywords

Dock, Taskleiste, Menüleiste, Desktop-Oberfläche, Widgets, Infobereich, Anpassung

## What's new in 1.0

Die erste Version im Microsoft Store: Dock und Menüleiste auf jedem Monitor,
Infobereich und Benachrichtigungen, Widgets, Vorlagen, Modi,
Plugins mit Berechtigungen und „Apps holen“.

## System requirements

- x64: Windows 10 Version 1809 oder neuer, oder Windows 11.
- ARM64: Windows 11.

## What it changes in Windows

- Die Windows-Taskleiste wird nur ausgeblendet, wenn Sie das einschalten;
  sie kehrt zurück, wenn die Oberfläche beendet wird oder abstürzt.
- Sie stellt den Infobereich bereit, damit die Symbole der Apps auf ihren
  Leisten erscheinen; deren Meldungen gehen weiterhin auch an Windows.
- Sie startet mit Windows nur, wenn Sie das einschalten, über die
  Windows-eigene Autostart-Einstellung für Apps, die Sie in den Einstellungen
  wieder ausschalten können.
- Ihre Windows-Benachrichtigungen erscheinen im eigenen Benachrichtigungscenter erst, nachdem
  Sie den Zugriff in Windows erlaubt haben.
- „Als Administrator ausführen“ zeigt jedes Mal die Windows-eigene
  Zustimmungsabfrage (UAC); die Oberfläche fordert selbst nie
  Administratorrechte an.

## Tested on, and support

Support-Kontakt (Partner Center, Eigenschaften): <https://github.com/Voyd0Molnar/ushellnt/issues>.

## Accessibility

Für die Barrierefreiheits-Angabe in Partner Center (Eigenschaften): „This
product has been tested to meet accessibility guidelines“ erst ankreuzen,
wenn ein Durchlauf mit der Bildschirmsprachausgabe und nur der Tastatur in
der VM bestanden ist. Der Text für das Ende der Beschreibung:

µShellNT lässt sich ganz mit der Tastatur bedienen: Win+1…0 öffnen Ihre
Apps, die Suche öffnet sich mit Alt+Leertaste, und
während die Shell die Taskleiste ersetzt, bringen Win+T und Win+B die
Tastatur in die Leisten. Jedes Bedienelement hat einen Namen für
Bildschirmsprachausgaben wie die Windows-Sprachausgabe. Die Shell folgt den
Kontrastdesigns von Windows, der Textgröße und den Einstellungen für
Animationen und Transparenz.
