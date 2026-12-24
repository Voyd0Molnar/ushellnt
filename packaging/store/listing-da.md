# Store listing (da-DK)

Text for Partner Center, Danish. Translated from listing-en.md, which is the
reference: when that changes, change this too. Limits: short description
1000 characters, each feature 200 characters, up to 20 features, up to 7
keywords. UI names follow i18n/ushellnt_da.ts. Draft - to be read by a
native speaker before the first submission.

## Product name

µShellNT

## Short description

En let skrivebordsskal til Windows: dock, menulinje, meddelelsesområde og
widgets på hver skærm, bygget af de plugins, du vælger. Ingen reklamer, og
intet går online, medmindre du slår det til.

## Description

µShellNT er en dock, en menulinje og widgets til Windows. Den kører for sig
på hver skærm og lader dig indrette skrivebordet, som du vil have det, uden
reklamer, uden telemetri og uden at rode i systemet.

- Opbygning. Din egen dock nederst og en bjælke øverst. Ur, lydstyrke,
  batteri, vejr, kalender, meddelelsesområde og app-knapper kan flyttes,
  tilføjes og smides ud, og du kan altid fortryde.

- Skabeloner. Gider du ikke klikke det hele sammen fra bunden? Vælg en
  skabelon, prøv den af, og skift hele skrivebordet på én gang.

- Udseende. Gennemsigtigt, blankt eller enkelt, med farver fra dit
  baggrundsbillede. Hvis baggrunden forstyrrer, forbliver teksten læselig i
  stedet for at drukne i glaseffekten.

- Søgning. Ét felt til programmer, åbne vinduer, filer og indstillinger, og
  der søges kun på din computer.

- Tilstande. Forstyr ikke (i en time eller til i morgen) samt tilstande til
  film, spil og præsentationer.

- Plugins. Du kan tilføje andres plugins fra en fil. Hvert plugin viser,
  hvad det vil have adgang til, før det slås til, og du siger ja eller nej.
  Brug kun dem, du stoler på.

Det er en helt almindelig app uden administratorrettigheder. Den rører ikke
systemfilerne. Windows' proceslinje skjuler den kun, hvis du vil have det,
og du får den igen, når appen lukkes (også hvis den går ned). Der er ingen
reklamer og ingen telemetri, og den går kun på nettet til funktioner, der
har brug for det, for eksempel vejret.

Vi har mest testet version 1.0 på Windows 11 i en virtuel maskine og endnu
ikke på berøringsskærme, med penne eller med HDR. Hvis noget går galt,
starter Ctrl+Alt+Skift+F11 µShellNT med kun de indbyggede plugins.

Ikonerne fra meddelelsesområdet vises på µShellNT's bjælker, og
Windows-meddelelser først når du giver lov. Den starter kun sammen med
Windows, hvis du beder om det.

µShellNT er open source (MPL 2.0). Kildekoden ligger på
github.com/Voyd0Molnar/ushellnt

## Features

1. En dock og en menulinje på hver skærm, hver med sit eget ur, meddelelsesområde og apps.
2. Fastgjorte apps og åbne vinduer samlet ét sted, med vinduesvisninger og hoplister.
3. Proceslinjetilstand: vinduer vist et ad gangen med deres titler, som på Windows' proceslinje.
4. Meddelelsesområdet med fastgjorte ikoner og overløbsmenu; appmeddelelser i skallens eget meddelelsescenter.
5. Fremskridt for download og kopiering, mærker og medieknapper på app-knapperne, når skallen erstatter proceslinjen.
6. Widgets: ur og kalender, lydstyrke, batteri, netværk, disk, CPU og hukommelse, vejr, næste møde, AI-forbrug.
7. En søgning efter apps, vinduer, filer, indstillinger og kommandoer, der kun søger på denne computer og lærer, hvad du bruger.
8. Redigeringstilstand: træk widgets mellem bjælker; alle ændringer kan fortrydes; en lås holder layoutet fast.
9. Skabeloner: et helt skrivebord med ét valg, prøvet først og kun beholdt, hvis du bekræfter.
10. Tilstande som Forstyr ikke (også i en time eller til i morgen), Biograf, Spil og Præsentation.
11. Hurtigvinduer: en genvej henter et vilkårligt programs vindue frem og væk igen.
12. Temaer som materialer: glas, der bliver uigennemsigtigt, når tekst ellers ville være svær at læse, blank, enkel.
13. Farveskemaer som filer, accentfarven fra baggrundsbilledet, dine egne skrifttyper til brugerflade og kode.
14. Tastaturadgang: Win+1…0 til apps, navigation i bjælkerne med tastaturet, navne til skærmlæsere.
15. Plugins fra filer, du vælger, med deres tilladelser vist i klart sprog, før de kører.
16. Hent apps: find, installer og opdater programmer med winget; hver apps licens vises først.
17. Kiosktilstand til butikker, receptioner og skoler, med en kode til at forlade den.
18. Oversat til engelsk, polsk, tysk, dansk og russisk.
19. Let: ingen telemetri, ingen reklamer, intet online, medmindre du slår det til.

## Keywords

dock, proceslinje, menulinje, skrivebordsskal, widgets, meddelelsesområde, tilpasning

## What's new in 1.0

Den første udgave i Microsoft Store: en dock og en menulinje på hver skærm,
meddelelsesområdet og meddelelser, widgets, skabeloner, tilstande,
plugins med tilladelser og Hent apps.

## System requirements

- x64: Windows 10 version 1809 eller nyere, eller Windows 11.
- ARM64: Windows 11.

## What it changes in Windows

- Den skjuler kun Windows' proceslinje, hvis du slår det til; proceslinjen
  kommer tilbage, når skallen lukkes eller går ned.
- Den er vært for meddelelsesområdet, så appernes ikoner vises på dens
  bjælker; deres beskeder sendes stadig også videre til Windows.
- Den starter kun med Windows, hvis du slår det til, via Windows' egen
  startindstilling for apps, som du kan slå fra i Indstillinger.
- Den viser først dine Windows-meddelelser i sit eget center, når du har
  givet adgang i Windows.
- Kør som administrator viser hver gang Windows' egen godkendelsesdialog
  (UAC); skallen beder aldrig selv om administratorrettigheder.

## Tested on, and support

Supportkontakt (Partner Center, Egenskaber): <https://github.com/Voyd0Molnar/ushellnt/issues>.

## Accessibility

Til Partner Centers erklæring om tilgængelighed (Egenskaber): sæt kun
kryds i "This product has been tested to meet accessibility guidelines",
når en kørsel med Oplæser og kun tastaturet i VM'en er bestået. Teksten
til slutningen af beskrivelsen:

µShellNT kan bruges med tastaturet alene: Win+1…0 åbner dine apps,
søgningen åbner med Alt+Mellemrum, og mens skallen
erstatter proceslinjen, flytter Win+T og Win+B tastaturet ind i
bjælkerne. Hvert element har et navn til skærmlæsere som Oplæser. Skallen
følger Windows' kontrasttemaer, tekststørrelsen og indstillingerne for
animationer og gennemsigtighed.
