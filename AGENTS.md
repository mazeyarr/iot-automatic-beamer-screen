# Projectafspraken

## Begin van elke taak

1. Lees eerst alle Markdown-bestanden in `domain/`. Gebruik die als actuele projectcontext voordat je code, documentatie of een schema wijzigt.
2. Controleer daarna de relevante broncode en de huidige wijzigingsstatus. Behandel onbevestigde details als onbevestigd.

## Componenten en schema

- Gebruik voor ontwerpen alleen componenten die in `domain/componenten.md` als aanwezig zijn bevestigd.
- Wil je een nieuw component adviseren, vraag Mazeyar eerst om toestemming. Voeg het pas na zijn goedkeuring toe aan `domain/componenten.md` en pas daarna het ontwerp aan.
- Mazeyar kan zelf componenten toevoegen of een eerdere aanname corrigeren. Werk dan de componentenlijst, het aansluitschema en de relevante besluiten bij.
- Maak in een schema onderscheid tussen bevestigde bedrading, een voorgestelde wijziging en een nog onbevestigd elektrisch detail. Voeg geen onderdelen of verbindingen stilzwijgend toe.

## Communicatie en code

- Lees of toon geen lokale wifi-gegevens of andere geheime waarden, ook niet uit door Git genegeerde bestanden. Controleer zulke bestanden alleen op aanwezigheid of Git-status zonder hun inhoud te openen.
- Leg zeer concreet en bondig uit wat nodig is om de volgende stap te zetten.
- Schrijf duurzame, gestructureerde code met functies die hun doel duidelijk benoemen en parameters die hun betekenis zichtbaar maken.
- Gebruik enums waar ze toestanden of keuzes duidelijker en veiliger maken.
- Leg belangrijke besluiten, aannames en kennis vast in `domain/`; houd die map actueel wanneer een besluit verandert.
