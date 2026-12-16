# Bedienung: Taster und LED

Stand: 15.12.2026, Firmware `uECG_v5` mit `ui.c`. Das Gerät hat einen Taster und eine farbige LED. Jede Farbe hat genau eine Bedeutung.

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

Alle 4 s blitzt die LED kurz und schwach:

- **grün**: mit der App verbunden,
- **blau**: wartet auf die App,
- **zusätzlich rot** direkt danach: Akku unter 3,5 V, bald laden.

Bleibt die LED länger als 4 s dunkel, ist das Gerät aus.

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

## Firmware-Update-Modus

Beim Einschalten den Taster **länger als 5 s** halten: Der Bootloader startet die Bluetooth-Aktualisierung, und die LED blinkt langsam **rot** (schnell, während Daten kommen). Der Bootloader schaltet fest P0.08, und das ist auf Board v4.52 die rote LED; Rot und Blau sind dort gegenüber dem Schaltplan vertauscht (in der Firmware ausgeglichen, `board_config.c`). Nach 60 s ohne Update startet die normale Firmware.

Am sichersten kommt man so in den Modus: Schiebeschalter aus und wieder an, dann den Taster drücken und halten, bis es langsam rot blinkt, und loslassen. Hält man den Taster 6 s, während das Gerät schon läuft, schaltet es aus (siehe oben).

Während es rot blinkt, den Taster nicht noch einmal drücken. Ältere Bootloader wechseln dann in einen Direktfunk-Modus, den die App nicht findet. Der Bootloader ab dem 16.12.2026 kennt diesen Modus nicht mehr; er muss einmal per ST-Link geflasht werden.

## Was entfallen ist

Die alte Firmware hatte versteckte Modi, die man versehentlich umschalten konnte:

- **Doppelklick** wechselte die Funkart (Bluetooth, zwei Direktfunk-Modi für die uECG-Basisstation), angezeigt durch 3× blau/grün/rot.
- **0,5–2 s drücken** schaltete in einen Muskel-Modus (EMG). Darin zeigte die LED die Muskelaktivität als wechselnde Farben. Das waren die bunten Farben beim Bewegen.
- Beim Start lief Rot-Grün-Blau durch, dann 3× grün.

Das Gerät startet jetzt immer im EKG-Modus mit Bluetooth. Der Code für EMG und Direktfunk ist noch da, nur nicht mehr über den Taster erreichbar.

## Hinweis zum ST-Link

Ist der 3,3-V-Pin des ST-Link angeschlossen, versorgt er das Board. Dann geht es beim Ausschalten nicht aus: Die Firmware startet nach 4 s neu (Watchdog). Ausschalten deshalb ohne ST-Link testen.
