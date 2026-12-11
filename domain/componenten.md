# Bevestigde componenten en aansluiting

Bron: uitspraken van Mazeyar in deze chat op 11 december 2026. Aantallen en modeldetails die niet zijn genoemd, blijven onbevestigd.

| Component | Wat bevestigd is |
| --- | --- |
| ESP32-WROOM-32-ontwikkelboard | Vervangt de Beetle Bluno; wordt via USB geprogrammeerd en gevoed. Exacte fabrikant van het ontwikkelboard is onbekend. |
| HW-039 / IBT-2 motorprint met BTS7960 | `VCC`, `R_EN` en `L_EN` zijn door Mazeyar met de **5V-pin** van het ESP32-ontwikkelboard verbonden. `GND` is aangesloten. De markering van de bufferchip op Mazeyars print is niet gezien. |
| KW-1879 Hall-sensor | Aanwezig. Productcode komt overeen met AH3363Q-P-B. Mazeyar heeft de eerder besproken weerstand bij de Hall-uitgang gebruikt; de feitelijke waarde is niet door hem apart bevestigd. |
| Eindschakelaar met NC, NO en COM | Aanwezig volgens het oorspronkelijke aansluitschema. |
| Led(s) | Er worden 470 Ω weerstanden gebruikt. Aantal leds, aantal weerstanden en uitvoering als losse leds of RGB-led zijn niet rechtstreeks bevestigd. De firmware gebruikt drie kleuruitgangen. |
| Drukknop met vier pootjes | Aanwezig volgens Mazeyar. Op de foto is de markering `3-36V R` zichtbaar. De betekenis en de relatie met een eventuele led zijn niet vastgesteld; type, contactparen, polariteit, stroom en eventuele ingebouwde stroombegrenzing zijn onbekend. |
| 12V-voeding en motor | Aanwezig volgens het oorspronkelijke aansluitschema. Motortype en stroom zijn onbekend. |
| USB-kabel en USB-voeding | Het ontwikkelboard is via USB op de Mac aangesloten; aparte uiteindelijke USB-voeding is niet bevestigd. |

## Niet aanwezig of niet gebruikt

- Geen zekering op dit moment.
- Geen condensator bij de Hall-sensor.
- Geen buckconverter.
- Geen externe niveauomzetter zoals 74HCT125.
- Geen weerstanden op RPWM of LPWM.

Deze lijst beschrijft de huidige opstelling. Voeg hier geen voorgestelde onderdelen aan toe zonder toestemming van Mazeyar.
