# Huidig aansluitschema

Dit schema volgt de **door Mazeyar beschreven bedrading**. Het bevat geen zekering, condensator, buckconverter, niveauomzetter of weerstanden op RPWM/LPWM. GPIO-nummers komen uit de huidige ESP32-firmware. De afzonderlijke GPIO-draden zijn niet aan een foto of meting gecontroleerd; het schema toont hun aansluiting volgens die firmware. De door Mazeyar expliciet bevestigde afwijkingen staan hieronder en in `componenten.md`.

```text
ESP32-WROOM-32-ontwikkelboard           ONDERDEEL

USB van Mac ─────────────────────────── ESP32 USB-aansluiting

3V3  ────────────────────────────────── KW-1879 pin 1 (VDD)
GND  ────────────────────────────────── KW-1879 pin 2 (GND)
GPIO27 ──────────────────────────────── KW-1879 pin 3 (OUTPUT)
3V3 ── Hall-pull-upweerstand ────────── KW-1879 pin 3 / GPIO27

GPIO32 ──────────────────────────────── eindschakelaar NC
GPIO33 ──────────────────────────────── eindschakelaar NO
GND    ──────────────────────────────── eindschakelaar COM

GPIO16 ── 470 Ω ──|>|────────────────── GND  rood
GPIO17 ── 470 Ω ──|>|────────────────── GND  groen
GPIO18 ── 470 Ω ──|>|────────────────── GND  blauw
          anode   kathode

GPIO25 ──────────────────────────────── HW-039 RPWM
GPIO26 ──────────────────────────────── HW-039 LPWM
5V     ──────────────────────────────── HW-039 VCC, R_EN en L_EN
GND    ──────────────────────────────── HW-039 GND

12V voeding + ───────────────────────── HW-039 B+
12V voeding − ───────────────────────── HW-039 B−
12V voeding − ───────────────────────── ESP32 GND (gemeenschappelijke massa)
HW-039 M+ en M− ─────────────────────── de twee motordraden
```

**Ledrijen:** de firmware heeft drie kleuruitgangen. Voor elk aangesloten ledkanaal hoort de genoemde 470 Ω weerstand in serie. Mazeyar heeft 470 Ω gebruikt; of er drie afzonderlijke weerstanden zijn, is nog niet bevestigd.

**Hall-weerstand:** Mazeyar heeft de weerstand gebruikt. De eerder besproken waarde was 4,7 kΩ, maar de werkelijke waarde is nog niet apart bevestigd. De firmware zet ook `INPUT_PULLUP` aan op GPIO27. Voor de AH3363Q-P-B is de pinvolgorde bij zicht op de gemarkeerde zijde en pootjes omlaag: links VDD, midden GND, rechts OUTPUT.

**Open elektrisch punt:** `VCC`, `R_EN` en `L_EN` zitten nu op 5V, terwijl GPIO25 en GPIO26 3,3V-signalen leveren. Dat is een gebruikelijke 5V-voeding voor de HW-039-logica, maar als de specifieke print een **74HC244D** als buffer heeft, is 3,3V op de PWM-ingangen bij 5V buffer-voeding volgens de datasheet niet gegarandeerd HIGH. De bufferchip van Mazeyars print is niet geïdentificeerd en deze combinatie is niet op zijn hardware gemeten. Dit schema legt de huidige bedrading vast; het beweert niet dat die combinatie al elektrisch is gevalideerd.

**Opstarten:** zonder pull-downweerstanden op RPWM en LPWM is de toestand van die ingangen vóór de firmware-initialisatie niet gegarandeerd. De firmware zet de PWM-uitgangen daarna op nul. Omdat `MOTOR_ENABLED = true`, begint de firmware na opstarten met nulzoeken. Houd de 12V-motorvoeding uit tijdens de eerste upload en controle van de aansluitingen.

## Bronnen

- [KW-1879 productgegevens](https://www.kiwi-electronics.com/en/magnetic-sensors-377/hall-effect-sensor-unipolar-3v-to-28v-3605)
- [AH3363Q datasheet](https://www.diodes.com/datasheet/download/AH3363Q.pdf)
- [74HC244 datasheet](https://assets.nexperia.com/documents/data-sheet/74HC_HCT244.pdf)

## Voorgestelde handbediening — nog niet aangesloten

De firmware gebruikt GPIO23 als ingang met interne pull-up. Zodra de twee aansluitingen van het **normaal open maakcontact** met een meting of gegevensblad zijn geïdentificeerd, verbind je die met GPIO23 en ESP32 GND. Controleer eerst dat GPIO23 op dit specifieke ontwikkelboard vrij en bereikbaar is. De knop verbindt GPIO23 bij indrukken met GND; sluit geen voeding op deze ingang aan. Dit is een voorstel, geen bevestigde bedrading.

Op verzoek van Mazeyar nemen we aan dat de knop een led heeft. De functie en polariteit van de pootjes en de stroomopname bij 3,3 V zijn niet vastgesteld. Het maakcontact moet worden doorgemeten en de ledstroom moet geschikt blijken voor GPIO19 voordat de led wordt aangesloten; de aanwezigheid van een geschikte extra weerstand is niet bevestigd.

De firmware reserveert **GPIO19** als PWM-uitgang voor de eventuele knopled (hoog = aan). Dit is alleen een softwarekeuze, geen vastgesteld elektrisch aansluitschema: GPIO19 is nog niet op vrije beschikbaarheid gecontroleerd en de ledspanning, stroom, polariteit en stroombegrenzing zijn onbekend. Sluit de led pas aan nadat die gegevens zijn vastgesteld en is nagegaan of rechtstreekse aansturing door de ESP32 geschikt is.

Op de ontvangen foto is de markering `3-36V R` op de knop zichtbaar. De betekenis daarvan, de stroomopname en de functie en polariteit van de pootjes zijn niet vast te stellen uit deze foto. Of GPIO19 de eventuele led direct kan aansturen blijft onbevestigd.

Onder de aanname dat de led geschikt blijkt voor rechtstreekse GPIO-aansturing is het voorgestelde schema `GPIO19 → led+`, `led− → GND`. Dat is nog niet elektrisch geverifieerd; de markering alleen bevestigt geen polariteit of stroom.
