# BeatBridge

Firmware für ein Teensy 4.1 Board, das 5 analoge Drum-Trigger (0-3.3V) in USB-MIDI Events umwandelt.

## Ziel (MVP)

- 5 ADC-Eingänge einlesen (`A0..A4`)
- Trigger-Erkennung mit Schwellwert + Peak-Fenster
- MIDI `NoteOn/NoteOff` über USB senden
- Teensy als USB-MIDI Device am PC nutzbar

## Tech-Stack

- Board: Teensy 4.1
- Sprache: C++
- Buildsystem: PlatformIO (Framework: Arduino)
- USB-Typ: `USB_MIDI_SERIAL`

## Projektstruktur

- `platformio.ini` - PlatformIO Konfiguration
- `src/main.cpp` - MVP Firmware
- `docs/requirements.md` - Anforderungen
- `docs/architecture.md` - Architektur und Datenfluss
- `docs/hardware-pinout.md` - Pinbelegung und Verdrahtung
- `docs/roadmap.md` - Nächste Ausbaustufen
- `tools/ui/app.py` - NiceGUI Browser-UI für Trigger-Konfiguration

## Setup

1. VS Code + PlatformIO Extension installieren
2. Projektordner öffnen
3. Board per USB verbinden

## Build

```bash
./.venv/Scripts/pio.exe run
```

## Flash

```bash
./.venv/Scripts/pio.exe run -t upload
```

## Serieller Monitor (optional)

```bash
./.venv/Scripts/pio.exe device monitor
```

## Browser-UI (NiceGUI)

Die Firmware unterstützt jetzt serielle Konfiguration über USB-Serial (parallel zu USB-MIDI).

1. Firmware hochladen:

```bash
./.venv/Scripts/pio.exe run -t upload
```

2. UI starten:

```bash
./.venv/Scripts/python.exe tools/ui/app.py
```

3. Die Oberfläche startet als **eigenständiges Desktop-Fenster** (kein Browser nötig).

Optional: Browser-Modus erzwingen

```bash
DRUM_UI_NATIVE=0 ./.venv/Scripts/python.exe tools/ui/app.py
```

Die UI erkennt den Teensy automatisch über einen `ID` Handshake (`ID BEATBRIDGE_FW ...`).
Alternativ kannst du auf **Auto erkennen** klicken.

In der UI kannst du pro Trigger (`A0..A4`) einstellen:

- MIDI Note / Channel
- Trigger Threshold / Release Threshold
- Peak Window / NoteOff Delay / Retrigger Guard

Zusätzlich zeigt die UI live:

- Trigger-Status (aktiv/inaktiv)
- letzten Peak-Wert
- letzte Velocity

## Optional: Kürzeres Kommando in Git Bash

```bash
alias pio='./.venv/Scripts/pio.exe'
```

## Nächste sinnvolle Schritte

1. Pinout final auf echte Hardware mappen
2. Trigger-Parameter je Pad kalibrieren (Threshold, Retrigger, NoteOff)
3. MIDI Note-Mapping pro Eingang konfigurierbar machen
4. Optional: USB-MIDI In verarbeiten (für spätere Features)
