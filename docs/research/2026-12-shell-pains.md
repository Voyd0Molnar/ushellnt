# Co boli w shellach Windows, macOS i KDE, także estetycznie (2026-12-11)

Przegląd forów (Microsoft Tech Community i Q&A, Apple Community, MacRumors,
KDE Discuss i bugs.kde.org, Hacker News), prasy technicznej i list
popularnych modów. Uwaga: wyszukiwarka nie zwróciła wątków z samego
Reddita, a wiele źródeł to blogi i serwisy pod SEO. To anegdoty, nie
statystyka. Liczby użytkowników modów pochodzą z jednej strony. Daty
w części źródeł są niespójne.

## Windows 11

### Funkcje
- **Zablokowany pasek zadań.** Przez lata nie dało się go przenieść na
  górę ani na bok. Microsoft przywraca to dopiero w 2026 roku (build
  26300.8493, potem Release Preview). Menu Start nadal nie ma swobodnego
  rozmiaru, wyszukiwanie idzie przez Binga i Edge, a wyników z sieci nie da
  się wyłączyć zwykłym ustawieniem.
- **Reklamy i Copilot w Starcie.** W sekcji „Polecane” są promowane
  aplikacje, włączone domyślnie. Microsoft w 2026 roku obiecuje „cichszy
  system”, ale jednego przełącznika „bez promocji” wciąż nie ma.
- **Wiele monitorów.** Pełny zasobnik (ikony, kalendarz) jest tylko na
  głównym ekranie. Zegar na pozostałych daje dopiero ElevenClock, a
  „pasek na wszystkich ekranach” powiela wszystkie przyciski.
- **Grupowanie.** Zniknęła opcja „zminimalizuj lub przywróć całą grupę”, a
  Shift+PPM robi teraz coś innego. Mod „Disable grouping” jest wśród
  najpopularniejszych.
- **Powolność.** Menu po kliknięciu prawym przyciskiem w pasek albo w
  Eksploratorze otwiera się po 2–3 sekundach. Wytnij, kopiuj i wklej
  schowano pod „Pokaż więcej opcji”. Eksplorator przestaje reagować na
  kliknięcia, a wątek „Explorer pcha power userów na Linuksa” jest z
  marca 2026.

### Wygląd
- **Dwa systemy w jednym.** Panel sterowania, właściwości dźwięku i
  systemu oraz drukarki to wciąż stare okna. Bywają w nich zdublowane
  przyciski, które otwierają stare dialogi, i odesłania do funkcji, których
  już nie ma (pasek Charms z Windows 8). Microsoft obiecuje modernizację
  przez WinUI 3, ale bez terminu.
- **Ciemny motyw, który oślepia.** Eksplorator w trybie ciemnym błyska na
  biało przy otwieraniu, nowych kartach i dialogach kopiowania. To trwa od
  2023 roku i wróciło w aktualizacji KB5070311, która miała właśnie
  ujednolicić tryb ciemny.
- **Co ludzie instalują, żeby było ładniej** (Windhawk). Najczęściej
  wymieniane mody to:
  - Taskbar Styler (podobno około 680 tys. użytkowników),
  - wysokość paska i rozmiar ikon (około 270 tys.),
  - animacja docka w stylu macOS (około 240 tys.),
  - podpisy na przyciskach,
  - głośność kółkiem myszy nad paskiem,
  - własny zegar,
  - Win32 UI Modernizer (ciemny motyw i zaokrąglenia w starych dialogach).

  Ludzie chcą więc wybrać kształt, rozmiar i animację, a nie dostać jeden
  wygląd.

## macOS (Tahoe, 27 w becie)

### Funkcje
- **Notch.** Ikony paska menu, które się nie mieszczą, znikają pod
  notchem. Nie ma przycisku przepełnienia ani żadnego sygnału, że coś
  zniknęło. Stąd popularność Bartendera, Ice i Hidden Bar. Ice wygląda na
  porzucony, są jego forki (Thaw, IceMelt). Po podłączeniu monitora
  odstępy między ikonami się rozjeżdżają.
- **Okna.** Stage Manager przyjęto chłodno: minimalizuje okna przy kilku
  naraz, a na małym ekranie zasłania. Wbudowany tiling (od Sequoia) ma
  błędy, a jego skrótów nie da się wyłączyć. Reddit poleca Rectangle i
  Magnet do przyciągania okien, a AeroSpace i yabai do kafelkowania.
- **SketchyBar.** Ludzie wymieniają nim cały pasek menu, żeby nim
  sterować skryptami i konfiguracją.

### Wygląd
- **Liquid Glass.** Przezroczysty Dock traci kolory, po których rozpoznaje
  się aplikacje, a i tak zasłania to, co pod nim („najgorsze z obu
  światów”). Pasek menu bywa nieczytelny na jasnych i pstrokatych
  tapetach. MacRumors podsumowuje, że szkło wygląda dobrze tylko wtedy, gdy
  ma pod sobą coś do załamania. Ratunkiem jest „zmniejsz przezroczystość”
  z ustawień dostępności. Apple w wersji 27 łagodzi Liquid Glass.
- **„Squircle jail”.** Ikona, która nie mieści się w zaokrąglonym
  kwadracie, ląduje na szarym kafelku. Krytycy (512 Pixels, Rogue Amoeba,
  Gruber) piszą o utracie charakteru i czytelności: zostaje sam kolor, a
  kształtu nie widać. Wersja 27 tego nie poprawia. Ikony „clear” i
  „tinted” są oceniane jako nieczytelne.

## KDE Plasma i Linux

### Funkcje
- **Wiele monitorów to największy ból.** Panele po restarcie lądują na
  złym ekranie albo się zamieniają (bugi 484366, 488732). Układ monitorów
  nie zapisuje się na Waylandzie, a po odłączeniu jednego reszta się
  przetasowuje. Rozmiary paneli resetują się, gdy monitor zaśnie (bug
  487968).
- **Stabilność.** Na Waylandzie z NVIDIA zawieszał się panel z
  auto-hide lub „unikaj okien”, a razem z nim menu.
- **Skalowanie ułamkowe.** Aplikacje przez XWayland (Electron, stare
  programy) są rozmyte, a ikony SVG w zasobniku bywają nieostre przy 167 %.
  Plasma radzi sobie z tym najlepiej z dużych środowisk.

### Wygląd
- **Breeze uchodzi za przestarzały.** Na KDE Discuss toczy się długi wątek
  „czy KDE potrzebuje zawodowych projektantów”. Zarzuty to złe marginesy,
  zły rozmiar i krój czcionki oraz cztery systemy wyglądu aplikacji naraz.
  KDE odpowiada silnikiem Union (CSS, jeden styl dla QtWidgets i QtQuick,
  od 6.8 jako opcja), ale na początek kopiuje nim Breeze jeden do
  jednego, więc niespójności to nie rozwiąże.
- **GNOME** chwalą za spójność aplikacji, a krytykują za brak opcji i
  głuchotę na krytykę projektu.
- **Ricing** (r/unixporn) przesuwa się z Waybara na Quickshell (QML!).
  Popularne są paski typu dynamic island, wyglądy HUD i kolory z tapety.
  Zamiast zrzutów ekranu ludzie dzielą się gotowymi zestawami
  konfiguracji.

## Szkło a czytelność (ogólnie)

Wymóg kontrastu WCAG 1.4.3 (4,5:1 dla tekstu) zakłada mierzalne tło, a
przezroczysty panel go nie ma. Projektanci zalecają kilka rzeczy:
- zabarwienie lub półprzezroczyste wypełnienie pod tekstem,
- większy i grubszy tekst,
- sprawdzanie najjaśniejszego i najciemniejszego miejsca tła,
- uszanowanie systemowych ustawień „zmniejsz przezroczystość” i
  „zwiększ kontrast”,
- brak szkła pod gęstą treścią (tabele, formularze, długi tekst).

## Co z tego dla uShellNT

Już to mamy (warto mówić o tym głośno):
- tekst czytelny (4,5:1) na każdej tapecie,
- przestrzeganie systemowej przezroczystości, wysokiego kontrastu i
  animacji,
- dock na każdym ekranie,
- tryb paska zadań z rozgrupowanymi oknami i podpisami,
- akcent z tapety,
- presety, czyli wybór wyglądu jednym kliknięciem, łącznie z kształtem
  paska (cały, wyspy).

Do roadmapy (propozycje):
1. **Panele przypięte do konkretnego monitora**, rozpoznawanego po
   nazwie, modelu i numerze seryjnym, a nie po kolejności. Po odłączeniu
   i ponownym podłączeniu wszystko wraca na miejsce. To bije w
   największy ból KDE i Windowsa. Test: zamiana ekranów w konfiguracji
   offscreen.
2. **Pełny zasobnik, zegar i kalendarz na każdym ekranie.** Wprost w
   README jako przewaga nad Windows 11.
3. **Przepełnienie zamiast znikania.** Widżet, który się nie mieści,
   trafia do menu „»”, nigdy pod notch ani poza krawędź. Plus
   ostrzeżenie w trybie edycji.
4. **Szybkość jako cecha.** Każde menu otwiera się w mniej niż 100 ms,
   mierzone w teście. Dopisać do „Lightness shown with numbers”.
5. **Akcje na grupie okien:** zminimalizuj, przywróć lub zamknij
   wszystkie okna aplikacji z menu przycisku.
6. **Szkło, które się broni.** Automatyczne przejście na „solid”, gdy
   kontrastu nie da się utrzymać. Dock nie odbiera ikonom koloru.
   Tryb „ikony nienaruszone”: żadnego wymuszonego kształtu ani szarego
   kafelka.
7. **Bez reklam, bez sieci bez pytania.** Wyszukiwanie w palecie nigdy nie
   idzie do internetu. Wpisać do manifestu projektu.
8. **Jeden styl dla wszystkiego.** Paski, panele i dialogi z jednego
   Theme. Żadnego starego okna w środku ani błysku na biało: panel rysuje
   się od razu w kolorach motywu (test: pierwsza klatka nie jest biała).
9. **Ustawienia jako mody bez modów:** wysokość paska, rozmiar ikon,
   podpisy, głośność kółkiem, animacja powiększania w docku. Wszystko to,
   za co ludzie instalują Windhawk.
10. **Zestawy wyglądu do podzielenia się.** Eksport presetu jako jednego
    pliku z podglądem. Tak dziś dzieli się ricingiem.

## Źródła

Windows:
- [PCWorld](https://www.pcworld.com/article/3230489/windows-11s-new-update-finally-fixes-its-biggest-taskbar-complaint.html)
- [Windows Latest – Win10 vs Win11 taskbar](https://www.windowslatest.com/2026/06/19/sorry-microsoft-windows-10-taskbar-is-still-better-than-windows-11-and-heres-why/)
- [The Register](https://www.theregister.com/os-platforms/2026/07/21/windows-11-start-menu-changes-trickle-into-beta-movable-taskbar-still-mia/5275549)
- [Wikipedia – removed features](https://en.wikipedia.org/wiki/List_of_features_removed_in_Windows_11)
- [Microsoft Q&A – group menu](https://learn.microsoft.com/en-us/answers/questions/4111149/windows-11-taskbar-shift-right-click-context-menu)
- [Tech Community – taskbar menu delay](https://techcommunity.microsoft.com/discussions/windows11/there-is-a-delay-when-the-taskbar-menu-appears-after-right-clicking-an-empty-are/4537177)
- [Tech Community – Explorer and Linux](https://techcommunity.microsoft.com/discussions/windows11/windows-11-explorer-issues-are-seriously-making-power-users-consider-linux/4505677/replies/4505730)
- [ghacks](https://www.ghacks.net/?p=173256)
- [Microsoft Q&A – tray on extended displays](https://learn.microsoft.com/en-us/answers/a/12762213)
- [TechRadar – multi-monitor taskbar](https://www.techradar.com/computing/windows/microsoft-finally-gets-its-act-together-to-make-windows-11s-taskbar-work-fully-across-multiple-monitors)
- [Windows Latest – legacy UI](https://www.windowslatest.com/2026/03/31/microsoft-confirms-windows-11-update-to-modernize-legacy-ui-as-control-panel-and-other-legacy-features-continue-to-live/)
- [WindowsForum – legacy dialogs](https://windowsforum.com/threads/why-windows-11-still-uses-legacy-control-panel-dialogs-sound-printers-system.421748/)
- [Windows Central – less ads 2026](https://www.windowscentral.com/microsoft/windows-11/windows-11-major-improvements-announced-movable-taskbar-less-ads-reduced-copilot-better-performance-2026)
- [TechRadar – Start menu ads](https://www.techradar.com/computing/windows/im-fed-up-with-ads-in-windows-11-but-microsoft-may-introduce-yet-another-one-to-the-start-menu)
- [techonramen – Windhawk mods](https://techonramen.com/best-windhawk-mods/)
- [memstechtips – Windhawk mods](https://memstechtips.com/popular-windhawk-mods-windows-11/)
- [TechRadar – Explorer white flash](https://www.techradar.com/computing/windows/microsoft-just-broke-file-explorer-dark-mode-some-windows-11-users-are-seeing-jarring-white-flashes-when-opening-folders)
- [Windows Central – white flash for 2 years](https://www.windowscentral.com/microsoft/windows-11/microsoft-has-been-trying-to-fix-windows-11s-annoying-white-flash-bug-in-file-explorer-for-over-2-years-has-it-finally-done-it)

macOS:
- [MacRumors – Tahoe review](https://www.macrumors.com/2025/08/01/macos-tahoe-review/)
- [AppleInsider – Tahoe review](https://appleinsider.com/articles/25/09/11/macos-tahoe-review----a-strong-update-just-not-for-the-reasons-you-expect)
- [Apple Community – menu bar glitch](https://discussions.apple.com/thread/256145254)
- [Apple Community – notch](https://discussions.apple.com/thread/255503848)
- [MacRumors forums – menu bar spacing](https://forums.macrumors.com/threads/screen-area-miscalculation-menu-bar-icons-not-centered.2429645/)
- [512 Pixels – Tahoe's icons](https://512pixels.net/2025/11/on-tahoes-terrible-icons/)
- [TidBITS – icons](https://tidbits.com/2025/11/05/tahoes-terrible-icons-another-take/)
- [Rogue Amoeba – Free the icons](https://weblog.rogueamoeba.com/2026/06/26/free-the-icons/)
- [MacStories – macOS 27](https://www.macstories.net/stories/macos-27-the-macstories-review/2/)
- [Wikipedia – Liquid Glass](https://en.wikipedia.org/wiki/Liquid_Glass)
- [MacRumors forums – Stage Manager](https://forums.macrumors.com/threads/stage-manager-whos-using-it.2495971/)
- [MacRumors forums – macOS 27 bugs](https://forums.macrumors.com/threads/lets-compile-our-personal-list-of-bugs-reported-to-score-macos-27-after-28-is-eventually-released.2491304/)
- [BRNSFT – Mac window managers](https://www.brnsft.com/blog/according-to-reddit-the-best-mac-window-managers-in-2026)
- [Ice](https://github.com/jordanbaird/Ice)
- [Thaw](https://github.com/bytepl/Thaw)
- [SketchyBar](https://github.com/felixkratz/sketchybar)

KDE and Linux:
- [KDE bug 484366](https://bugs.kde.org/show_bug.cgi?id=484366)
- [KDE bug 488732](https://bugs.kde.org/show_bug.cgi?id=488732)
- [KDE bug 487968](https://bugs.kde.org/show_bug.cgi?id=487968)
- [KDE Discuss – displays shuffle](https://discuss.kde.org/t/disconnecting-displays-will-cause-the-remaining-displays-to-shuffle-around/31054)
- [NVIDIA forum – Plasma panel stuck](https://forums.developer.nvidia.com/t/kde-plasma-6-1-1-wayland-555-58-02-panel-and-windows-keep-getting-stuck-losing-focus/299021)
- [KDE Discuss – UI looks outdated](https://discuss.kde.org/t/does-kde-need-to-hire-professional-designers-ui-looks-outdated/39966?page=11)
- [KDE blog – Breeze and Union](https://planet.kde.org/akseli-lahtinen-aks-2026-02-28-breeze-qtwidgets-style-changes-to-help-us-prepare-for-union/)
- [Plasma 6.8 Beta 2 and Union](https://www.linuxcompatible.org/story/kde-plasma-68-beta-2-ships-with-union-theming-for-qt-apps-and-kup-backup)
- [HN – Breeze icons](https://news.ycombinator.com/item?id=44922342)
- [Linux Junkies – fractional scaling](https://linuxjunkies.org/guides/fix-fractional-scaling-on-wayland)
- [BetterTrayIcons – blurry SVG](https://github.com/nexaknight/BetterTrayIcons/issues/87)
- [The State of Ricing in 2026](https://daily.dev/posts/the-state-of-ricing-in-2026-nbjg7seqe)
- [GitHub – hyprland-rice](https://github.com/topics/hyprland-rice?l=qml)
- [WebProNews – GNOME to KDE](https://www.webpronews.com/after-years-on-gnome-a-linux-power-user-makes-the-case-for-kde-plasma-and-the-desktop-wars-are-far-from-over/)

Glass and accessibility:
- [Axess Lab](https://axesslab.com/glassmorphism-meets-accessibility-can-frosted-glass-be-inclusive/)
- [Codexical](https://www.codexical.com/posts/2026-04-24-glassmorphism-accessibility)
- [New Target](https://www.newtarget.com/web-insights-blog/glassmorphism/)
