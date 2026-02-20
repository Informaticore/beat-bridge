# Hardware Pinout

## Aktueller MVP-Stand

- Trigger 1 -> `A0` -> MIDI Note 36
- Trigger 2 -> `A1` -> MIDI Note 38
- Trigger 3 -> `A2` -> MIDI Note 42
- Trigger 4 -> `A3` -> MIDI Note 46
- Trigger 5 -> `A4` -> MIDI Note 49

## Elektrische Hinweise

- Eingangssignalbereich: `0..3.3V`
- Gemeinsame Masse (`GND`) zwischen Trigger-Frontend und Teensy zwingend
- Schutz/Signalaufbereitung (z.B. RC, Clamping) je nach Trigger-Hardware prüfen

## ToDo Hardware

- Exakte Steckerbelegung dokumentieren
- Trigger-Schaltung (Piezo/Preamp) als Schaltplan ergänzen
- Eingangsimpedanz und Filter abstimmen
