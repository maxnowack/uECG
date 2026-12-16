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

## Grenzen

- **Nur 122 Hz.** Über BLE schickt die Firmware das EKG auf 1/8 heruntergerechnet (976,6 Hz → 122 Hz, R-Zacken bleiben als Spitzenwert erhalten). Für die volle Rate müsste die Firmware ein anderes Paketformat senden.
- **Verlustbehaftet.** Ein Paket enthält 13 Werte als gerundete Differenzen zu einem exakten Startwert. Bei steilen Flanken weicht ein Wert um einige Einheiten ab. Weil sich die Pakete überlappen, nimmt das Skript für jeden Wert die genaueste Fassung (simuliert: mittlere Abweichung 1,8 Einheiten, höchstens 46 bei einem Sprung von 3.000).
- Das Format steht in `uECG_v5/data_packing.c` (`data_prepare_ble_conn`, `fill_imu_rr_buf`, `fill_hrv_buf`, `fill_beats_buf`).
