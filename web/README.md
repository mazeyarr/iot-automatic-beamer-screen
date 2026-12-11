# Bioscoopscherm van Mazeyar — ESP32-WROOM-32

De ESP32 bestuurt de motor, leest Hall-pulsen en de dubbele eindschakelaar, bewaart de kalibratie en biedt een HTTP-interface op het lokale wifi-netwerk. De webapp toont de actuele status en behoudt uitrollen, oprollen, nulzoeken, stoppen, fout herstellen, magneetkalibratie, uitrolafstand en ledtests.

## Firmware instellen

1. Installeer in Arduino IDE **esp32 by Espressif Systems** (getest met core 3.0.3). Kies **ESP32 Dev Module** voor een gangbaar ontwikkelboard met ESP32-WROOM-32.
2. Controleer het aansluitoverzicht hieronder. Zet voor een eerste test `MOTOR_ENABLED = false` in de sketch of koppel de motorvoeding los. De standaardwaarde is `true`: na een geconfigureerde herstart begint de ESP32 automatisch nul te zoeken. Zonder wifi-configuratie blijft de motor tijdens de installatiefase stil.
3. Kies in Arduino IDE **ESP32 Dev Module** uit **esp32 by Espressif Systems**, niet Arduino Uno, WROOM-DA of ESP32-S3. Selecteer de USB-seriële poort van het board; op de getoonde Mac verschijnen `/dev/cu.usbserial-0001` en `/dev/cu.SLAB_USBtoUART` met dezelfde CP2102-identificatie. Upload `mazeyar_iot_beamer_screen.ino` via USB en open de seriële monitor op 115200 baud.

## Wifi voor het eerst instellen

1. Zonder opgeslagen wifi-configuratie toont de seriële monitor `Installatiewifi: Bioscoopscherm van Mazeyar` en `http://192.168.4.1`. Heb je die regels gemist, reset dan het board met de seriële monitor open.
2. Verbind je telefoon of computer met dat access point met wachtwoord `mazeyar.nl`. De installatiewizard kan automatisch openen; open anders handmatig `http://192.168.4.1/setup`.
3. Kies een gevonden 2,4 GHz-netwerk of typ de netwerknaam, vul het wachtwoord in en kies **Verbinden**. De gegevens gaan via de installatiewifi rechtstreeks naar de ESP32; ze staan niet in broncode of repository.
4. Maak in het volgende scherm een gebruikersnaam en wachtwoord van minimaal 12 tekens aan. Wacht zo nodig tot het nulzoeken en de motor gestopt zijn. Hierna toont de wizard het adres op je thuisnetwerk. Ga terug naar je thuiswifi, open dat adres en log in. Het installatie-accesspoint sluit twee minuten na het aanmaken van het account.

Had de ESP32 al wifi voordat deze firmware is geïnstalleerd, dan blijven de wifi-instellingen normaal bewaard. Zolang er nog geen account is, opent de ESP32 de installatiewifi opnieuw. Verbind daarmee en open `http://192.168.4.1/setup` om het account aan te maken. OTA en de bedienings-API zijn tot die tijd niet beschikbaar. Tijdens deze eerste accountinstallatie kan iedereen die binnen bereik is en het vaste installatiewifi-wachtwoord kent het account aanmaken; voer dit direct uit op een vertrouwde plek.

De ESP32 slaat netwerknaam en wachtwoord pas na een geslaagde verbinding als één blok in NVS op. Dat blijft normaal bewaard na stroomuitval en een gewone firmware-upload. Bij een onbereikbaar opgeslagen netwerk start na 90 seconden opnieuw een installatiewifi. Een volledige flash-wisactie verwijdert de configuratie.

## Firmware bijwerken via wifi (OTA)

1. De ESP32 moet deze OTA-firmware eenmaal via USB hebben ontvangen. Het uploadscript compileert daarna voor **ESP32 Dev Module**, flashgrootte **4 MB** en **Default 4MB with spiffs (1.2MB APP/1.5MB SPIFFS)**. Laat bestaande NVS-instellingen staan; gebruik geen volledige flash-wisactie. Een ander partitieschema kan bestaande gegevens verplaatsen of wissen.
2. Stel zo nodig eerst wifi in. Zodra wifi verbonden is en de motor stilstaat, maakt de ESP32 de OTA-code aan. Open de webapp, verbind en kies **Firmware bijwerken via wifi → Toon OTA-code**. De code verschijnt ook op de seriële monitor op 115200 baud; deel de seriële uitvoer niet ongefilterd. Een fabrieksreset of volledige flash-wisactie wist de code; na de nieuwe wifi-installatie wordt een nieuwe gemaakt.
3. Zorg dat de Mac en ESP32 hetzelfde lokale netwerk kunnen bereiken. Voer vanuit de projectmap het volgende commando uit en typ de OTA-code bij de verborgen prompt. Gebruik het actuele IP-adres van de ESP32 uit de webapp of seriële log. `sudo` is niet nodig.

   ```sh
   python3 tools/upload_ota.py 192.168.1.162
   ```

Het script bouwt de webapp opnieuw in de firmware, compileert de sketch en gebruikt de werkende directe ArduinoOTA-overdracht via TCP-terugpoort 3233. De OTA-code komt niet in de opdrachtregel of in een bestand. Als `web/node_modules` ontbreekt, voer eenmaal `cd web && npm ci` uit. Arduino IDE met **esp32 by Espressif Systems** core 3.0.3 moet geïnstalleerd zijn; het script gebruikt de meegeleverde `arduino-cli` en `espota.py`.


De ESP32 neemt OTA alleen in behandeling als de motor en diagnosebeweging stilstaan. Tijdens de overdracht staan de motoruitgangen uit; na een geslaagde update herstart het apparaat en zoekt het zoals gebruikelijk opnieuw nul. Houd de mechaniek vrij. Bij een onderbroken overdracht blijft normaal de vorige firmware opstartbaar. Een geldige maar defecte nieuwe firmware kan alsnog USB-herstel vereisen: automatische functionele rollback is niet ingericht. De ESP32 heeft ook zonder USB-dataverbinding een stabiele voeding nodig.

Bij `OTA mislukt (code 3)` heeft de ESP32 tijdens de overdracht te lang geen gegevens ontvangen. De firmware gebruikt een ontvangsttimeout van vijf seconden. Op 11 december 2026 is een volledige directe OTA-overdracht met ESP32-core 3.0.3 en TCP-terugpoort 3233 op deze hardware geslaagd; de ESP32 was na herstart opnieuw bereikbaar. De gewone netwerk-upload vanuit Arduino IDE bleef op deze Mac na authenticatie vastlopen. De tijdelijke lokale IDE-overrides zijn verwijderd. De seriële monitor toont de voortgang per ongeveer tien procent.

Voor diagnose van een al gebouwde `.ino.bin` blijft `tools/upload_ota_diagnose.py` beschikbaar. De normale route is `tools/upload_ota.py`, zodat de geüploade firmware altijd uit de actuele projectbron wordt gebouwd.

Voor de OTA-code en motorbediening is een account nodig. De webapp gebruikt echter HTTP: het accountwachtwoord, sessietoken en de OTA-code kunnen op de verbinding worden onderschept. ArduinoOTA versleutelt of ondertekent de firmware evenmin. Gebruik een uniek wachtwoord, uitsluitend een vertrouwd lokaal netwerk en stel de webapp en OTA-poort niet bloot aan internet.

De installatiewifi gebruikt het vaste WPA2-wachtwoord `mazeyar.nl`. Iedereen die dit wachtwoord kent en binnen bereik is, kan tijdens de installatie toegang krijgen tot het accesspoint. De gewone ESP32-NVS is zonder ingeschakelde flash/NVS-encryptie **niet beschermd tegen iemand die de fysieke flash kan uitlezen**. De huidige opzet beschermt het wachtwoord tegen opname in de repository en tegen meelezen op een open installatiewifi, maar biedt geen bescherming tegen fysieke toegang tot het board.

## Webapp openen

Open op een computer of telefoon in hetzelfde lokale netwerk het `http://`-adres uit de seriële monitor. Log in met het aangemaakte account. Met **Onthoud mij op deze browser** blijft een willekeurige toegangstoken in de browser bewaard; zonder die optie geldt die alleen voor de browsersessie en tot de ESP32 herstart. Er is geen betrouwbare browserapparaat-ID nodig. De ESP32 bewaart alleen de tokenhash. Per soort sessie zijn maximaal vier browsers tegelijk geldig; bij een vijfde kan een bestaande sessie vervallen. Uitloggen trekt de sessie in; de dertigsecondenreset wist account en alle sessies samen met de andere instellingen. De app vraagt de actuele status elke seconde op.

Wil je de webapp wijzigen, gebruik dan Node.js 20.19+ of 22+ en start in de map `web` de ontwikkelserver. Geef hierbij het IP-adres van de ESP32 door; de ontwikkelserver stuurt `/api` door naar dat adres:

```sh
npm install
BEAMER_DEVICE_URL=http://192.168.1.100 npm run dev
```

Na wijzigingen bouw je de webapp opnieuw in de firmware en upload je de sketch:

```sh
npm run build:firmware
```

Dit commando maakt `mazeyar_iot_beamer_screen/web_assets.h` met gecomprimeerde webbestanden. Het bestand is in de repository opgenomen, zodat een gewone firmware-upload de webapp al bevat.

Het accountwachtwoord wordt met een willekeurige salt en PBKDF2-HMAC-SHA256 in NVS opgeslagen. NVS is niet versleuteld tegen fysieke uitlezing. Via de herstelde installatiewifi moet je eerst het bestaande account bevestigen voordat je wifi opnieuw kunt instellen. Is het accountwachtwoord vergeten, dan is de dertigsecondenreset nodig; die wist ook wifi, OTA-code en kalibratie-instellingen.

## Aansluitschema

Het actuele schema van de door Mazeyar beschreven bedrading staat in [domain/aansluitschema.md](../domain/aansluitschema.md). De bevestigde componenten staan in [domain/componenten.md](../domain/componenten.md). Het schema legt de huidige 5V-aansluiting op HW-039 `VCC`, `R_EN` en `L_EN` vast en vermeldt afzonderlijk wat elektrisch nog niet is geverifieerd.

## HTTP-interface

De antwoorden blijven machineleesbare `BEAMER|1|`-regels. `GET /api/state` geeft de volledige actuele status. `POST /api/command` accepteert `application/x-www-form-urlencoded` met `command` en, voor `m`, `d` of `t`, ook `value`. Voor deze routes en het ophalen van de OTA-code is een geldig sessietoken in `Authorization: Bearer …` nodig; POST gebruikt ook `X-Beamer-UI: 1`. De POST geeft een `ACK` of `NACK` plus de actuele status terug. De webapp gebruikt dezelfde opdrachten:

| Opdracht | Werking |
| --- | --- |
| `q` | Status opvragen. |
| `e`, `r`, `h` | Uitrollen, oprollen, nulpositie zoeken. |
| `s`, `c` | Veilige foutstop en fout herstellen. |
| `k` | Magneetkalibratie. |
| `m` + 2–32 | Magneten per omwenteling. |
| `d` + 1–3600 | Uitroldoel in graden. |
| `t` + 1–320 | Uitroldoel in Hall-pulsen. |
| `1`, `2`, `3`, `p` | Rood, groen, blauw en retourtest. |
| `a`, `z` | Magneetdiagnostiek aan- en uitzetten. |
| `+`, `-` | Eenmalig maximaal 250 ms langzaam uitrollen of oprollen in diagnosemodus. |

Instellingen worden in de ESP32-NVS bewaard. Na herstart blijft de kalibratie bestaan, maar de positie is onbekend en de ESP32 zoekt opnieuw nul. De stopopdracht zet `ERROR_MANUAL_STOP`; daarna is expliciet herstel nodig. De Hall- en bewegingslimieten uit de bestaande toestandsmachine blijven van kracht.

## Geraadpleegde hardwaredocumentatie

- [Espressif ESP32-WROOM-32 datasheet](https://documentation.espressif.com/esp32_wroom-32_datasheet_en.pdf)
- [Espressif GPIO-overzicht](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/gpio.html)
- [Nexperia 74HC/HCT244 datasheet](https://assets.nexperia.com/documents/data-sheet/74HC_HCT244.pdf)
- [Infineon BTS7960 datasheet](https://www.infineon.com/assets/row/public/documents/10/57/infineon-bts7960-ds-en.pdf)
- [Espressif Preferences/NVS](https://docs.espressif.com/projects/arduino-esp32/en/latest/libraries/preferences.html)
- [KW-1879 productgegevens](https://www.kiwi-electronics.com/en/magnetic-sensors-377/hall-effect-sensor-unipolar-3v-to-28v-3605)
- [Diodes AH3363Q datasheet](https://www.diodes.com/datasheet/download/AH3363Q.pdf)
