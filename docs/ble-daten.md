# EKG-Daten per Bluetooth am Rechner lesen

Stand: 15.12.2026. Mit `tools/uecg_ble.py` liest man die Daten der Firmware `uECG_v5` direkt am Mac, ohne App.

## Starten

In einem eigenen Terminal (Terminal.app oder iTerm), im Ordner `~/code/sicksinus-suite/uECG`:

```bash
uv run tools/uecg_ble.py
```

- Beim ersten Start fragt macOS, ob das Terminal Bluetooth benutzen darf: erlauben. Ohne diese Freigabe bricht Python sofort ab (Exit-Code 134).
- Das Gerät muss an sein und darf **nicht mit dem Handy verbunden** sein: Ist eine Verbindung aktiv, ist es für andere unsichtbar. Erkennbar am blauen Blitz alle 4 s.
- `uv` lädt die BLE-Bibliothek `bleak` beim ersten Start selbst.

Varianten:

```bash
uv run tools/uecg_ble.py --scan
```

```bash
uv run --with matplotlib tools/uecg_ble.py --plot
```

`--scan` sucht nur und zeigt die gefundenen Geräte. `--plot` zeigt zusätzlich die letzten 8 s EKG live.

Im Terminal erscheint jede Sekunde eine Statuszeile: Anzahl EKG-Werte, verlorene Werte, Herzfrequenz, letztes RR-Intervall, Akku und Schritte. Strg+C beendet die Aufnahme.

## Was gespeichert wird

In `recordings/<Datum_Uhrzeit>/` (nicht im Git):

| Datei | Inhalt |
|---|---|
| `ecg.csv` | `sample, t_s, value`: EKG mit 122 Hz |
| `rr.csv` | `t_s, rr_id, rr_ms, bpm`: ein Eintrag pro erkanntem Schlag |
| `imu.csv` | Beschleunigung und Drehrate (12 Bit), Temperatur, Schritte, Hautwert |
| `hrv.csv` | SDRR, RMSSD, Akku in mV, pNN-Verteilung |
| `beats.csv` | `t_s, beat_id, pos_976, sample, phase`: die vom Sensor erkannten Schläge (Firmware mit Pakettyp 7). `pos_976` ist die Position in ADC-Samples (976 Hz); der Schlag liegt in EKG-Sample `sample` (gleiche Nummerierung wie `ecg.csv`) bei `phase` Achteln |

`sample` ist die laufende Nummer aus der Firmware. Lücken darin sind verlorene Pakete; `t_s` ist die Empfangszeit am Rechner.

## Einstellungen (Pakettyp 8)

Firmware ab Dezember 2026 schickt alle 2 s und nach jedem Einstellungsbefehl ein Paket vom Typ 8 mit ihren Laufzeit-Einstellungen: welche Funktionen an sind (Gyroskop, Hautkanal, Status-Blinken, Prozessor-Schlaf), welche sie kennt, welche im Flash gespeichert sind, wie viele Sekunden sie noch Änderungen annimmt und das Ergebnis des letzten Befehls. Das Skript ignoriert dieses Paket.

Geändert werden die Einstellungen in der App (Einstellungen → Sensor), über die Characteristic `4AC2927D-0469-BD24-286C-ECFBA5CA9000`. Der Sensor nimmt Änderungen nur in den 2 Minuten nach einem **kurzen Tastendruck** an. Eine Änderung gilt sofort; nach dem Ausschalten bleibt sie nur, wenn man sie in der App behält. Das Behalten schreibt eine Flash-Seite und unterbricht das EKG für etwa 85 ms.

Den Prozessor-Schlaf erst ohne Behalten ausprobieren: Bricht die Verbindung ab, den Sensor aus- und wieder einschalten, dann läuft er wieder mit den gespeicherten Einstellungen.

Das Paket enthält auch die Build-ID der Firmware (die ersten 8 Hex-Ziffern des uECG-Commits, 0 bei einem Build mit uncommitteten Änderungen). Weicht sie von der Firmware ab, die die App mitbringt, bietet die App auf dem Startbildschirm ein Update an.

Das Byte-Format steht in `uECG_v5/device_settings.h`; die Tests dazu laufen mit `make test` in `uECG_v5/`.

## EKG mit 488 Hz ohne Lücken (Pakettyp 9)

Neuere Firmware schickt das EKG an eine App, die es abonniert, mit 488 Hz: echt tiefpassgefiltert (flach bis 150 Hz), ohne eingesetzte Spitzenwerte. Je 49 Werte bilden ein Paket von 57 Byte auf der Characteristic `FC7A850D-C1A5-F61F-0DA7-9995621FBD01` (Format 2). Jedes Paket wird genau einmal gesendet. Ein Puffer im Sensor hält 36 s; nach einem Abbruch holt der Sensor nach, verloren geht nur, was länger als 36 s nicht ankam. Das geht nur, wenn das Handy 64-Byte-Pakete erlaubt; sonst kommen die kurzen 122-Hz-Pakete wie bisher. Das Skript wertet nur die kurzen aus. Format: `uECG_v5/ecg_long.h` und `uECG_v5/ecg_stream.h`, Tests mit `make test`.

Das Einstellungs-Paket (Typ 8) enthält außerdem Empfangsstärke, Verbindungsabstand, MTU und Paketlänge; die App zeigt sie unter Einstellungen → Sensor.

## Nachfordern verpasster EKG-Pakete

Fehlt der App ein 488-Hz-Paket, schreibt sie den Befehl `DS_CMD_RESEND` (5) mit bis zu 8 Paket-Nummern auf die Einstellungs-Characteristic. Der Sensor sendet diese Pakete aus seinem 36-s-Puffer vor dem nächsten neuen noch einmal; ein Paket, das nicht mehr im Puffer liegt, entfällt. Der Befehl wirkt auch außerhalb des Tasten-Fensters und schickt keinen Status (Workspace `docs/adr/0010-app-asks-for-missed-ecg-packets.md`, Format in `uECG_v5/device_settings.h`).

## Funk-Diagnose (Pakettyp 10)

Alle 2 s schickt die Firmware ein Paket vom Typ 10 mit Zählern seit dem Start. Die Firmware auf Nordics SoftDevice (Format 3) zählt: vom Handy bestätigte Benachrichtigungen, wegen voller Warteschlange abgelehnte, Verbindungsabbrüche, verlorene ADC-Werte (Datenbereit-Impuls ohne Lesen), zum Senden entnommene und wegen vollem Puffer verworfene EKG-Pakete, nachgeforderte und nachgesendete Pakete, dazu den Rückstand im Puffer und den Grund des letzten Abbruchs. Die Firmware auf `urf_lib` (Format 2) zählte stattdessen Verbindungs-Termine, Termine mit Paket vom Handy, CRC-Fehler und Wiederholungen des Handys. Daran sieht man, wo EKG-Pakete verloren gehen. Die App schreibt die Änderungen ins Log. Format: `uECG_v5/data_packing.c` (`pack_link_stats`).

## Firmware-Update aus der App

1. In der App auf „Sensor update available“ tippen, dann auf „Start“.
2. Sensor ausschalten: Taste 2 s halten, loslassen.
3. Taste erneut drücken und 6 s halten, dann loslassen. Die LED blinkt langsam: Der Bootloader wartet 60 s auf die App.
4. Handy neben dem Sensor lassen. Die Übertragung dauert etwa 3 Minuten; reißt die Verbindung ab, macht die App dort weiter.

Danach startet der Sensor die neue Firmware, und die App meldet die neue Version. Hintergrund und Risiken: Workspace `docs/adr/0006-firmware-update-from-the-app.md`.

## Grenzen

- **Das Skript liest nur 122 Hz.** Die kurzen Pakete tragen das EKG auf 1/8 heruntergerechnet (976,6 Hz → 122 Hz, R-Zacken bleiben als Spitzenwert erhalten). 488 Hz kommen nur in Pakettyp 9, den das Skript nicht abonniert.
- **Verlustbehaftet.** Ein Paket enthält 13 Werte als gerundete Differenzen zu einem exakten Startwert. Bei steilen Flanken weicht ein Wert um einige Einheiten ab. Weil sich die Pakete überlappen, nimmt das Skript für jeden Wert die genaueste Fassung (simuliert: mittlere Abweichung 1,8 Einheiten, höchstens 46 bei einem Sprung von 3.000).
- Das Format steht in `uECG_v5/data_packing.c` (`data_prepare_ble_conn`, `fill_imu_rr_buf`, `fill_hrv_buf`, `fill_beats_buf`).
