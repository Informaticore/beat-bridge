# Roadmap

## Milestone 1 - MVP Trigger to MIDI

- [x] PlatformIO Projekt für Teensy 4.1
- [x] 5 ADC Inputs lesen
- [x] Trigger-Detection + Peak to Velocity
- [x] USB MIDI `NoteOn/NoteOff`

## Milestone 2 - Kalibrierung

- [ ] Per-Input Threshold
- [ ] Per-Input Retrigger Guard
- [ ] Per-Input NoteOff Delay
- [ ] Testprofil für unterschiedliche Trigger

## Milestone 3 - Konfigurierbarkeit

- [ ] Mapping Input -> MIDI Note editierbar
- [ ] Kanal und Velocity-Kurven konfigurierbar
- [ ] Persistenz im Flash

## Milestone 4 - Performance und Features

- [ ] Crosstalk-Erkennung
- [ ] Erweiterte Dynamik-Kurven
- [ ] Sequenz-/Sound-Logik auf Trigger-Basis
