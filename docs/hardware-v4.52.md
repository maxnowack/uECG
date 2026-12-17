# uECG Board v4.52: Analyse, Fixes und offene Punkte

Stand: 16.12.2026 (Umstieg auf Nordics Stack). Diese Notizen fassen zusammen, was beim Durchsehen von Board v4.52, Bootloader und Firmware herausgekommen ist: was geändert wurde, was noch offen ist und wie man flasht oder den alten Stand wiederherstellt.

## Inhalt

1. [Beteiligte Repos und Pfade](#1-beteiligte-repos-und-pfade)
2. [Welches Board ist das?](#2-welches-board-ist-das)
3. [Stromversorgung, Ein/Aus und Laden](#3-stromversorgung-einaus-und-laden)
4. [Das Ein/Aus-Problem und der Bootloader-Fix](#4-das-einaus-problem-und-der-bootloader-fix)
5. [Firmware-Änderungen](#5-firmware-änderungen)
6. [Bauen, Flashen, Sichern, Wiederherstellen](#6-bauen-flashen-sichern-wiederherstellen)
7. [Änderungen am KiCad-Design](#7-änderungen-am-kicad-design)
8. [Offene Punkte und bekannte Probleme](#8-offene-punkte-und-bekannte-probleme)
9. [Board-Ansichten und Messpunkte](#9-board-ansichten-und-messpunkte)

---

## 1. Beteiligte Repos und Pfade

| Was | Pfad | Herkunft |
|---|---|---|
| Firmware (App) | `~/code/sicksinus-suite/uECG/uECG_v5` | Fork `maxnowack/uECG` von `ultimaterobotics/uECG` |
| SDK und Bluetooth-Stack | `~/code/sicksinus-suite/uECG/nrf5_sdk` | Nordics nRF5 SDK 17.1.0 mit SoftDevice S132 7.2.0, geholt von `scripts/fetch-nrf5-sdk.sh`, nicht eingecheckt |
| Bootloader | `~/code/sicksinus-suite/uECG/bootloader` | Nordics Secure-DFU-Bootloader, aus dem SDK-Beispiel gebaut. Der alte Bootloader (`uECG_bootloader`) und `urf_lib` sind seit dem Umstieg nicht mehr im Einsatz |
| PCB (KiCad) | `~/code/sicksinus-suite/uECG_pcb/uECG_v4_52_lsm_tlv` | Klon von `ultimaterobotics/uECG_pcb` |
| Flash-Sicherung | `~/code/sicksinus-suite/uECG/flash_backup/` | Ausgelesen am 15.12.2026, vor dem ersten Flashen |

Speicheraufteilung im nRF52832 (512 KB Flash):

- `0x00000–0x00FFF`: MBR (Teil der SoftDevice)
- `0x01000–0x25FFF`: SoftDevice S132 7.2.0
- `0x26000–0x76FFF`: App (`uECG5_sd.hex`); beim Update liegt die neue Version vorübergehend in der oberen Hälfte (Dual Bank)
- `0x77000–0x77FFF`: Laufzeit-Einstellungen der Firmware (`settings_store.c`); der Bootloader lässt diese Seite beim Update stehen (`NRF_DFU_APP_DATA_AREA_SIZE`)
- `0x78000–0x7DFFF`: Secure-DFU-Bootloader (24 KB)
- `0x7E000–0x7FFFF`: MBR-Parameter und Bootloader-Einstellungen

Die Aufteilung vor dem Umstieg (alter Bootloader ab `0x0`, App ab `0x4000`) gilt nur noch für die Sicherungen in `flash_backup/`.

## 2. Welches Board ist das?

Die Dateien in `uECG_v4_52_lsm_tlv` sind das offizielle Design v4.52 von Ultimate Robotics. So erkennt man das Board:

- Auf der **Rückseite** steht „v 4.52“ und „uECG“, dazu das Ultimate-Robotics-Logo.
- Neben der rechten Elektrode sitzen zwei Opamps im SOT-23-5-Gehäuse (U8/U9, TLV271). In v4.5 war dort ein AD8606 mit 8 Beinchen.
- Der Bewegungssensor U7 ist ein **LSM6DS3TR-C** (in v4.5 ein BMI160).
- Neben der USB-Buchse liegen Gold-Pads mit Aufdruck „BAT+“ und „GND“.

Das Changelog gegenüber v4.5 steht in `uECG_pcb/README.md`.

## 3. Stromversorgung, Ein/Aus und Laden

```
Akku (BAT+ / J5) ── F1 (PTC 0,25 A) ──┬── TP4054 (U4, Lader)
                                      └── SW2 (Schiebeschalter) ── +4V
+4V ── IC3 (SiP32510, Lastschalter) ── +BATT ──┬── U6 XC6206 3,3 V → +3V3 (nRF, IMU, Digital)
                                               └── U5 XC6206 3,0 V → +3.3VADC (MCP3911 analog)
IC3 EN ← U3 (74AHC1G32, ODER) ← SYS_ON (nRF P0.24)  oder  BT_OUT (Taster SW1 nach +4V)
```

- **SW2** ist ein harter Trennschalter für Lagerung und Versand. Er trennt den Akku von `+4V`.
- **Einschalten:** Ein Druck auf SW1 legt `BT_OUT` auf `+4V`. Über U3 schaltet IC3 ein, und der nRF startet. Der **Bootloader** setzt sofort `SYS_ON` (P0.24) auf High. Damit hält U3 den Lastschalter IC3 auch nach dem Loslassen eingeschaltet.
- **Ausschalten:** Die Firmware setzt `SYS_ON` auf Low. Sobald der Taster losgelassen ist, schaltet IC3 ab.
- **Taster lesen:** `BT_OUT` geht über R17 (22 kΩ) und R21 (100 kΩ nach GND) an **P0.27**. Der Teiler hält die Spannung bei 4,2 V unter etwa 3,44 V.
- **Akkuspannung:** R19 (200 kΩ) und R20 (100 kΩ) teilen `+BATT` im Verhältnis 1:3 auf **P0.02/AIN0**.

### Laden

- **Ladechip:** Der TP4054 (U4) lädt mit etwa **120 mA** (R18 = 8,2 kΩ). Er hängt direkt am Akku, **vor** SW2; Laden geht also in beiden Schalterstellungen.
- **Grüne LED D4** (neben der USB-Buchse):
  - **an:** Akku wird geladen,
  - **aus bei steckendem USB:** Akku voll (4,2 V),
  - ohne USB immer aus.
- **Tiefentladung:** Unter etwa 2,9 V lädt der TP4054 zuerst mit einem Zehntel des Stroms vor. Die LED leuchtet dabei trotzdem.
- Die RGB-LED D2 wird von der Firmware gesteuert und zeigt nichts zum Laden an.

## 4. Das Ein/Aus-Problem und der Bootloader-Fix

Dieser Abschnitt beschreibt den alten Bootloader, den es seit dem Umstieg auf Nordics Stack nicht mehr gibt. Der neue Bootloader hält `SYS_ON` (P0.24) gleich als Erstes (`bootloader/main.c`), damit tritt das Problem nicht mehr auf. Die Ursache bleibt hier stehen, weil jede künftige Firmware und jeder künftige Bootloader dieselbe Selbsthaltung braucht.

### Symptom

Das Board blieb nur an, solange der Taster gedrückt war. Als Notlösung wurde der Taster überbrückt und die Tasterauswertung in `main.c` auskommentiert.

### Ursache

Der Bootloader (`uECG_bootloader`, `main.c`, `main()`) erkennt die Board-Version an **P0.22**. Er aktiviert dort einen Pull-up und liest den Pin:

- **P0.22 auf GND → „v5“:** Er setzt `SYS_ON` (P0.24) sofort, der Taster liegt auf P0.27.
- **P0.22 offen → „v4“:** Er setzt `SYS_ON` **nicht**. Den Taster sucht er auf P0.26 mit Pull-up.

Bei **v4.5** liegt nRF-Pin 27 (P0.22) auf GND. Bei **v4.52 ist Pin 27 offen**; GND liegt stattdessen auf Pin 23 (P0.20) und Pin 28 (P0.23).

Der Bootloader hält v4.52 deshalb für v4. Dann passiert Folgendes:

1. `SYS_ON` wird nicht gesetzt. Das Board bleibt nur an, solange der Taster gedrückt ist.
2. P0.26 ist auf v4.52 ebenfalls offen und liest wegen des Pull-ups immer „gedrückt“. Der Bootloader geht deshalb nach 5 s in den BLE-Update-Modus (die LED an P0.08 blinkt langsam, auf v4.52 rot) und startet die App erst nach **60 s**.

### Durchgeführte Messungen (Board stromlos bzw. Taster gehalten)

- Durchgang von nRF-Pin 29 (SYS_ON) zu U3 Pin 1: vorhanden. Die Vias im SYS_ON-Pfad sind also in Ordnung.
- Mit gehaltenem Taster liegen SYS_ON bei etwa 3,3 V, U3-Ausgang und IC3-EN bei etwa Akkuspannung.

Damit ist die Haltelogik in der Hardware in Ordnung; die Ursache liegt im Bootloader.

### Fix (umgesetzt)

In `uECG_bootloader/ultimate_bootloader_wBLE/main.c` gibt es jetzt `#define UECG_FORCE_V5`:

- Die Versionserkennung wird übersprungen, `uecg_version = 5` ist fest gesetzt.
- Der Eingangspuffer von P0.22 wird abgeschaltet, ohne Pull-up.
- Diese Bootloader-Version ist **nur für PCB v4.5/v4.52** gedacht.

**Stand:**

- Gebaut: 15.216 Byte Code plus 96 Byte Daten, belegt `0x0000–0x3BD0` und passt damit in die 16 KB.
- Am 15.12.2026 geflasht und per `verify_image` geprüft.
- App-Bereich ab `0x4000` byteweise mit der Sicherung verglichen: unverändert.
- **Noch nicht geprüft**, weil der Akku leer war (etwa 2,7 V): ob das Board nach kurzem Tastendruck allein an bleibt. Die Taster-Lötbrücke ist entfernt.

**So testet man es:** Taster **kurz** drücken (unter 5 s). Das Board muss an bleiben, und die App zeigt ihre Farbsequenz (rot, grün, blau). Hält man den Taster länger als 5 s, geht der Bootloader absichtlich in den Update-Modus.

### Alternative ohne neuen Bootloader

Eine Lötbrücke zwischen nRF-Pin 27 (P0.22) und Pin 28 (GND) hat dieselbe Wirkung. Die Pins liegen nur 0,4 mm auseinander. Pin 26 (SWDIO) und Pin 29 (SYS_ON) liegen direkt daneben und dürfen nicht mitgebrückt werden. Die Lage zeigt `hardware-v4.52/versions-pin-p022.html`.

## 5. Firmware-Änderungen

Alle Änderungen liegen in `uECG_v5` und sind **noch nicht committet**. Die neue App ist **noch nicht geflasht**; auf dem Board läuft noch die alte App mit auskommentierter Tasterlogik.

1. **Tasterlogik wieder aktiv** (`main.c`, Hauptschleife):
   - kurz drücken (< 0,5 s) ruft `process_btn_short()` auf,
   - mittel drücken (0,5–2 s) ruft `process_btn_long()` auf,
   - länger als 2 s gedrückt und dann loslassen schaltet aus: LEDs aus, `board_power_off()` (SYS_ON auf Low), danach wartet die Firmware.
   - Bleibt die Versorgung trotzdem bestehen (z. B. Taster überbrückt), startet der Watchdog das Board nach 4 s neu.
   - **Neu:** `btn_armed`. Ein Tastendruck zählt erst, wenn der Taster seit dem Start einmal losgelassen war. Der Druck zum Einschalten kann das Board also nicht gleich wieder ausschalten.
2. **`mcp3911.c`:** fehlendes `#include "spim_functions.h"` ergänzt (implizite Deklarationen von `spi_*`).
3. **Neue Bedienung** (`ui.c/.h`, 15.12.2026, geflasht): ersetzt die Tasterlogik aus Punkt 1. Kurz drücken zeigt nur den Status, 2 s halten schaltet aus. Doppelklick (Funkmodus) und mittlerer Druck (EMG) sind entfallen. Details in `docs/bedienung.md`.
4. **Unverändert, aber wichtig zu wissen:**
   - `board_config.c` setzt die Board-Version fest auf 5. Die Pin-Erkennung über P0.22 ist dort schon auskommentiert; die App ist also nicht betroffen.
   - **Abschaltung bei schwachem Akku:** Liegt die gemessene Akkuspannung nach mehr als 10 s Laufzeit unter **3200 mV**, blinkt die LED 5× langsam rot (vorher 20× schnell), und die Firmware ruft `board_power_off()` auf (`main.c`, Akku-Update in der Hauptschleife). Mit leerem Akku schaltet sich das Board also nach etwa 10 s selbst ab. Das ist kein Fehler.

## 6. Bauen, Flashen, Sichern, Wiederherstellen

### Toolchain

Die Homebrew-`arm-none-eabi-gcc` hat keine newlib (`stdint.h` fehlt). Gebaut wird deshalb im Container aus `uECG/docker/Dockerfile` (Ubuntu, GCC 14):

```bash
cd ~/code/sicksinus-suite/uECG && podman build -t arm-none-eabi-gcc docker/
```

### Firmware bauen

```bash
cd ~/code/sicksinus-suite/uECG && ./scripts/fetch-nrf5-sdk.sh   # einmal
podman run --rm -v "$PWD":/data arm-none-eabi-gcc sh -c "cd uECG_v5 && make clean && make"
```

Ergebnis: `uECG_v5/build/uECG5_sd.hex`. Auf den Sensor kommt die Firmware nur als signiertes Update aus der App: `../sicksinus/scripts/bundle-uecg-firmware.sh` baut sie, signiert sie mit dem Schlüssel aus dem Schlüsselbund des Macs und legt sie in die App. Per Kabel allein lässt sich die App nicht aufspielen: Der Bootloader prüft sie gegen die Prüfsumme in seinen Einstellungen und startet eine fremde nicht.

### Bootloader bauen

```bash
cd ~/code/sicksinus-suite/uECG && podman run --rm -v "$PWD":/data arm-none-eabi-gcc sh -c "cd bootloader && make"
```

Ergebnis: `bootloader/_build/nrf52832_xxaa_s132.hex`, ab `0x78000`. `scripts/flash-nordic-stack.sh` baut ihn selbst.

### ST-Link

Das Board muss eingeschaltet sein. Ist der 3,3-V-Pin des ST-Link mit angeschlossen, versorgt er das Board aber mit: Es läuft dann auch bei offenem Lastschalter weiter, und die Akkumessung zeigt etwa 3,2 V, die über den Spannungsregler rückwärts eingespeist werden (am 15.12.2026 und 16.12.2026 so beobachtet; die App zeigt dann einen fast leeren Akku). Für Messungen nur SWDIO, SWCLK und GND anschließen, und den ST-Link nach dem Flashen abziehen.

Taster SW1: Am 15.12.2026 schaltete er nicht mehr, vermutlich wegen Flux von der Lötbrücke. Mit Isopropanol gespült und mehrmals gedrückt, danach ging er wieder. Messpunkte für den Strompfad vom Akku bis zum Lastschalter: `hardware-v4.52/akku-strompfad.html`.

Gebraucht wird der ST-Link nur noch für den Umstieg und als letzter Ausweg (z. B. ein verlorener Signier-Schlüssel, ADR 0011).

### Umstieg auf Nordics Stack (einmal pro Sensor)

Ab dem Umstieg (Workspace `plans/done/NORDIC_BLE_STACK.md`, ADR 0011) laufen auf dem Chip Nordics SoftDevice S132, der Secure-DFU-Bootloader aus `bootloader/` und die Firmware aus `uECG_v5/`. Danach kommen Updates nur noch aus der App, ohne Taster und ohne Kabel. Der Umstieg selbst braucht einmal den ST-Link:

1. Den ST-Link anschließen (SWDIO, SWCLK, GND, 3,3 V) und den Sensor einschalten.
2. `scripts/flash-nordic-stack.sh` ausführen. Das Skript sichert zuerst den kompletten Flash und den UICR nach `flash_backup/` (Dateinamen mit Datum und Uhrzeit). Ist die Sicherung unvollständig, bricht es ab, bevor es etwas löscht. Dann löscht es den Chip und schreibt SoftDevice und Bootloader.
3. Die LED leuchtet rot: Der Bootloader wartet auf Firmware.
4. In der App unter „Sensor“ erscheint „uECG update“ mit dem Hinweis, dass er auf seine Firmware wartet. Antippen: Die App spielt die Firmware auf (etwa eine Minute).
5. Danach startet die Firmware. Der Sensor hat jetzt eine andere Bluetooth-Adresse als vorher: In der App unter „Sensor“ den uECG neu auswählen.

Die Einstellungen auf dem Sensor (z. B. der Hautkanal) gehen beim Umstieg verloren und stehen wieder auf Standard, weil ihre Flash-Seite an eine andere Adresse gewandert ist.

Zurück zum alten Stand: wie unten, mit der Sicherung, die das Skript angelegt hat.

### Sicherung und Wiederherstellung

In `~/code/sicksinus-suite/uECG/flash_backup/` liegen:

- `uecg_flash_backup_2026-12-15.bin`: kompletter Flash, 512 KB, ab `0x0`. Enthält den Original-Bootloader und die damalige App.
- `uecg_uicr_backup_2026-12-15.bin`: UICR, 1 KB ab `0x10001000`.

Den kompletten Originalzustand wiederherstellen:

```bash
openocd -f interface/stlink.cfg -f target/nrf52.cfg -c init -c "reset halt" -c "flash write_image erase flash_backup/uecg_flash_backup_2026-12-15.bin 0x0" -c "verify_image flash_backup/uecg_flash_backup_2026-12-15.bin 0x0" -c "reset run" -c exit
```

## 7. Änderungen am KiCad-Design

In `uECG_pcb/uECG_v4_52_lsm_tlv`, **nicht committet**. Die Originaldateien lagen nur in einem temporären Ordner und sind nicht mehr sicher vorhanden. Der alte Stand lässt sich mit `git diff` und `git checkout` wiederherstellen.

1. **Vias:** 93 von 147 Vias sind von 0,3/0,4 mm auf 0,3/0,5 mm vergrößert; JLCPCB verlangt bei 2 Lagen mindestens 0,5 mm. **54 Vias bleiben bei 0,4 mm**, weil dort kein Platz ist. Sie liegen vor allem am ADC-Eingang (x 104–122, y 92–98) und um U8/U9 (x 127–132, y 102–106) und müssen für JLCPCB von Hand neu geroutet werden. Die Netzklasse steht jetzt auf 0,5 mm.
2. **Net-Tie GC1 (GND/GNDA):** Der Footprint heißt jetzt `NetTie_0R_SHUNT` und hat die Pad-Gruppe „1, 2“ und Attribut SMD. Die DRC-Fehler für Kurzschluss, Abstand und Lötstopp-Brücke sind damit weg.
3. **R24, 100 kΩ, SYS_ON nach GND:** im Schaltplan und auf dem Board bei (114,9 / 98,3) direkt auf der SYS_ON-Leiterbahn. Er macht das Abschalten robuster. Die Ursache des Ein/Aus-Problems war er nicht; die lag im Bootloader.
4. **Format:** Das Board ist im KiCad-6-Format geblieben (bearbeitet als Text). KiCad 10 öffnet es ohne Probleme.

Stand nach den Änderungen:

- **ERC:** keine neuen Fehler. Die 32 alten „Fehler“ sind fehlende No-Connect-Flags und PWR_FLAGs.
- **DRC:** keine offenen Verbindungen. Weiterhin offen:
  - 4× Thermal mit nur einem Steg,
  - 2× Abstand Pad zu Bohrung an J2,
  - Courtyard-Überlappung D1/C9,
  - J2 ist als SMD markiert, hat aber Bohrungen.

**Für die nächste Revision fehlt noch:** nRF-Pin 27 (P0.22) auf GND legen, wie bei v4.5. Dann läuft auch der Original-Bootloader wieder richtig.

## 8. Offene Punkte und bekannte Probleme

### Hardware und Design

- [ ] P0.22 auf GND legen (siehe oben).
- [ ] Die 54 kleinen Vias neu routen, falls bei JLCPCB bestellt wird.
- [ ] Die Werte von R11–R14 enthalten ein **kyrillisches „М“** („10М“). Durch ein lateinisches M ersetzen, sonst scheitert der Abgleich der Stückliste.
- [ ] No-Connect-Flags und PWR_FLAGs setzen, damit der ERC sauber ist.
- [ ] Die Labels `CH0-` und `CH1-` hängen am selben Netz. Prüfen, ob das gewollt ist.
- Geprüft und in Ordnung:
  - Pinbelegungen von SiP32510, TLV271, XC6206, 74AHC1G32 und TP4054,
  - Footprint des LSM6DS3,
  - nRF-Beschaltung (DC/DC 10 µH + 15 nH, DEC-Kondensatoren, Quarz mit 12 pF, Antennenanpassung),
  - Schaltplan und Board stimmen Pin für Pin überein.

### Firmware

- [ ] **EKG-Änderungen flashen und testen** (siehe unten).
- [x] **Treiber für den LSM6DS3TR-C** (`lsm6ds3.c/.h`, 15.12.2026, gebaut, noch nicht auf dem Board getestet):
  - `bmi160_init` liest das WHO_AM_I-Register (0x6A). Ist ein LSM6DS3 verbaut, leiten alle `bmi160_*`-Funktionen an `lsm6ds3.c` weiter, und die Daten landen im selben `sBMI160`-Struct. Ältere Boards mit BMI160 laufen unverändert.
  - Einstellungen wie beim BMI160: ±4 g und 500 °/s, beide mit 52 Hz. Gyro und Beschleunigung stehen in derselben Reihenfolge (0x22–0x2D) wie beim BMI160, daher nutzt der Treiber die bestehende Auswertung `bmi160_read_cplt`. Nur der Gyro-Umrechnungsfaktor ist eigen (17,5 m°/s pro LSB).
  - **I2C wird abgeschaltet** (`CTRL4_C` = `I2C_disable`), und das IMU wird in `main.c` jetzt **vor** dem MCP3911 initialisiert. So kann der Sensor den SPI-Verkehr zum ADC nicht mehr als I2C missverstehen.
  - Temperatur, Abschalten und die nicht blockierende Neu-Initialisierung (`reinit`) sind mit umgesetzt.
  - **Auf dem Board prüfen:** Beim Start blinkt kein Rot-Gelb-Fehlercode mehr, und Beschleunigung und Schritte kommen in der App an.
- [ ] Bewegung als Kennzeichen für gestörte EKG-Abschnitte nutzen (die Daten stehen jetzt bereit).
- [ ] Neue App mit Tasterlogik flashen und testen (siehe Abschnitt 5).

### EKG-Artefakte bei Berührung

Beobachtung: Schon leichte Berührung des Geräts erzeugt Ausschläge im EKG, und die Genauigkeit schwankt stark.

Ursachen:

1. **Die Verstärkung war sehr hoch.** Der MCP3911 lief mit Verstärkung 32 und 16 Bit. Eine Verschiebung des Hautkontakts von wenigen 10 mV brachte den ADC an den Anschlag.
2. **CH0+ hat keine DC-Vorspannung.** Nach C6 (10 µF) hängt CH0+ nur an den Leckströmen von D1 (BAV99). Nach einem Sprung kehrt die Grundlinie sehr langsam zurück. Das lässt sich nur in der Hardware beheben.
3. **Der R-Zacken-Detektor hatte keinen Artefaktschutz.** Ein Artefakt
   - erzeugte selbst falsche Herzschläge, weil seine Flanken wie ein R-Zacken aussehen,
   - und setzte die Schwellen `dv_p_peak`/`dv_n_peak` so hoch, dass echte Schläge danach 4–10 s lang unter der Schwelle blieben. Die Schwellen sinken nur mit Faktor 0,9992 pro Sample.

4. **Der Netzfilter hat das Zittern selbst verstärkt.** Das ist die Hauptursache für das Zittern im Rohsignal. Der adaptive 50/60-Hz-Notch in `push_mcp_filter` zieht eine langsam nachgeführte Sinusschwingung ab (Zeitkonstante etwa 0,4 s). Bei einer Berührung
   - macht er aus einem Sprung im Signal selbst ein 50-Hz-Zittern. Simuliert: bei 5.000 Einheiten Sprung etwa 150 Einheiten Spitze-Spitze, über rund 0,5 s. Ein R-Zacken hat etwa 250–300 Einheiten.
   - braucht er etwa 0,5–1 s, bis er stärkeres Brummen durch die Hand nachgeführt hat. Bis dahin geht es fast ungefiltert durch.
   - Oberwellen (100/150 Hz) filtert er nie.

**Umgesetzt (15.12.2026, noch nicht committet, noch nicht auf dem Board getestet):**

- **Netzfilter** (`mcp3911.c`, `mains_comb`):
  - Statt des adaptiven Notch mittelt ein Kammfilter über genau eine Netzperiode: 19,52 Samples bei 50 Hz, 16,27 bei 60 Hz. Damit verschwinden 50 Hz und alle Oberwellen sofort, und bei Sprüngen schwingt nichts nach.
  - Die alten Sinus-Schätzer entscheiden nur noch, ob 50 oder 60 Hz anliegen, mit Hysterese.
  - Simuliert mit Sprung, dreifachem Brummen und 150-Hz-Oberwelle: Nach 1–2 s bleiben **5 statt 414** Einheiten Restzittern übrig. Direkt bei der Berührung ist es nur während der 20 ms des Fensters kurz unruhig.
  - Preis: Der R-Zacken wird etwa 15 % flacher, und hochfrequente Anteile über etwa 25 Hz werden gedämpft. Für Herzfrequenz und HRV spielt das keine Rolle.
- **ADC** (`mcp3911.c/.h`):
  - CH0 läuft mit Verstärkung 8 statt 32 und beide Kanäle mit 24 statt 16 Bit. Der SPI-Lesezugriff ist entsprechend 6 statt 4 Byte lang.
  - Die Werte werden auf die alten Einheiten zurückgerechnet (`MCP_ECG_GAIN_SCALE`). App und Schwellen sehen also dieselben Zahlen, aber der Messbereich ist 4× größer, bei gleicher Auflösung.
  - Für die Funkübertragung werden die Werte auf int16 begrenzt (`clamp_int16` in `ecg_processor.c`).
- **Artefaktschutz** (`r_detector.c`):
  - Der Detektor lernt die typische Größe eines R-Zackens aus bestätigten Schlägen (`r_amp`).
  - Ist eine Flanke mehr als 5× so groß (`ARTIFACT_RATIO`) oder ist der ADC am Anschlag, gilt das als Artefakt. Dann werden bis 300 ms danach (`ARTIFACT_HOLD_MS`) keine Schläge erkannt.
  - Das RR-Intervall über das Artefakt hinweg wird verworfen.
  - Danach starten die Schwellen bei 0,6 × `r_amp`, statt langsam von der Artefaktgröße herunterzusinken.
  - Dauert ein „Artefakt“ länger als 3 s ohne Übersteuerung, lernt der Detektor die Zackengröße neu (`ARTIFACT_RELEARN_MS`). Das greift, wenn das Signal selbst dauerhaft größer geworden ist.

**Test mit dem Replay-Tool:**

- **Testsignal:** synthetisches EKG, 4 min bei 976 Hz, 298 bekannte Schläge, dazu 11 simulierte Berührungen mit 3.000 bis 60.000 Einheiten Sprung.

| | RR gesamt | falsche RR | Erholung nach Berührung |
|---|---|---|---|
| Alt, 16 Bit/x32 | 215 | 7 | 4,4–9,6 s |
| Neu, 24 Bit/x8 | 265 | 0 | 1,3–2,2 s |

- **Ohne Artefakte:** beide Versionen 296/296 korrekt.
- **Echte Aufnahmen** (`data/ecg_5m.csv`): Die Ergebnisse sind identisch, der Schutz löst also nicht fälschlich aus.

**Auf dem Board prüfen:**

1. Kommen nach dem Flashen plausible EKG-Werte in der App an? Sind die 24-Bit-Lesung und die Skalierung richtig, liegt die Amplitude im gleichen Bereich wie vorher.
2. Gerät anfassen: Die Herzfrequenz darf nicht springen, und nach etwa 2 s kommen wieder Schläge.

**Noch offen:**

- [ ] Auf der echten Aufnahme `data/ecg_5m.csv` erkennt der Detektor nur etwa die Hälfte der Schläge (Median-RR etwa 1,2 s, sichtbar sind etwa 0,7 s). Die Aufnahme kam in Paketen mit Lücken und hat nicht 976 Hz (etwa 355 Samples/s). Für eine echte Bewertung braucht es eine Aufnahme mit voller Rate direkt vom Gerät, idealerweise mit Berührungen.
- Korrektur: Ein 10-MΩ-Widerstand von CH0+ nach CH0− ist **nicht** nötig. Der MCP3911 hat selbst nur etwa 36–38 kΩ Eingangswiderstand (Verstärkung 8–16; bei langsamerem ADC-Takt mehr), zusammen mit C6 ergibt das einen Hochpass um etwa 0,4 Hz.
- Reibung an Kleidung: Die Ursache ist die unsymmetrische Eingangsschaltung, siehe das Konzept für v4.6 in `uECG_pcb/docs/v4.6-konzept.md`.

## 9. Board-Ansichten und Messpunkte

In `hardware-v4.52/`:

- `board-top-render.png`: fotorealistische Draufsicht auf die Bestückungsseite (aus KiCad gerendert, Originalstand ohne R24).
- `versions-pin-p022.html`: Lage von nRF-Pin 27 (P0.22) und Pin 28 (GND) für die alternative Lötbrücke.
- `sys-on-messpunkte.html`: Messpunkte für die Ein/Aus-Diagnose (U3 Pin 1, Punkt X auf der SYS_ON-Leiterbahn, U3 Pin 4, IC3 EN, GND-Pad), dazu der Weg für eine Drahtbrücke.

Die HTML-Dateien enthalten die Bilder eingebettet und lassen sich direkt im Browser öffnen.
