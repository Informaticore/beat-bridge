# Architektur

## Module

1. **ADC Input Layer**
   - Liest `A0..A4` zyklisch ein.

2. **Trigger Detection**
   - Pro Eingang Zustandsmaschine:
     - `armed`
     - `collectingPeak`
     - `noteActive`
   - Verantwortlich für Threshold, Peak-Window, Retrigger-Guard.

3. **MIDI Output**
   - Sendet `NoteOn/NoteOff` über `usbMIDI`.

## Datenfluss

1. ADC Sample pro Eingang lesen
2. Trigger-State updaten
3. Bei Trigger: Peak sammeln
4. Velocity aus Peak berechnen
5. `NoteOn` senden
6. Nach Delay `NoteOff` senden

## Echtzeit-Verhalten

- Loop-basiert ohne blockierende Delays
- Zeitsteuerung über `millis()`
- Feste, kleine Zustandsstrukturen pro Trigger

## Offene Architekturentscheidungen

- Per-Input Parameter (statt globaler Konstanten)
- Persistente Konfiguration im Flash
- Unterstützung für mehr als 5 Inputs
