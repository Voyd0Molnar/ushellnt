# Opis w Sklepie (pl-PL)

Tekst do Partner Center, odpowiednik listing-en.md (tam limity i powód, dla
którego wtyczki są opisane wprost).
Terminy jak w aplikacji: i18n/glossary-pl.md.

## Nazwa produktu

µShellNT

(For the maintainer: the same name as the English listing, the one reserved
in Partner Center; see listing-en.md.)

## Krótki opis

Lekka powłoka pulpitu dla Windows: dok, pasek menu, zasobnik i widżety na
każdym monitorze, złożone z wybranych przez Ciebie wtyczek. Bez reklam,
bez łączenia z internetem, dopóki tego nie włączysz.

## Opis

µShellNT to dok, pasek menu i widżety dla Windows. Działa na każdym
monitorze osobno i pozwala ułożyć pulpit po swojemu — bez reklam, telemetrii
i grzebania w systemie.

- Układ i elementy. Stawiasz własny dok na dole i pasek u góry. Zegar,
  głośność, bateria, pogoda, kalendarz, zasobnik czy przyciski aplikacji
  możesz przesuwać, dodawać i wyrzucać, a w razie czego cofnąć zmianę.

- Gotowe zestawy. Jeśli nie chce Ci się klikać od zera, wybierasz preset,
  oglądasz podgląd i zmieniasz wygląd całego pulpitu naraz.

- Wygląd. Przezroczystość, połysk albo prostota, z kolorami pobieranymi z
  tapety. Jak tło psuje kontrast, tekst zostaje czytelny zamiast tonąć w
  efekcie szkła.

- Szukanie. Jedno pole do szukania programów, otwartych okien, plików i
  ustawień — wyłącznie lokalnie.

- Tryby. „Nie przeszkadzać” (na godzinę albo do jutra) plus tryby do filmów,
  gier i prezentacji.

- Wtyczki. Można dorzucać z pliku wtyczki innych autorów. Przed włączeniem
  każda pokazuje, do czego chce dostępu, i to Ty się na to zgadzasz albo
  nie. Bierz tylko te, którym ufasz.

To zwykła aplikacja bez uprawnień administratora. Nie rusza plików
systemowych — pasek zadań Windows chowa tylko wtedy, gdy tego chcesz, i
oddaje go przy wyjściu (także po awarii). Nie ma reklam ani telemetrii; z
internetem łączy się dopiero przy funkcjach, które tego potrzebują, jak
pogoda.

Wersję 1.0 sprawdzaliśmy głównie na Windows 11 w maszynie wirtualnej. Na
ekranach dotykowych, piórach i HDR jeszcze nie. Gdyby coś poszło nie tak,
Ctrl+Alt+Shift+F11 uruchamia µShellNT z samymi wbudowanymi wtyczkami.

Ikony programów z zasobnika pokazują się na paskach µShellNT, a
powiadomienia Windows dopiero wtedy, gdy na to pozwolisz. Z Windows startuje
tylko na Twoje życzenie.

Kod źródłowy µShellNT jest otwarty (licencja MPL 2.0). Znajdziesz go na
github.com/Voyd0Molnar/ushellnt

## Funkcje

1. Dok i pasek menu na każdym monitorze, każdy z własnym zegarem, zasobnikiem i aplikacjami.
2. Przypięte aplikacje i otwarte okna w jednym miejscu, z podglądem okien i listami szybkiego dostępu.
3. Tryb paska zadań: okna pokazane osobno, z tytułami, jak na pasku zadań Windows.
4. Zasobnik z przypiętymi ikonami i menu przepełnienia; powiadomienia aplikacji we własnym centrum powiadomień.
5. Postęp pobierania i kopiowania, znaczki aplikacji i przyciski odtwarzacza na przyciskach, gdy powłoka zastępuje pasek zadań.
6. Widżety: zegar i kalendarz, głośność, bateria, sieć, dysk, procesor i pamięć, pogoda, najbliższe spotkanie, użycie AI.
7. Wyszukiwarka programów, okien, plików, ustawień i poleceń, która szuka tylko na tym komputerze i uczy się, czego używasz.
8. Tryb edycji: przeciąganie widżetów między paskami; każdą zmianę można cofnąć; blokada utrwala układ.
9. Zestawy: cały pulpit jednym wyborem, najpierw na próbę, zachowany dopiero po potwierdzeniu.
10. Tryby: „Nie przeszkadzać” (także na godzinę lub do jutra), Kino, Gra i Prezentacja.
11. Okno podręczne: skrót wysuwa i chowa okno dowolnej aplikacji.
12. Motywy jako materiały: szkło, które staje się pełne, gdy tekst byłby nieczytelny, połysk, prosty.
13. Schematy kolorów z plików, akcent z tapety, własne czcionki interfejsu i kodu.
14. Klawiatura: Win+1…0 dla aplikacji, poruszanie się po paskach z klawiatury, nazwy dla czytników ekranu.
15. Wtyczki z wybranych plików, każda z uprawnieniami opisanymi prostymi słowami przed uruchomieniem.
16. Pobierz aplikacje: wyszukiwanie, instalacja i aktualizacja programów przez winget; najpierw licencja aplikacji.
17. Tryb kiosku dla sklepów, recepcji i szkół, z kodem do wyjścia.
18. Języki: angielski, polski, niemiecki, duński i rosyjski.
19. Lekkość: bez telemetrii, bez reklam, bez internetu, dopóki go nie włączysz.

## Słowa kluczowe

dock, pasek zadań, pasek menu, powłoka pulpitu, widżety, zasobnik, personalizacja

## Co nowego w 1.0

Pierwsze wydanie w Microsoft Store: dok i pasek menu na każdym monitorze,
zasobnik i powiadomienia, widżety, zestawy, tryby, wtyczki
z uprawnieniami oraz „Pobierz aplikacje”.

## Wymagania systemowe

- x64: Windows 10 w wersji 1809 lub nowszej albo Windows 11.
- ARM64: Windows 11.

## Co zmienia w Windows

- Ukrywa pasek zadań Windows tylko wtedy, gdy to włączysz; pasek wraca, gdy
  powłoka się zamyka albo ulega awarii.
- Obsługuje obszar powiadomień (zasobnik), żeby ikony aplikacji pojawiały
  się na jej paskach; ich komunikaty trafiają też do Windows.
- Uruchamia się z Windows tylko wtedy, gdy to włączysz, przez systemowe
  ustawienie autostartu aplikacji, które możesz wyłączyć w Ustawieniach.
- Pokazuje powiadomienia Windows we własnym centrum dopiero po udzieleniu
  dostępu w Windows.
- „Uruchom jako administrator” za każdym razem pokazuje systemowe okno zgody
  (UAC); powłoka sama nigdy nie prosi o uprawnienia administratora.

## Na czym testowano i pomoc

Kontakt pomocy (Partner Center, Właściwości): <https://github.com/Voyd0Molnar/ushellnt/issues>.

## Dostępność

Do deklaracji dostępności w Partner Center (Właściwości): zaznaczyć „This
product has been tested to meet accessibility guidelines” dopiero po
sprawdzeniu w VM z Narratorem i samą klawiaturą. Tekst na koniec opisu:

µShellNT obsłużysz samą klawiaturą: Win+1…0 otwierają aplikacje,
wyszukiwarka otwiera się skrótem Alt+Spacja, a gdy powłoka zastępuje
pasek zadań, Win+T i Win+B przenoszą klawiaturę na paski. Każdy element ma
nazwę dla czytników ekranu, takich jak Narrator. Powłoka stosuje motywy
kontrastu Windows, rozmiar tekstu oraz ustawienia animacji i
przezroczystości.
