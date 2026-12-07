# TC2 Navigator

[English](README.md)

Malý nástroj pro Windows k **TwinCAT 2 PLC Control**: ve stromu projektu označí unitu, se kterou právě pracuješ, a přidává globální hledání jednou zkratkou.

**Aktuální verze:** 5.5.0 (viz [version.h](version.h)); číslo sestavení se zvyšuje při každém překladu ([build_number.h](build_number.h)) a je vidět v *About...*

![Otevřená unita označená ve stromu projektu](docs/img/2-after.png)

Všechny snímky: [ukázka (anglicky)](docs/DEMO.md)

## Funkce

- **Označení otevřené unity ve stromu** – najde ve stromu projektu unitu aktivního okna editoru, rozbalí jen cestu k ní a označí ji (POU se neotevře). V automatickém režimu (po startu zapnutý) to navigátor dělá sám při každém přepnutí okna editoru.
- **Globální hledání** – jednou zkratkou otevře *Project → Global Search* pro celý projekt; výběr objektů se přeskočí.
- **Skok z výsledků hledání** – dvojklik na řádek v okně *Messages* a navigátor označí unitu, kterou TwinCAT otevřel.
- **Hledání ve stromu projektu** – napiš část názvu, Enter unitu, akci nebo složku označí ve stromu, Ctrl+Enter ji i otevře.
- **Skok v SFC** – jednou klávesou z označeného kroku nebo přechodu do jeho kódu a zpět na krabičku v grafu, která zabliká. Omezení: když je krok zároveň cílem skoku (typicky `Init`), může se místo kroku označit popisek skoku.
- **Nalezený text zůstane označený** – po označení unity ve stromu se fokus vrátí do editoru.
- **Vlastní zkratky** – změníš je v okně *Settings...* z menu ikony.
- Žádná cache ani nastavování: celý strom projektu se čte přímo z paměti procesu TwinCAT (za pár milisekund), nezáleží na tom, co je rozbalené nebo sbalené.

## Klávesové zkratky

Zkratky fungují jen tehdy, když je TwinCAT v popředí. Níže jsou výchozí; změníš je přes pravé tlačítko na ikoně → *Settings...* (ukládá se do `TC2_navigator.ini` vedle exe).

| Zkratka | Akce |
|---|---|
| `Ctrl+Shift+A` | Označí ve stromu projektu aktuálně otevřenou unitu a zapne automatický režim (unita se pak označuje sama při každé změně aktivního editoru) |
| `Ctrl+Shift+D` | Vypne automatický režim |
| `Ctrl+Shift+F` | Globální hledání v celém projektu (napiš text a zvol „Message window“) |
| `Ctrl+Shift+W` | SFC: z označeného kroku/přechodu do jeho kódu a zpět na krabičku v grafu |
| `Ctrl+Shift+S` | Hledání podle názvu jen ve stromu projektu (Enter označí, Ctrl+Enter i otevře) |
| `Ctrl+Shift+Q` | Ukončí navigátor (funguje všude) |
| Dvojklik v *Messages* | Označí ve stromu unitu, kterou TwinCAT právě otevřel |

## Použití

1. Nainstaluj `TC2_Navigator_Setup_<verze>.exe` (viz *Instalátor* níže). Navigátor běží bez okna jako ikona v oznamovací oblasti (tray); pravým tlačítkem na ikonu se otevře nabídka *Auto mode*, *Settings...*, *Open log*, *About...* (verze a číslo sestavení) a *Quit*.
2. Otevři projekt TwinCAT 2 v PLC Control.
3. Používej zkratky výše.

Bez instalátoru lze spustit přímo `TC2_navigator32.exe` (32bit, Windows XP a novější, i na 64bitových Windows) nebo `TC2_navigator.exe` (jen 64bit); Windows si vyžádají práva administrátora (viz níže).

**TwinCAT běží jako administrátor:** pak musí jako administrátor běžet i navigátor, jinak Windows zablokují jeho klávesové hooky i kliky do oken TwinCATu. Instalátor si proto vyžádá práva administrátora a navigátor spouští při přihlášení s nejvyššími právy.

Protokol se zapisuje do `TC2_navigator.log` vedle exe. Verze je vidět v protokolu, v popisku ikony v oznamovací oblasti a ve vlastnostech exe (karta *Podrobnosti*).

### Řešení problémů

- *TwinCAT PLC Control (CoDeSys_Frame window) not found* – TwinCAT neběží nebo nemá otevřený projekt.
- *not found in the project tree* – okno editoru není objekt projektu (např. objekt knihovny).

## Požadavky

**Pro spuštění:**

- Windows XP nebo novější (32bitová verze běží na 32bitových i 64bitových Windows, 64bitová jen na 64bitových)
- běžící TwinCAT 2 PLC Control (`TCatPlcCtrl.exe`) s otevřeným projektem

**Pro sestavení:**

- [MSYS2](https://www.msys2.org/) nainstalované v `C:\msys64` (cesty jsou v build skriptech natvrdo)
- toolchainy MinGW-w64 GCC (32bit a 64bit), obsahují i `windres`
- [Inno Setup 5.6.1 (unicode)](https://jrsoftware.org/isdl.php) pro instalátor – poslední verze, která ještě podporuje Windows XP

Vše nainstaluje automaticky:

```bat
install_requirements.bat
```

## Sestavení

```bat
build32.bat
build64.bat
```

Každý skript přeloží ikonu (`windres`) a sestaví `TC2_navigator.c` do `TC2_navigator32.exe` / `TC2_navigator.exe`. Výstupy sestavení se v repozitáři neukládají.

## Instalátor

`make_release.bat` sestaví 32bitové exe a potom instalátor `release\TC2_Navigator_Setup_<verze>.exe` (v repozitáři se neukládá). Instalátor nabízí angličtinu, němčinu a češtinu, instaluje do `Program Files`, vytvoří skupinu v nabídce Start (program, oba návody, odinstalace), umí spouštět navigátor se startem Windows (naplánovaná úloha s nejvyššími právy; na Windows XP záznam `Run`) a objeví se v *Přidat nebo odebrat programy*.

Inno Setup se hledá v `%LOCALAPPDATA%\Programs\Inno Setup 5` (tam ho dá `install_requirements.bat`) nebo v `Program Files`.

## Jak to funguje

Strom projektu je jeden owner-drawn ListBox (ID 11) okna `CoDeSys_Frame`. ItemData každé položky ListBoxu je ukazatel na interní uzel stromu TwinCATu a každý uzel má pole ukazatelů na všechny své potomky, i když je složka sbalená. Navigátor tyto struktury čte přes `ReadProcessMemory`, najde uzel podle titulku aktivního editoru, rozbalí k němu cestu kliky na +/- a označí ho. Klávesnice a myš se sledují přes low-level hooky v samostatném vlákně.

## Struktura projektu

| Soubor | Účel |
|---|---|
| `TC2_navigator.c` | Celá aplikace |
| `version.h` | Jediné místo s číslem verze |
| `app_icon.rc`, `ico/`, `app.manifest` | Ikona, informace o verzi, požadavek na práva administrátora |
| `install_requirements.bat` | Instalace požadavků pro sestavení (MSYS2, GCC, Inno Setup) |
| `build32.bat`, `build64.bat` | Skripty sestavení |
| `installer/TC2_navigator.iss` | Skript instalátoru (Inno Setup; angličtina, němčina, čeština) |
| `make_release.bat` | Sestaví 32bitové exe a instalátor do `release/` |
| `build_number.h` | Číslo sestavení, zvyšují ho build skripty |
| `docs/` | Návody k použití (anglicky, česky) |
| `README.md` | Toto README anglicky |
