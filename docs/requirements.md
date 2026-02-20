# Requirements

## Funktionale Anforderungen (MVP)

1. Das System liest 5 analoge Trigger-Eingänge (`A0..A4`) mit 10-bit ADC ein.
2. Ein Trigger wird erkannt, wenn der ADC-Wert den Schwellwert überschreitet.
3. Für jeden Trigger wird innerhalb eines kurzen Fensters ein Peak bestimmt und in MIDI-Velocity (`1..127`) umgerechnet.
4. Für jeden erkannten Trigger wird eine MIDI `NoteOn` Nachricht auf Kanal 1 gesendet.
5. Nach kurzer Dauer wird eine passende `NoteOff` Nachricht gesendet.
6. Das Gerät erscheint am PC als USB-MIDI Device.

## Nicht-funktionale Anforderungen

1. Latenz zwischen Trigger und `NoteOn` soll möglichst klein sein (Ziel: < 10 ms plus Peak-Fenster).
2. Mehrfachauslösungen (False Triggers) sollen durch Retrigger-Schutz reduziert werden.
3. Firmware soll ohne Dynamic Allocation im Laufzeitpfad auskommen.
4. Firmware soll deterministisch in der Hauptschleife laufen.

## Annahmen

- Trigger liefern Signale im Bereich 0-3.3V.
- Trigger sind korrekt an GND und ADC-Eingänge referenziert.
- Keine externen Multiplexer im MVP.

## Spätere Erweiterungen (nicht MVP)

- Konfigurierbare Presets/Sequenzen
- Erweiterte Signalaufbereitung (Hüllkurve, Crosstalk-Filter)
- Persistente Konfiguration (z.B. im Flash)
- USB-MIDI In Steuerbefehle
