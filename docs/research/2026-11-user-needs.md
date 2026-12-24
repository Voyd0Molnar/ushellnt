# Czego brakuje użytkownikom — research, listopad 2026

Cel: sprawdzić, na co ludzie narzekają w pasku zadań Windows i w jego
zamiennikach, oraz co chwalą w shellach linuksowych, żeby ustawić priorytety
µShellNT.

**Metoda i ograniczenia.** Reddit i X są zablokowane dla moich narzędzi, więc
głównym źródłem są **najbardziej popierane zgłoszenia (sortowanie po 👍) na
GitHubie konkurencji** — Seelen UI, YASB, Zebar, ExplorerPatcher, Windhawk
mods, Cairo Shell, Noctalia — plus wątki na Hacker News, ElevenForum i
artykuły prasowe. Zgłoszenia na GitHubie to głos zaangażowanych użytkowników,
nie całego rynku; liczby reakcji są małe (kilka–kilkadziesiąt), więc liczy się
to, że **te same tematy powtarzają się u wszystkich**.

## Najważniejsze wnioski

1. **Tray to problem numer jeden u każdego zamiennika.** Najwyżej oceniane
   zgłoszenie w Seelen UI to „Where is the system tray?”, w YASB „System Tray
   Icons”, w Zebar „System tray provider”, a w Windhawk mods „System Tray on
   all monitors”. Kto zrobi tray dobrze, ma przewagę nad wszystkimi.
2. **Wiele monitorów jest źle obsłużone wszędzie**: zegar i tray tylko na
   głównym ekranie, okna ze wszystkich monitorów na każdym pasku, brak
   osobnych ustawień na monitor.
3. **Windows w 2026 nadrobił część braków**: pasek zadań da się znowu
   przenieść na górę i boki (26H2, bez przeciągania), a Widżety przestały
   domyślnie pokazywać kanał MSN. Sama pozycja paska nie jest już argumentem.
4. **Narzędzia, które łatają Explorera, psują się po aktualizacjach i są
   flagowane przez antywirusy** (ExplorerPatcher: „HackTool:Win64”). Podejście
   „ring 3, bez wstrzykiwania” to realna przewaga, nie tylko hasło.
5. **Konfiguracja w plikach odstrasza zwykłych użytkowników, a jej brak
   odstrasza zaawansowanych.** Potrzebne jest jedno i drugie naraz.

## Szczegóły według tematów

### Tray (zasobnik systemowy)

| Źródło | Zgłoszenie |
|---|---|
| Seelen UI #1037 (najwyżej) | Where is the system tray? |
| Seelen UI #1223, #177 | Przycisk traya zepsuty; wiele pozycji „Unlabelled Tray Icon” |
| Seelen UI #422, #930 | Przypinanie wybranych ikon traya, także do górnego panelu |
| YASB #30 (najwyżej) | System Tray Icons |
| YASB #548 | Miganie ikony przy nowej wiadomości (np. WeChat) |
| YASB #360 | Tray w wyskakującym okienku |
| Zebar #57 (najwyżej) | System tray provider |
| Windhawk mods #1761 (najwyżej) | Tray na wszystkich monitorach |
| Windhawk mods #1532 | Ukryty tray, który pojawia się po najechaniu |
| Noctalia | Obsługa starszych (legacy) ikon traya |

**Dla nas:** tray przesuwamy z etapu 0.8 na **0.3**, a prototyp hostowania
traya robimy **na samym początku**, bo to największe ryzyko techniczne.
Funkcje: przypinanie wybranych ikon, reszta w popoverze, miganie i liczniki,
tray na każdym monitorze, poprawne nazwy ikon.

### Wiele monitorów

- „I just want the clock on all monitors” i „no clock on multiple screens” —
  dwa osobne komentarze wśród najbardziej komentowanych w wątku HN o pasku
  Windows 11 (497 punktów); ElevenClock powstał głównie po to.
- Cairo #203: na każdym monitorze tylko jego programy.
- Seelen #192: dock z oknami tylko z bieżącego pulpitu i monitora.
- Windhawk mods #2200, #170: osobne ustawienia i auto-ukrywanie paska na
  drugim monitorze.
- Zebar #72: wysokość paska nie skaluje się z DPI monitora.

**Dla nas:** od **0.1** osobny bar na każdy monitor z własnym układem,
filtr „tylko okna z tego monitora”, poprawne DPI per monitor w testach.

### Grupowanie, etykiety, klasyczny pasek

- HN: „My #1 issue with Windows 11 is not being able to un-group my taskbar
  items” — Microsoft dodał „Never combine” dopiero później.
- Windhawk mods #203: etykiety, ale z wykluczeniem wybranych aplikacji.
- Cairo #381, #536, #757: ukrywanie etykiet, przesuwanie programów, łączenie
  szybkiego uruchamiania z otwartymi oknami.

**Dla nas:** dock potrzebuje **trybu paska zadań** (okna osobno, z tytułami)
obok trybu docka — wielu użytkowników chce produktywności, nie macOS.

### Pulpity wirtualne i menedżery okien kafelkowych

- YASB #22: widżet zwykłych pulpitów wirtualnych Windows.
- Windhawk mods #311, #889: informacja o pulpicie na pasku, kolejność okien.
- YASB #45, #70, #1050, #1156, Zebar #172: integracja z GlazeWM, komorebi,
  LeopardWM.
- YASB #42: komorebi nie uwzględnia wysokości paska — okna na niego wchodzą.

**Dla nas:** interfejs `workspaces/1` z dostawcami: pulpity Windows, GlazeWM,
komorebi. Rezerwacja krawędzi przez AppBar rozwiązuje nachodzenie okien.
Uwaga: Windows nie ma stabilnego publicznego API do przełączania pulpitów
(wewnętrzne interfejsy COM zmieniają się między wersjami) — to musi być
osobny, łatwy do aktualizacji dostawca.

### Dźwięk i szybkie ustawienia

- Seelen #237, #263: mikser głośności per aplikacja, głośność kółkiem myszy.
- Zebar #127, #179: dostawca głośności, stan wyciszenia.
- HN: zmiana głośności w Windows 11 to 3 kliknięcia zamiast 2.
- Seelen #329, Noctalia: więcej opcji w szybkich ustawieniach, własne karty.

**Dla nas:** mikser per aplikacja i przełączanie urządzenia wyjściowego w
widżecie dźwięku, kółko myszy na każdym widżecie z wartością (głośność,
jasność), Centrum sterowania z kartami-wtyczkami.

### Kalendarz i powiadomienia

- Windows 11 usunął wydarzenia z wysuwanego kalendarza — długo krytykowane.
- Seelen #857, #1210 (kilka duplikatów): tydzień od poniedziałku.
- Noctalia: subskrypcja kalendarzy ICS/webcal.
- Seelen #1302: powiadomienia o zadaniach w tle; Noctalia: historia
  powiadomień.

**Dla nas:** kalendarz z wydarzeniami i ICS, pierwszy dzień tygodnia z
ustawień regionalnych (dla Polski poniedziałek). Dostęp do powiadomień
Windows wymaga tożsamości pakietu (MSIX/sparse package) — trzeba to
zaplanować przy instalatorze.

### Stabilność, aktualizacje Windows, antywirusy

- ExplorerPatcher: większość najwyżej ocenianych zgłoszeń to awarie po
  konkretnych aktualizacjach (KB5029263, KB5035853, build 26xxx.8474) i
  fałszywe alarmy Defendera.
- YASB #687, #572: widżet pogody wywraca cały program (ValueError).
- Seelen #1081: bardzo wysokie zużycie RAM; #138: najechanie na pasek psuje
  odtwarzanie YouTube; #1304: pasek tytułu Tauri wyskakuje na pasku.
- Zebar #135, #252, #98: pasek nie jest na wierzchu, artefakty WebView, nie
  uruchamia się na Windows 11.

**Dla nas:** to potwierdza architekturę — izolacja dostawców, kafelek błędu
zamiast awarii, brak WebView, brak wstrzykiwania do Explorera, podpisane
pliki. Do testów: wybudzanie ze snu, zmiana DPI, z-order, pełny ekran.

### Konfiguracja i motywy

- YASB #874: „Simplify config structure”; ciche przejście na domyślną
  konfigurację przy błędzie w YAML.
- Rainmeter: znany jako potężny, ale wymagający pisania skórek.
- Noctalia: prośba o „prosty tryb” konfiguracji widżetów.
- Seelen #864: import i eksport ustawień motywu; #412: blokada
  przeciągania elementów (przypadkowe przesunięcia).

**Dla nas:** wszystko da się ustawić w GUI, a pod spodem jest czytelny plik
z przeładowaniem na żywo. Błąd w pliku pokazujemy, a nie ignorujemy.
Import i eksport układów i motywów, przełącznik „zablokuj układ”.

### Szum i reklamy w Windows

- Reklamy w sekcji „Polecane” menu Start, kanał MSN w Widżetach (wyłączony
  domyślnie dopiero w 2026), skrót do testu prędkości w Bing na pasku.
- HN: wyszukiwanie w Start jest wolne i gubi wpisane litery.

**Dla nas:** jasne stanowisko w marketingu: bez reklam, bez kanałów, bez
Binga, bez telemetrii. Paleta poleceń, która jest gotowa na pierwszą
literę.

### Ikony

- HN (2026): „The abysmal state of Windows 11 Taskbar icons” — rozmyte
  ikony od Windows 10.

**Dla nas:** pobieranie ikon w dokładnym rozmiarze w pikselach dla danego DPI
(`IShellItemImageFactory`), nie skalowanie mniejszej. Łatwa, widoczna
przewaga.

### Dystrybucja

- Seelen #321 (drugie najwyżej): wersja ARM64.
- Zebar #37, Cairo #236: winget, Scoop, Chocolatey.

**Dla nas:** kompilacja na ARM64 (laptopy ze Snapdragonem) i wpis w winget
od wersji 1.0.

## Czego uczą shelle linuksowe

Noctalia, Caelestia i inne powłoki na Quickshell są chwalone za to, że
**zastępują kilka osobnych narzędzi jednym spójnym shellem**: bar, launcher,
powiadomienia, OSD, ekran blokady, tapety, schowek — z jedną konfiguracją i
jednym wyglądem. Noctalia wprost pisze, że „non-essential features live in
plugins” — ta sama filozofia co nasza.

Co warto przenieść na Windows:

- **IPC i CLI** do sterowania shellem ze skrótów i skryptów
  (`ushellnt msg dock toggle`).
- **Widżet ze skryptu** — wynik polecenia jako widżet. Najprostsza droga do
  rozszerzeń; prosili o to też użytkownicy Zebar (#75 „Shell / text
  provider”).
- **Paleta kolorów z tapety** dla motywu Liquid.
- **Własne OSD** dla głośności i jasności zamiast systemowych okienek.
- **Przeładowanie konfiguracji na żywo.**

Na Linuksie konkurencja jest mocna i darmowa, więc port na Linuksa to
dodatek, nie rynek docelowy.

## Proponowane zmiany w planie

| Zmiana | Było | Teraz |
|---|---|---|
| Prototyp traya (ryzyko) | 0.8 | przed 0.1 |
| Tray z przypinaniem i popoverem | 0.8 | 0.3 |
| Bar na każdym monitorze, filtr okien per monitor | 0.5 | 0.1 |
| Tryb paska zadań (bez grupowania, z etykietami) | — | 0.3 |
| `workspaces/1` (pulpity Windows, GlazeWM, komorebi) | — | 0.5 |
| Widżet ze skryptu, CLI/IPC | — | 0.3 |
| Mikser per aplikacja, kółko myszy na widżetach | — | 0.3 |
| Kalendarz z wydarzeniami i ICS, tydzień według regionu | 0.3 | 0.3, rozszerzony |
| Ostre ikony dla DPI | — | 0.1 |
| Blokada układu, import/eksport | — | 0.5 |
| ARM64, winget | — | 1.0 |

## Źródła

- [Seelen UI — zgłoszenia według 👍](https://github.com/eythaann/Seelen-UI/issues?q=is%3Aissue%20sort%3Areactions-%2B1-desc)
- [YASB — zgłoszenia według 👍](https://github.com/amnweb/yasb/issues?q=is%3Aissue%20sort%3Areactions-%2B1-desc)
- [Zebar — zgłoszenia według 👍](https://github.com/glzr-io/zebar/issues?q=is%3Aissue%20sort%3Areactions-%2B1-desc)
- [ExplorerPatcher — zgłoszenia według 👍](https://github.com/valinet/ExplorerPatcher/issues?q=is%3Aissue%20sort%3Areactions-%2B1-desc)
- [Windhawk mods — zgłoszenia według 👍](https://github.com/ramensoftware/windhawk-mods/issues?q=is%3Aissue%20sort%3Areactions-%2B1-desc)
- [Cairo Shell — zgłoszenia według 👍](https://github.com/cairoshell/cairoshell/issues?q=is%3Aissue%20sort%3Areactions-%2B1-desc)
- [Noctalia — README](https://github.com/noctalia-dev/noctalia-shell) i [zgłoszenia według 👍](https://github.com/noctalia-dev/noctalia-shell/issues?q=is%3Aissue%20sort%3Areactions-%2B1-desc)
- [HN: The Windows 11 taskbar is an annoying step backward (2022)](https://news.ycombinator.com/item?id=30018763)
- [HN: The abysmal state of Windows 11 Taskbar icons (2026)](https://news.ycombinator.com/item?id=46832411)
- [Windows Latest: pionowy i górny pasek zadań (marzec 2026)](https://www.windowslatest.com/2026/03/21/microsoft-confirms-vertical-and-top-taskbar-update-for-windows-11-shares-first-look/)
- [TechRadar: pasek można przenieść, ale nie przeciągnąć](https://www.techradar.com/computing/windows/windows-11s-taskbar-can-now-be-moved-but-not-by-dragging-heres-why-microsoft-made-that-decision-and-what-to-do-about-it-if-youre-not-happy)
- [Windows Latest: kanał MSN w Widżetach wyłączony domyślnie (maj 2026)](https://www.windowslatest.com/2026/05/03/microsoft-is-finally-turning-off-the-msn-feed-and-ads-in-windows-11-widgets-by-default/)
- [TechRadar: reklamy w menu Start](https://techradar.com/computing/windows/microsoft-targets-another-corner-of-windows-11-with-you-guessed-it-adverts-and-were-getting-a-bit-fed-up-with-this)
- [ElevenForum: zegar na wszystkich monitorach](https://www.elevenforum.com/t/is-there-currently-any-way-to-show-the-clock-on-all-monitors.577/)
- [Microsoft Q&A: brak pionowego paska jako problem użyteczności](https://learn.microsoft.com/en-us/answers/questions/2180191/urgent-complaint-lack-of-vertical-taskbar-placemen)
- [YASB — dokumentacja konfiguracji](https://docs.yasb.dev/latest/configuration.html)
- [It's FOSS: dotfiles Hyprland (Caelestia)](https://itsfoss.com/best-hyprland-dotfiles/)
