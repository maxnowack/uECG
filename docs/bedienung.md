# Bedienung: Taster und LED

Stand: 16.12.2026, Firmware `uECG_v5` mit `ui.c` auf Nordics SoftDevice. Das Gerät hat einen Taster und eine farbige LED. Jede Farbe hat genau eine Bedeutung.

| Farbe | Bedeutung |
|---|---|
| Grün | läuft, mit der App verbunden |
| Blau | läuft, wartet auf die App |
| Pink | ein Blitz pro erkanntem Herzschlag |
| Gelb | Akku halb leer (nur bei der Akkuanzeige) |
| Rot | Akku schwach, Fehler oder „jetzt loslassen zum Ausschalten“ |

## Einschalten

Schiebeschalter SW2 auf „an“, dann den Taster kurz drücken und loslassen. Die LED leuchtet **1 s grün**: Das Gerät ist an.

Danach zeigt es **30 s lang jeden Herzschlag** als pinken Blitz. So sieht man gleich, ob die Elektroden gut sitzen.

## Im Betrieb

Solange keine App verbunden ist, blitzt die LED alle 4 s kurz und schwach:

- **blau**: wartet auf die App,
- **zusätzlich rot** direkt danach: Akku unter 3,5 V, bald laden.

Mit der App verbunden bleibt die LED dunkel; Verbindung und Akku zeigt die
App. Grund: Liegt der Sensor nicht auf der Haut, koppelt jeder Blitz ins EKG
ein und sieht dort wie ein Herzschlag aus (Workspace
`plans/SENSOR_OFF_BODY.md`). Ob das Gerät an ist, zeigt ein kurzer Druck
auf den Taster (unten).

Bleibt die LED ohne Verbindung länger als 4 s dunkel, ist das Gerät aus.

## Taster kurz drücken: Status

Kurz drücken (unter 2 s) und loslassen:

1. **Dreimal blinken in Akkufarbe:** grün = voll (ab 3,8 V), gelb = halb (3,5–3,8 V), rot = schwach (unter 3,5 V).
2. Danach **30 s lang Herzschläge** als pinke Blitze.

Kurz drücken ändert nie etwas am Gerät. Man kann also nichts verstellen.

## Ausschalten

Taster gedrückt halten. Nach 2 s leuchtet die LED **dauerhaft rot**. Jetzt loslassen: Das Gerät geht aus.

Die Firmware wartet nach dem Loslassen 0,1 s, bis der Taster nicht mehr prellt. Sonst konnte ein Prellen das Gerät gleich wieder einschalten (kurz grün).

Loslassen vor dem Rot: Dann war es nur ein kurzer Druck (Status), und das Gerät bleibt an.

## Automatisch aus bei leerem Akku

Fällt der Akku unter 3,2 V, blinkt die LED **5× langsam rot**, und das Gerät schaltet sich aus.

## Fehler beim Start

Statt des grünen Leuchtens zuerst rote Blinker, dann grün:

- **3× rot**: EKG-Wandler antwortet nicht.
- **2× rot**: Bewegungssensor antwortet nicht.

Das Gerät läuft danach trotzdem weiter, nur ohne den betroffenen Teil.

## Firmware-Update

Ab dem Umstieg auf Nordics Bluetooth-Stack (`hardware-v4.52.md` §"Umstieg auf Nordics Stack") startet die App ein Update selbst: In der App „Sensor update available“ öffnen, den Sensor neben das Handy legen, fertig. Der Sensor wechselt dafür von allein in den Update-Modus (LED **rot**) und startet danach die neue Firmware. Den Taster braucht man dafür nicht mehr, und es gibt auch keinen Tasten-Weg in den Update-Modus.

Bricht ein Update ab, läuft die bisherige Firmware weiter. Startet eine Firmware ihr Bluetooth nicht, geht sie selbst in den Update-Modus. Dann steht der Sensor in der App unter „Sensor“ als „uECG update“, und ein Tipp darauf installiert die Firmware.

## Was entfallen ist

Die alte Firmware hatte versteckte Modi, die man versehentlich umschalten konnte:

- **Doppelklick** wechselte die Funkart (Bluetooth, zwei Direktfunk-Modi für die uECG-Basisstation), angezeigt durch 3× blau/grün/rot.
- **0,5–2 s drücken** schaltete in einen Muskel-Modus (EMG). Darin zeigte die LED die Muskelaktivität als wechselnde Farben. Das waren die bunten Farben beim Bewegen.
- Beim Start lief Rot-Grün-Blau durch, dann 3× grün.

Das Gerät startet jetzt immer im EKG-Modus mit Bluetooth. Der Code für EMG und Direktfunk ist noch da, nur nicht mehr über den Taster erreichbar.

## Hinweis zum ST-Link

Ist der 3,3-V-Pin des ST-Link angeschlossen, versorgt er das Board. Dann geht es beim Ausschalten nicht aus: Die Firmware startet nach 4 s neu (Watchdog). Ausschalten deshalb ohne ST-Link testen.
