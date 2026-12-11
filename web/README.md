# Bioscoopscherm van Mazeyar

**Huidige instelling:** `MOTOR_ENABLED = true` in de sketch. Na upload kan de motor bewegen. Kalibreer draairichting, eindschakelaar en uitrolafstand onder toezicht voordat het scherm belast wordt. Het draadloze uploadpad van de Bluno is niet afgeschermd.

De Beetle Bluno bestuurt de mechaniek. De webapp stuurt versleutelde commando’s via BLE of USB Serial en toont alleen status die daadwerkelijk van de Beetle is ontvangen.

## Starten

Installeer Node.js 20.19+ of 22+ en voer in deze map uit:

```sh
npm install
npm run dev
```

Open de localhost-URL in Chrome op de Mac. Web Bluetooth vereist een beveiligde context: HTTPS of localhost. Een gewone `http://`-URL naar de Mac is op een iPhone normaal gesproken niet veilig en werkt mogelijk niet. Voor iPhone is een via HTTPS bereikbare URL en een Web-Bluetooth-geschikte browser zoals Bluefy nodig; dat is hier niet ingericht. Safari ondersteunt Web Bluetooth niet standaard. Op Mac en iPhone kun je een Safari-extensie proberen, zoals [PolyBLE](https://apps.apple.com/nl/app/polyble/id6843270447): installeer de app, activeer de extensie in Safari-instellingen, geef haar toegang tot deze website en herlaad de pagina. Op iPhone blijft een via HTTPS bereikbare URL nodig. De combinatie met deze Bluno is nog niet getest. Chrome op iOS ondersteunt Web Bluetooth niet standaard.

Klik op **Verbind via Bluetooth** en selecteer de Bluno. De app zoekt service `DFB0` en gebruikt karakteristiek `DFB1` voor schrijven en, als de firmware dit ondersteunt, notificaties. [DFRobot documenteert DFB1 als seriële karakteristiek](https://github.com/DFRobot/BlunoBasicDemo); [Chrome vereist een werkende GATT-notificatie](https://developer.chrome.com/docs/capabilities/bluetooth/) voor continue ontvangst. Sommige Bluno-firmwares adverteren notificaties maar weigeren het inschakelen ervan met `GATT Error: Not supported`. Commando’s kunnen dan nog wel werken, maar de webapp kan geen bevestiging of live status tonen. De animatie geeft dan zichtbaar een voorbeeld weer. Dit is geen bevestigde apparaatpositie.

Gebruik op een laptop **Verbind via USB Serial** in Chrome of Edge als BLE geen retourkanaal biedt. Sluit de Arduino seriële monitor en andere programma’s die de poort gebruiken eerst; Chrome kan een bezette poort niet openen. Kies de USB-poort van de Beetle (op macOS doorgaans `cu.usbmodem...`, niet `cu.Bluetooth-Incoming-Port`). De app opent die op 115200 baud en gebruikt dezelfde versleutelde commando’s en `BEAMER|1|`-regels. Bij verbinding en openen van de bediening vraagt de app één keer de actuele status op. Een USB-verbinding kan de microcontroller resetten: de Beetle begint dan opnieuw met homing.

Een losse GATT-`readValue()` geeft hoogstens de huidige karakteristiekwaarde en vervangt geen doorlopende notificatiestroom met volledige, mogelijk gefragmenteerde statusregels. Daarom gebruikt de app die leesactie niet als schijnbare live status.

## Retourkanaal en draadloos programmeren

Upload de aangepaste sketch eerst via USB, verbreek de USB-verbinding met de seriële monitor en verbind in Chrome. Open de bediening en klik op **Test retourkanaal**. Een blauw-groen knipperende led bevestigt dat de Beetle het versleutelde commando accepteerde. Verschijnt daarna `BEAMER|1|DIAGNOSTIC|event=return_test` in het retourkanaal, dan is ook de gegevensweg van de sketch naar Chrome aangetoond. Het antwoord zelf is niet versleuteld of geauthenticeerd. Verschijnt het niet, controleer de DFB1-eigenschappen en eventuele notificatiefouten in het logboek. Geen antwoord kan ook komen door een verkeerd wachtwoord, een geweigerd volgnummer of een verzendprobleem; de led helpt dat onderscheid te maken.

Deze test programmeert het apparaat niet. [DFRobot beschrijft draadloos uploaden](https://wiki.dfrobot.com/dfr0305/docs/22380) met een tweede Bluno als centrale en `AT+BLUNODEBUG=OFF`; die procedure bewijst niet dat rechtstreeks uploaden vanuit Chrome werkt. Daarvoor moeten naast een werkend retourkanaal ook de reset naar de bootloader, het uploadprotocol en de betrouwbaarheid op de daadwerkelijke Beetle worden vastgesteld. Wijzig de AT-instellingen niet alleen op basis van deze test. Houd USB beschikbaar voor herstel en voer uploadtests uit met losgekoppelde motor.

De knoppen versturen de commando's `e`, `r`, `h`, `s` en `c` versleuteld; de oude losse commando's werken niet meer na upload van de nieuwe sketch. Tijdens homing en bewegen moet de Beetle binnen vijf seconden een Hall-puls ontvangen; in een motorloze test moet die gesimuleerd worden. `s` zet de sketch bewust in `ERROR_MANUAL_STOP`; `c` wist een fouttoestand. De motor en uitrollimiet moeten op de echte installatie worden getest. Het draadloze uploadpad is niet afgeschermd.

## Beetle ↔ ESP32-protocol

De Beetle is de eigenaar van motor, eindschakelaar, Hall-pulsen en de actuele state. Een toekomstige ESP32 verbindt als BLE-central met DFB0/DFB1 en gedraagt zich uitsluitend als gateway naar Wi-Fi/MQTT. Hij hoeft geen positie of veiligheidstoestand zelf te reconstrueren. Controleer op de echte Bluno of die central wél DFB1-notificaties kan ontvangen; zonder werkend retourkanaal kan ook de gateway geen live toestand doorgeven.

Alle machineleesbare antwoorden van de Beetle zijn UTF-8-regels die eindigen met `\n` en met `BEAMER|1|` beginnen. Velden worden gescheiden door `|`; onbekende velden moeten door een gateway genegeerd worden. Voorbeeld van een antwoord op een statusopvraag:

```text
BEAMER|1|STATE|event=query|state=READY|position=0|position_known=1|target_pulses=15|moving=0|limit=RELEASED|motor_enabled=1|magnets=5|travel_mode=pulses|travel_degrees=0|travel_pulses=15|magnet_calibrated=1|magnet_period_ms=500|magnet_width_ms=100|magnet_gap_ms=400
```

De Beetle verstuurt zo'n `STATE`-regel bij boot, elke toestandsverandering, iedere positie-puls tijdens uitrollen of oprollen en na een statusopvraag. `position_known=0` betekent dat de fysieke positie onbekend is; gebruik `position` dan niet als schermstand. Daarnaast bevestigt hij een geaccepteerd commando met bijvoorbeeld `BEAMER|1|ACK|command=e`. Een geldig maar op dat moment onuitvoerbaar commando resulteert in `BEAMER|1|NACK|command=e|reason=invalid_state`.

Commando's blijven AES-GCM-versleuteld en replay-beveiligd; er bestaat dus bewust geen plaintext `GET_STATE` of `SET_*`-protocol. De ESP32 moet hetzelfde frame maken als de webapp en gebruikt de onderstaande éénlettercommando's:

| Commando | Betekenis |
| --- | --- |
| `q` | Vraag de volledige actuele state op. |
| `e` | Rol uit (eerst homing). |
| `r` | Rol op. |
| `h` | Home naar nul. |
| `s` | Veilige handmatige stop: gaat naar `ERROR_MANUAL_STOP`. |
| `c` | Wis een `ERROR_*`-toestand. |
| `1`, `2`, `3` | Test de rode, groene of blauwe statusled. |
| `p` | Retourtest; antwoord `BEAMER|1|DIAGNOSTIC|event=return_test`. |
| `k` | Start magneetkalibratie vanaf nul. |
| `m` + waarde | Stel het aantal magneten per omwenteling in (2–32). |
| `d` + waarde | Stel het uitroldoel in graden in (1–3600). |
| `t` + waarde | Stel het uitroldoel in Hall-pulsen in (1–320). |

Een state-query is, net als elk ander geaccepteerd commando, één nieuw volgnummer en één EEPROM-schrijfcyclus. Vraag state daarom bij verbinden, na een gemist bericht en op een bescheiden interval op — niet in een strakke pollinglus. De state-meldingen zijn niet versleuteld; behandel ze als observatie, niet als bevoegdheid om de motor te besturen.

## Bluetooth-naam wijzigen

De Bluno-BLE-firmware heeft volgens DFRobot een limiet van 13 bytes voor de apparaatnaam. De volledige naam past daarom niet. `BioscoopMaz` past wel. Verbreek Bluetoothverbindingen en open de Arduino seriële monitor via USB op 115200 baud. Gebruik bij firmware 1.8 of nieuwer:

1. Kies **Geen regeleinde**, stuur `+++` en wacht op `Enter AT Mode`.
2. Kies **Zowel NL als CR**, stuur `AT+NAME=BioscoopMaz` en controleer dat `OK` terugkomt.
3. Stuur `AT+NAME=?` om de naam te controleren.
4. Stuur `AT+EXIT` en herstart indien nodig de Beetle.

Een eerdere firmware kan een andere AT-modus vereisen. Wijzig geen andere instellingen. De naam maakt de verbinding niet veilig.

## Experimentele versleutelde bediening

**Alleen voor de motorloze testopstelling.** De Arduino accepteert na upload alleen AES-GCM-berichten; oude losse seriële/BLE-commando's zijn uitgeschakeld; de kleurtests werken via versleutelde berichten. Het afzonderlijke draadloze uploadpad van de Bluno is niet afgeschermd. Een aanvaller die de sketch kan vervangen kan deze beveiliging omzeilen. De sleutel is op de ATmega opgeslagen en beschermt niet tegen fysieke toegang. Dit is nog niet op hardware getest of onafhankelijk beoordeeld.

1. Installeer in Arduino IDE via Bibliotheekbeheer **Crypto** van Rhys Weatherley (Arduino Cryptography Library; `AES.h` en `GCM.h`).
2. Start vanuit de projectmap `python3 tools/setup_secret.py` en kies een lang uniek wachtwoord, bij voorkeur een willekeurige wachtwoordzin. Typ je wachtwoord niet in chat. Het programma slaat alleen een afgeleide sleutel op in `mazeyar_iot_beamer_screen/secret.h`, een lokaal genegeerd bestand. Bewaar het bestand en het wachtwoord veilig; niet delen of committen. De vaste publieke salt biedt geen bescherming tegen gerichte offline woordenboekaanvallen: gebruik een sterk willekeurig wachtwoord.
3. Verbreek Bluetooth en upload de sketch met USB. Zonder `secret.h` compileert de sketch, maar blokkeert die alle commando's. Zet `MOTOR_ENABLED = false` voor een motorloze test; de huidige sketch staat op `true`.
4. Open de webapp op localhost in Chrome, verbind de Bluno en vul hetzelfde wachtwoord in. De sleutel wordt alleen in het geheugen van de browser opgeslagen. De knop 'Open bediening' controleert het wachtwoord niet op de Beetle; zonder werkende notificaties is dat niet mogelijk. De webapp geeft geen veilige automatische aanmelding. Verzend een commando en controleer of de led kort blauw-groen afwisselt. Dat betekent dat het commando geldig was én in de huidige toestand werd geaccepteerd. Geen knipper kan ook een verzend- of toestandsprobleem zijn.

De browser verstuurt een willekeurige 96-bits AES-GCM nonce en een versleuteld volgnummer met het commando en een volledige authenticatietag. De Beetle bewaart het laatst geaccepteerde volgnummer in een EEPROM-roulatiejournaal vóór uitvoering. Een gelijk of lager volgnummer wordt geweigerd, ook na herstart. De browser gebruikt milliseconden sinds de Unix-epoch en bewaart de laatst gebruikte waarde lokaal. Een andere browser of computer met een klok die achterloopt op de hoogste geaccepteerde teller kan dus tijdelijk geweigerd worden. Wissen van browserdata verandert de teller op de Beetle niet. EEPROM-schrijfacties veroorzaken beperkte slijtage. Maak geen EEPROM leeg om dit te omzeilen: dat maakt oude berichten opnieuw afspeelbaar. Dit protocol is niet geschikt voor productie zonder tests op echte hardware, inclusief stroomonderbreking tijdens EEPROM-schrijven en testen op verworpen/gewijzigde berichten.

## Kalibratie van magneten en scherm

De normale bediening bevat geen technisch logboek. Het scherm toont alleen de actuele state en de laatste bevestiging; led- en retourtesten staan afzonderlijk onder Diagnostiek voor installatie.

De permanente standaardconfiguratie is vijf magneten en een uitrolhoek van 360 graden. De Beetle berekent in gradenmodus het doel als afgerond(aantal_magneten × graden / 360), met minimaal één puls. In pulsenmodus is de ingestelde waarde het directe doel: **15 pulsen met vijf magneten is drie omwentelingen**. `travel_mode` geeft de actieve modus aan; `travel_degrees` is 0 in pulsenmodus en `travel_pulses` is altijd het effectieve doel.

Voor magneetkalibratie start je op de bedieningspagina de workflow. De Beetle gaat, indien nodig, eerst naar de fysieke nulpositie. Een Hall-signaal dat daar al actief is telt niet als eerste nieuwe magneet. Daarna draait hij in uitrolrichting tot hij het ingestelde aantal nieuwe magneten heeft gemeten. De Beetle telt alleen stabiele LOW-flanken met minimaal 80 ms tussen pulsen en 50 ms tussen de vorige vrijgave en de volgende puls. Hij meet tijdsintervallen tussen opeenvolgende magneten, de actieve signaalbreedte en de tussenruimte. Na een geslaagde meting worden de gemiddelden transactioneel in EEPROM opgeslagen en zoekt de Beetle opnieuw nul.

Na elke complete magneetpuls verschijnt `BEAMER|1|CALIBRATION|phase=magnet|magnets_seen=...|magnets_required=...|period_ms=...|width_ms=...|gap_ms=...`. `period_ms` is de tijd sinds het begin van de vorige magneet; bij de eerste nieuwe magneet is die 0. `gap_ms` is de tijd vanaf de vorige vrijgave, als die bekend is. Zo zijn individuele metingen te controleren; de `STATE`-regel bevat de opgeslagen gemiddelden.

Voor schermkalibratie zoek je eerst nul, kies je graden of getelde magneten en sla je de gewenste waarde op. Het aantal magneten, de uitrolafstand en de magneetmetingen blijven behouden na herstart of spanningsuitval. Na opstarten is de positie zelf nooit vertrouwd: de Beetle begint in UNINITIALIZED en moet eerst opnieuw nul zoeken voordat hij de opgeslagen uitrolafstand gebruikt.

De opdrachten `m`, `d` en `t` worden alleen op nulpositie geaccepteerd. Hun waarde is een 16-bits geheel getal. De kalibratie meet **tijd** tussen Hall-pulsen; zonder extra hoekencoder kan zij de fysieke hoek tussen individuele magneten niet onafhankelijk meten.

Het project leest `.env` niet automatisch. Alleen het wachtwoord dat lokaal is gebruikt met `tools/setup_secret.py` bepaalt de Arduino-sleutel in `secret.h`; voer datzelfde wachtwoord in de webapp in.

## Fouttoestanden

Elk foutantwoord blijft een `BEAMER|1|STATE|event=error|state=ERROR_*|...`-regel. Een gateway herkent fouten aan `state=ERROR_*`. Mogelijke waarden zijn `ERROR_NO_HALL_PULSE`, `ERROR_MOVE_TIMEOUT`, `ERROR_LIMIT_WIRING`, `ERROR_HOME_PULSES`, `ERROR_LIMIT_UNEXPECTED`, `ERROR_CALIBRATION_INCOMPLETE`, `ERROR_CALIBRATION_STORAGE` en `ERROR_MANUAL_STOP`. `c` zet de toestand terug naar `UNINITIALIZED`; daarna is opnieuw homing vereist. Losse `State:`, `FOUT:` en `Puls;`-regels worden niet meer uitgezonden.

Antwoorden zoals `Enter AT Mode` en `OK` in de AT-modus komen van de Bluno-BLE-firmware zelf en vallen buiten het sketchprotocol.
