# Czym wygrać z lumabar i Seelen UI (2026-12-03)

Sprawdzenie pomysłów z burzy mózgów: co Windows już robi sam, co da się
zrobić technicznie i co konkurenci już mają. Uwaga: o lumabar piszą głównie
jego własne strony i katalogi, niezależnych recenzji brak.

## Co mają konkurenci

| | lumabar | Seelen UI |
|---|---|---|
| Technologia | nie podaje (wcześniej: Tauri) | Rust + Tauri (WebView2) |
| Cena | 5,99 $ jednorazowo (cena katalogowa 15,99 $) | darmowy, open source |
| Widżety | „100+”: AI usage, finanse (Stripe…), dev (GitHub, Linear), kalendarze, system | media, zegar i kalendarz, monitor systemu, Wi-Fi, Bluetooth |
| Mocne strony | automatyzacje (widżet wyzwala widżet), szkło z refrakcją, profile (od 1.2.26) | kafelkowanie (4 układy), launcher w stylu Rofi, Alt+Tab, tapety wideo/HTML, centrum powiadomień z DND |
| Zasobnik | nie wspomina | nie wspomina |
| Wtyczki / sklep | brak (widżety przychodzą z aktualizacjami) | brak |
| Wiele monitorów | w opinii użytkownik prosi o pasek na drugim ekranie | tapety per monitor |
| Postęp, plakietki, jump listy | nie wspomina | nie wspomina |
| Wskaźniki mikrofonu/kamery | nie wspomina | nie wspomina |
| Słabe punkty | zamknięty, jeden autor | zgłoszenia wycieków pamięci i „Out of Memory” przy grach (kilka WebView2 naraz); FAQ przyznaje wyciek w długich sesjach |

## Pomysły po sprawdzeniu

### Pamięć położenia okien — SPADA

Windows 11 ma to sam: Ustawienia → System → Ekran → Wiele ekranów →
„Zapamiętaj lokalizacje okien na podstawie połączenia monitora”. Ograniczenia:
tylko okna, które są otwarte; nic po restarcie; zawodzi po uśpieniu (zwłaszcza
DisplayPort, monitor budzący się wolniej niż komputer). Zapisane układy z
ponownym uruchomieniem aplikacji robi za darmo PowerToys Workspaces (ręczne
przechwycenie; okna najpierw się otwierają, potem przeskakują). Do tego
DisplayFusion, PersistentWindows, LayoutKeeper. Mało miejsca na przewagę —
najwyżej później, jako część profili (niżej).

### Wskaźniki mikrofonu / kamery — ZMIANA: to warunek, nie wyróżnik

Windows pokazuje ikonę mikrofonu w zasobniku; po najechaniu wymienia
aplikacje, a Ustawienia → Prywatność mają „Ostatnia aktywność” z 7 dni.
Ale to ikona systemowa paska Eksploratora, nie ikona `Shell_NotifyIcon` —
nasz zasobnik jej nie dostaje. Kto ukryje pasek Windows (`replaceTaskbar`),
traci ten wskaźnik. Musimy go mieć.

Technicznie: `HKCU\...\CapabilityAccessManager\ConsentStore\{microphone,webcam,location}`,
podklucz na aplikację (spakowane i `NonPackaged`), `LastUsedTimeStart` ≠ 0 i
`LastUsedTimeStop` = 0 znaczy „w użyciu teraz”. Projekty na GitHubie
odpytują co ~2 s; jeden zgłasza, że na 26H2 klucz przestał się aktualizować,
i dodaje sesje przechwytywania WASAPI (dla mikrofonu mamy już Core Audio w
`ushellnt.audio`). Uwaga: własny strumień przechwytywania sam zapala
wskaźnik — czytać tylko licznik (`IAudioMeterInformation`).

Przewaga nad Windows: mikrofon, kamera i lokalizacja w jednym miejscu, z
nazwą aplikacji i skrótem do jej uprawnień.

### Postęp i plakietki aplikacji — WYKONALNE (i nikt z dwójki tego nie ma)

Cairo (biblioteka ManagedShell) to robi: tworzy ukryte okno, ustawia na
oknie paska właściwość `SetProp(tray, "TaskbandHWND", hook)` i wysyła
aplikacjom `TaskbarButtonCreated`. Wywołania `ITaskbarList3` przychodzą
wtedy jako `WM_USER + n` z HWND aplikacji w wParam:
- +64 `SetProgressValue`, +65 `SetProgressState`,
- +79 `SetOverlayIcon` (plakietka), +85 opis plakietki,
- +60 `MarkFullscreenWindow`;
- przyciski miniatur (+76…78 ThumbBar), zakładki, klip miniatury —
  Cairo tylko loguje.

Mamy już własne okno `Shell_TrayWnd` (zasobnik), więc to blisko. Haczyk:
właściwość jest jedna — gdy pasek Windows zostaje obok naszego, postęp
przejdzie do nas, a nie do niego. Czyli: w trybie „zastąp pasek” zawsze,
obok paska Windows jako opcja. Do zrobienia: sprawdzić, który
`Shell_TrayWnd` wybiera `ITaskbarList` przy dwóch oknach tej klasy.

Przyciski miniatur (poprzedni/pauza/następny w odtwarzaczach) — Cairo ich
nie ma; to by było nasze.

### Jump listy — WYKONALNE

`IApplicationDocumentLists::GetList` daje „Ostatnie” i „Częste” dla
AppUserModelID — oficjalnie. Przypiętych, kategorii własnych i zadań nie
daje; te są w plikach `%APPDATA%\Microsoft\Windows\Recent\AutomaticDestinations`
i `CustomDestinations` (kontener OLE CFB + strumień DestList + skróty
SHLLINK; format zmieniał się w Windows 10; są parsery open source). Plan:
najpierw API (ostatnie/częste), parsowanie plików później.

### Centrum powiadomień z powiadomieniami Windows — DROGIE

`UserNotificationListener` wymaga tożsamości pakietu (MSIX). Aplikacja
niespakowana może ją dostać przez pakiet z zewnętrzną lokalizacją
(„sparse package”, Windows 10 2004+), co wymaga podpisanego pakietu —
i tak planujemy podpisywanie w 1.0. Seelen ma „centrum powiadomień z DND”
(nie wiadomo, czy z aplikacjami Windows; jest w Microsoft Store, więc ma
tożsamość). Do 1.0, razem z pakietem.

### Profile i sceny — CZĘŚCIOWO

Odczyt stanu Focus/DND: publiczne `FocusSessionManager` (22H2+). Włączanie
i wyłączanie sesji: Limited Access Feature (zgoda Microsoftu) albo
nieudokumentowany WNF, który może się zepsuć. Domyślne urządzenie audio:
nieudokumentowane `IPolicyConfig` (używa go m.in. EarTrumpet). Czyli sceny
„zmień DND” nie są pewne; profile, które zmieniają **nasz** układ (monitor,
zasilanie, pełny ekran, rzutnik), są w pełni w naszych rękach. lumabar ma
profile od 1.2.26, ale (według opinii) bez przełączania automatycznego.

### Import konfiguracji — WYKONALNE dla YASB

YASB: `~/.config/yasb/config.yaml` (lub `YASB_CONFIG_HOME`), `bars:` z
widżetami w `left/center/right` i `widgets:` z `type` + `options`; sekrety
w `.env`. Prosto zmapować na nasze start/center/end. Format Seelen i
lumabar — nieznany (lumabar zamknięty).

### Tryb kiosku — NISZA, później

Assigned Access i Shell Launcher to głównie Enterprise/Education (dla Pro
źródła Microsoftu się różnią), a multi-app kiosk na 24H2/25H2 ma zgłoszone
błędy (przypinanie do paska). Jest luka dla Windows Pro w małych firmach,
ale to inny rynek. Po 1.0.

### Waga i stabilność — TAK, ale mierzone

Seelen: wycieki w długich sesjach, OOM przy grach, kilka procesów WebView2.
Nasza przewaga jest architektoniczna (natywne Qt, dostawcy w osobnych
procesach, strażnik), ale twierdzić można tylko to, co zmierzymy: pomiar
RAM/CPU w spoczynku na tej samej maszynie, publikowany razem z metodą.

## Co z tego wynika (kolejność)

1. **Pasek, po którym niczego nie brakuje**: zasobnik (jest), postęp i
   plakietki, przyciski miniatur, jump listy, wskaźnik mikrofonu, kamery i
   lokalizacji. Żaden z dwóch konkurentów tego nie ma, a bez tego
   „zastąp pasek” zawsze coś zabiera.
2. **Wtyczki i tworzenie widżetów**: żaden z nich nie ma sklepu ani API;
   piaskownica jest, dalej indeks pluginów z uprawnieniami i „widżet z
   opisu” w piaskownicy.
3. **Wiele monitorów porządnie** (luka lumabar) — już jest u nas od 0.1.
4. **Lekkość i stabilność pokazane liczbami** (luka Seelen).
5. **Import z YASB.**
6. Profile przełączane automatycznie (nasz układ; DND tylko odczyt).
7. Później: powiadomienia Windows (z pakietem w 1.0), kiosk.

Odpada jako wyróżnik: pamięć położenia okien (Windows + PowerToys).
Nie jest unikalne: widżet AI usage (lumabar go ma) — nadal warto, ale nie
jako argument.

## Z ReviSH (nasz shell na Quickshellu), zatwierdzone 2026-12-03

Rzeczy, których nie mają ani lumabar, ani Seelen; użytkownik zatwierdził
1–5 i 7, punkt 6 „może później”.

1. **Presety całego pulpitu** — jeden wybór ustawia pasek, dok, motyw,
   schemat, akcent, kursor; części kilku presetów można mieszać; galeria.
   (lumabar: 6 stylów samego doku.)
2. **Tryby, które przywracają stan** — Seans (DND gdzie się da, dok
   schowany, nocne światło off, komputer nie zasypia) i Gra (animacje off,
   profil wydajności, dok się nie wysuwa). Wszystko, co tryb zmienia, jest
   zapamiętane i wraca dokładnie po wyjściu. To nasza wersja „scen”:
   tylko to, nad czym mamy kontrolę, i zawsze z cofnięciem.
3. **Paczka do zgłoszenia błędu** (skrót): zrzut ekranu, logi, wersje,
   ustawienia w lokalnym folderze, nic nie wysyłane. Dla płatnego produktu:
   wsparcie bez zgadywania.
4. **Powitanie przy pierwszym uruchomieniu i ściągawka klawiszy.**
5. **Launcher / paleta z „frecency”** (ranking po tym, co naprawdę
   uruchamiasz) i zadania w tle z powiadomieniem o wyniku.
6. *(może później)* własne karty sterowania (ControlBlocks).
7. **Ścieżka dźwiękowa** — pamięta, czego słuchasz w której aplikacji,
   i proponuje to samo po jej otwarciu; lokalnie (u nas przez `media/1`).

## Praca: biura, IT, kioski (dodane 2026-12-03)

Ani lumabar, ani Seelen nie wymieniają żadnej z tych rzeczy (sprawdzone na
ich stronach). Jak to zrobić — do sprawdzenia przy implementacji:

| Pomysł | Skąd dane / jak |
|---|---|
| Następne spotkanie + Dołącz | kalendarz (planowany w 0.3), link Teams/Zoom/Meet z treści wydarzenia |
| Wycisz mikrofon systemowo | Core Audio: wyciszenie domyślnego urządzenia nagrywania (mamy `ushellnt.audio`) |
| VPN | połączenia VPN Windows: `RasEnumConnections` / `rasdial`, `Get-VpnConnection` |
| Dyski sieciowe | `WNetGetConnection`, `WNetAddConnection2` do ponownego podłączenia |
| Drukarki | spooler: `GetPrinter` (status), `EnumJobs`, `SetJob` (anuluj) |
| Wygasanie hasła | konto domenowe: `NetUserGetInfo` / ADSI; Entra ID inaczej — sprawdzić |
| Czas w aplikacjach | aktywne okno z `windows/1`, tylko lokalnie, domyślnie wyłączone |
| Prezentacja | zmiana układu ekranów (duplikat/projektor), `SetThreadExecutionState` |
| „Ta maszyna” (jak BGInfo) | nazwa, domena, IP, uptime, build; oczekujący restart: klucze `RebootPending`, `RebootRequired`, `PendingFileRenameOperations` |
| Etykieta środowiska | `GetSystemMetrics(SM_REMOTESESSION)` dla RDP + ustawienie per maszyna |
| Stan zabezpieczeń | Defender (WMI `MSFT_MpComputerStatus`), zapora, BitLocker (bez admina przez właściwość powłoki — sprawdzić) |
| Zdalne hosty | `~/.ssh/config`, pliki `.rdp`, `wsl -l`, Hyper-V, Docker |
| Wdrożenie | klucze polityk w rejestrze (HKLM), MSI, tryb przenośny |

**Kiosk (obowiązkowo)** — Shell Launcher Microsoftu jest tylko w Enterprise
i Education, a multi-app kiosk miał błędy na 24H2/25H2; dla Windows Pro
(małe sklepy, recepcje) nie ma dobrego rozwiązania. Nasz tryb kiosku: zablokowany
układ, tylko dozwolone aplikacje (z ponownym startem), bez klawisza Windows
(mamy hak klawiatury z Win+1…0), wyjście kodem administratora, reset o
godzinie lub po bezczynności. Uczciwie: powłoka sama nie jest granicą
bezpieczeństwa — konfiguracja kiosku stosuje też zabezpieczenia Windows
(konto standardowe, polityki) i mówi, czego nie udało się zastosować.

## Źródła

- [lumabar](https://lumabar.xyz/), [lumabar — katalog buildlist](https://buildlist.io/tool/lumabar)
- [Seelen UI — funkcje](https://seelen.io/apps/seelen-ui), [Seelen FAQ](https://seelen.io/blog/seelen-faq), [GitHub: dyskusja o OOM](https://github.forks.workers.dev/eythaann/Seelen-UI/discussions/1417), [repozytorium](https://github.com/eythaann/seelen-ui)
- [Windows „Remember window locations” — jak działa i ograniczenia](https://monitorprofileswitcher.com/windows-remember-window-locations-explained/), [okna na jednym monitorze po uśpieniu](https://layoutkeeper.com/guides/windows-move-to-one-monitor-after-sleep)
- [PowerToys Workspaces (Microsoft Learn)](https://learn.microsoft.com/windows/powertoys/workspaces), [Workspaces nie odtwarza przyciągnięć](https://windowsforum.com/news/powertoys-workspaces-restores-apps-not-snap-layouts.444547/)
- [Ostatnia aktywność mikrofonu/kamery](https://www.makeuseof.com/windows-11-apps-camera-microphone-use/), [ikona mikrofonu na pasku](https://windowsreport.com/hide-microphone-icon-windows-11/)
- [ConsentStore: MeetingScribe](https://github.com/edandersen/teams-meeting-scribe), [trigo-whispr PR #21](https://github.com/llexa97/trigo-whispr/pull/21), [local-AI-notetaker PR #3 (26H2)](https://github.com/0xLukasinho/local-AI-notetaker/pull/3), [MicControl PR #46](https://github.com/ChaoticHolon/MicControl/pull/46)
- [ManagedShell TasksService.cs](https://github.com/cairoshell/ManagedShell/blob/master/src/ManagedShell.WindowsTasks/TasksService.cs), [ITaskbarList3::SetProgressValue](https://learn.microsoft.com/cs-cz/windows/win32/api/shobjidl_core/nf-shobjidl_core-itaskbarlist3-setprogressvalue)
- [IApplicationDocumentLists](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nn-shobjidl_core-iapplicationdocumentlists), [jumplist_parser](https://lib.rs/crates/jumplist_parser)
- [Tożsamość pakietu dla aplikacji niespakowanych](https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/grant-identity-to-nonpackaged-apps)
- [FocusSessionManager](https://learn.microsoft.com/en-us/uwp/api/windows.ui.shell.focussessionmanager), [Focus session (Windows App SDK)](https://learn.microsoft.com/en-us/windows/apps/windows-app-sdk/applifecycle/focus-session)
- [Konfiguracja YASB](https://github.com/amnweb/yasb/wiki/Configuration)
- [Assigned Access](https://learn.microsoft.com/id-id/windows/configuration/assigned-access/overview), [Shell Launcher](https://learn.microsoft.com/hr-hr/windows/configuration/assigned-access/shell-launcher), [błędy multi-app kiosk 24H2](https://learn.microsoft.com/en-us/answers/a/12569730)
