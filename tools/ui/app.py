from __future__ import annotations

import os
import json
import threading
import time
from pathlib import Path
from statistics import median
from dataclasses import dataclass, field
from typing import Any, Dict, Optional, List

import serial
from serial.tools import list_ports
from nicegui import ui

try:
    from tools.ui.build_version import APP_VERSION
except Exception:
    try:
        from build_version import APP_VERSION
    except Exception:
        APP_VERSION = os.getenv("APP_VERSION", "dev")

NUM_TRIGGERS = 5
EXPECTED_DEVICE_ID = "ID BEATBRIDGE_FW"
TEENSY_USB_VID = 0x16C0
INSTRUMENT_NOTE_MAP: Dict[str, int] = {
    "Kick": 36,
    "Snare": 38,
    "HiHat Closed": 42,
    "HiHat Open": 46,
    "Tom Low": 45,
    "Tom Mid": 47,
    "Tom High": 50,
    "Crash": 49,
    "Ride": 51,
    "Clap": 39,
    "Custom": -1,
}
PLAY_MODE_OPTIONS: Dict[str, str] = {
    "0": "Single",
    "1": "Riff",
}
QUANTIZE_OPTIONS: Dict[str, str] = {
    "0": "1/8",
    "1": "1/16",
}
RIFF_PRESETS_PATH = Path(__file__).with_name("riff_presets.json")
MAX_RIFF_STEPS = 4
BPM_TIMEOUT = 3.0
BPM_MODE_OPTIONS: Dict[str, str] = {
    "kick_snare": "Kick + Snare",
    "all": "Alle Trigger",
    "single": "Einzeln",
}
BPM_NOTE_DIVISION_OPTIONS: Dict[str, str] = {
    "1": "1/4 Noten",
    "2": "1/8 Noten",
    "4": "1/16 Noten",
}


@dataclass
class TriggerConfig:
    note: int = 36
    channel: int = 1
    threshold: int = 120
    release: int = 80
    peak_ms: int = 8
    noteoff_ms: int = 20
    retrigger_ms: int = 35


@dataclass
class RiffStepConfig:
    semitone_offset: int = 0
    velocity_percent: int = 100
    delay_ms: int = 0
    length_ms: int = 160


@dataclass
class TriggerPerformanceConfig:
    play_mode: int = 0
    step_count: int = 3
    steps: List[RiffStepConfig] = field(
        default_factory=lambda: [RiffStepConfig() for _ in range(MAX_RIFF_STEPS)]
    )


trigger_configs: Dict[int, TriggerConfig] = {
    0: TriggerConfig(note=36),
    1: TriggerConfig(note=38),
    2: TriggerConfig(note=42),
    3: TriggerConfig(note=46),
    4: TriggerConfig(note=49),
}
trigger_instruments: Dict[int, str] = {
    0: "Kick",
    1: "Snare",
    2: "HiHat Closed",
    3: "HiHat Open",
    4: "Crash",
}

trigger_performance_configs: Dict[int, TriggerPerformanceConfig] = {
    i: TriggerPerformanceConfig() for i in range(NUM_TRIGGERS)
}

last_peak = {i: 0 for i in range(NUM_TRIGGERS)}
last_velocity = {i: 0 for i in range(NUM_TRIGGERS)}
last_trigger_time = {i: 0.0 for i in range(NUM_TRIGGERS)}
event_counter = 0
bpm_source_trigger = 0
bpm_mode = "kick_snare"
bpm_note_division = 1
bpm_estimates: list[float] = []
bpm_prev_hit_time_global: float = 0.0
bpm_last_any_hit_time: float = 0.0
current_bpm: float = 0.0
quantize_mode = 0
riff_presets: Dict[str, Dict[str, Any]] = {}
trigger_selected_presets: Dict[int, str] = {i: "" for i in range(NUM_TRIGGERS)}

serial_connection: Optional[serial.Serial] = None
serial_thread: Optional[threading.Thread] = None
serial_thread_stop = threading.Event()
serial_lock = threading.Lock()
pending_status: Optional[str] = None
last_detected_port: Optional[str] = None
connection_state = "searching"
connection_detail = "Suche Gerät..."
auto_connect_loop_started = False


status_label: Optional[ui.label] = None
event_label: Optional[ui.label] = None
bpm_label: Optional[ui.label] = None
save_all_button: Optional[ui.button] = None
save_all_badge: Optional[Any] = None
connection_badge: Optional[Any] = None
connection_detail_label: Optional[ui.label] = None
quantize_select: Optional[ui.select] = None
trigger_cards: Dict[int, Dict[str, Any]] = {}


def refresh_save_button_state() -> None:
    return


def mark_unsaved_changes(change_key: str) -> None:
    return


def clear_unsaved_changes() -> None:
    return


def clear_unsaved_change(change_key: str) -> None:
    return


def set_status(text: str) -> None:
    if status_label is not None:
        status_label.set_text(text)


def set_connection_state(state: str, detail: str = "") -> None:
    global connection_state, connection_detail
    connection_state = state
    connection_detail = detail


def refresh_connection_state_ui() -> None:
    if connection_badge is None or connection_detail_label is None:
        return

    if connection_state == "connected":
        connection_badge.set_text("Verbunden")
        connection_badge.props("color=green")
    elif connection_state == "error":
        connection_badge.set_text("Fehler")
        connection_badge.props("color=red")
    else:
        connection_badge.set_text("Suche")
        connection_badge.props("color=blue")

    connection_detail_label.set_text(connection_detail or "")


def enqueue_status(text: str) -> None:
    global pending_status
    pending_status = text


def flush_pending_status() -> None:
    global pending_status
    if pending_status is None:
        return
    set_status(pending_status)
    pending_status = None


def list_serial_ports() -> Dict[str, str]:
    return {
        port.device: f"{port.device} - {port.description}"
        for port in list_ports.comports()
    }


def load_riff_presets() -> Dict[str, Dict[str, Any]]:
    if not RIFF_PRESETS_PATH.exists():
        return {}
    try:
        data = json.loads(RIFF_PRESETS_PATH.read_text(encoding="utf-8"))
    except Exception:
        return {}
    presets = data.get("presets", []) if isinstance(data, dict) else []
    result: Dict[str, Dict[str, Any]] = {}
    for item in presets:
        if not isinstance(item, dict):
            continue
        name = str(item.get("name", "")).strip()
        if not name:
            continue
        steps = item.get("steps")
        if not isinstance(steps, list) or len(steps) == 0:
            continue
        result[name] = item
    return result


def parse_cfg(parts: list[str]) -> None:
    if len(parts) != 9:
        return
    index = int(parts[1])
    if index not in trigger_configs:
        return
    trigger_configs[index] = TriggerConfig(
        note=int(parts[2]),
        channel=int(parts[3]),
        threshold=int(parts[4]),
        release=int(parts[5]),
        peak_ms=int(parts[6]),
        noteoff_ms=int(parts[7]),
        retrigger_ms=int(parts[8]),
    )


def parse_rcfg(parts: list[str]) -> None:
    if len(parts) != 4:
        return
    index = int(parts[1])
    if index not in trigger_performance_configs:
        return
    config = trigger_performance_configs[index]
    config.play_mode = int(parts[2])
    config.step_count = int(parts[3])


def parse_rstep(parts: list[str]) -> None:
    if len(parts) != 7:
        return
    index = int(parts[1])
    step_index = int(parts[2])
    if index not in trigger_performance_configs:
        return
    if step_index < 0 or step_index >= MAX_RIFF_STEPS:
        return
    step = trigger_performance_configs[index].steps[step_index]
    step.semitone_offset = int(parts[3])
    step.velocity_percent = int(parts[4])
    step.delay_ms = int(parts[5])
    step.length_ms = int(parts[6])


def parse_evt(parts: list[str]) -> None:
    global event_counter

    if len(parts) != 4:
        return
    index = int(parts[1])
    if index not in trigger_configs:
        return
    last_peak[index] = int(parts[2])
    last_velocity[index] = int(parts[3])
    last_trigger_time[index] = time.time()
    event_counter += 1
    update_bpm(index, last_trigger_time[index])


def parse_id(parts: list[str]) -> None:
    if len(parts) < 2:
        return
    if parts[1] == "BEATBRIDGE_FW":
        enqueue_status("Teensy identifiziert")


def parse_perf(parts: list[str]) -> None:
    global quantize_mode

    if len(parts) != 2:
        return

    quantize = int(parts[1])
    if quantize not in {0, 1}:
        return
    quantize_mode = quantize


def serial_reader() -> None:
    while not serial_thread_stop.is_set():
        local_connection = serial_connection
        if local_connection is None:
            time.sleep(0.1)
            continue

        try:
            line = local_connection.readline().decode("utf-8", errors="ignore").strip()
        except Exception as error:
            message = str(error)
            set_connection_state("error", f"Verbindung verloren: {message}")
            close_serial_connection()
            break

        if not line:
            continue

        parts = line.split()
        head = parts[0]
        if head == "CFG":
            parse_cfg(parts)
        elif head == "EVT":
            parse_evt(parts)
        elif head == "ID":
            parse_id(parts)
        elif head == "RCFG":
            parse_rcfg(parts)
        elif head == "RSTEP":
            parse_rstep(parts)
        elif head == "PERF":
            parse_perf(parts)
        elif head == "READY":
            enqueue_status("Teensy bereit")


def probe_port_for_device(port_name: str) -> bool:
    try:
        with serial.Serial(
            port_name, 115200, timeout=0.2, write_timeout=0.5
        ) as candidate:
            time.sleep(0.75)
            candidate.reset_input_buffer()
            candidate.write(b"ID\n")
            candidate.flush()

            deadline = time.time() + 2.8
            while time.time() < deadline:
                line = candidate.readline().decode("utf-8", errors="ignore").strip()
                if line.startswith(EXPECTED_DEVICE_ID):
                    return True
                if line.startswith("READY"):
                    candidate.write(b"ID\n")
                    candidate.flush()
    except serial.SerialException as error:
        if "PermissionError" in str(error) or "Access is denied" in str(error):
            enqueue_status(f"Port belegt: {port_name}")
        return False
    except Exception:
        return False

    return False


def send_command(command: str) -> None:
    local_connection = serial_connection
    if local_connection is None:
        set_status("Nicht verbunden")
        return

    with serial_lock:
        local_connection.write((command + "\n").encode("utf-8"))


def close_serial_connection() -> None:
    global serial_connection, serial_thread

    local_connection = serial_connection
    serial_connection = None
    serial_thread_stop.set()
    serial_thread = None

    if local_connection is not None:
        try:
            local_connection.close()
        except Exception:
            pass


def reset_bpm() -> None:
    global current_bpm, bpm_estimates, bpm_prev_hit_time_global, bpm_last_any_hit_time

    bpm_estimates.clear()
    bpm_prev_hit_time_global = 0.0
    bpm_last_any_hit_time = 0.0
    current_bpm = 0.0


def set_bpm_source(value: Any) -> None:
    global bpm_source_trigger

    if value is None:
        return
    bpm_source_trigger = int(value)
    reset_bpm()


def set_bpm_mode(value: Any) -> None:
    global bpm_mode

    if value is None:
        return
    bpm_mode = str(value)
    reset_bpm()


def set_bpm_note_division(value: Any) -> None:
    global bpm_note_division

    if value is None:
        return
    bpm_note_division = int(value)
    reset_bpm()


def _is_bpm_trigger(trigger_index: int) -> bool:
    if bpm_mode == "all":
        return True
    if bpm_mode == "kick_snare":
        return trigger_instruments.get(trigger_index, "") in ("Kick", "Snare")
    return trigger_index == bpm_source_trigger


def update_bpm(trigger_index: int, event_time: float) -> None:
    global current_bpm, bpm_prev_hit_time_global, bpm_last_any_hit_time

    if not _is_bpm_trigger(trigger_index):
        return

    bpm_last_any_hit_time = event_time
    prev_time = bpm_prev_hit_time_global
    bpm_prev_hit_time_global = event_time

    if prev_time <= 0:
        return

    interval = event_time - prev_time
    if interval <= 0:
        return

    bpm_candidate = (60.0 / interval) / bpm_note_division
    if bpm_candidate < 30.0 or bpm_candidate > 260.0:
        return

    bpm_estimates.append(bpm_candidate)
    if len(bpm_estimates) > 8:
        bpm_estimates.pop(0)

    current_bpm = median(bpm_estimates)


def set_trigger_instrument(index: int, instrument_name: Any) -> None:
    if instrument_name is None:
        return

    instrument = str(instrument_name)
    if trigger_instruments[index] == instrument:
        return

    trigger_instruments[index] = instrument
    mapped_note = INSTRUMENT_NOTE_MAP.get(instrument, -1)
    if mapped_note < 0:
        return

    if trigger_configs[index].note == mapped_note:
        return

    widgets = trigger_cards.get(index)
    if widgets is not None:
        widgets["note"].value = mapped_note
    trigger_configs[index].note = mapped_note
    if serial_connection is not None:
        apply_trigger(index)
        set_status(f"Trigger {index}: Instrument live übertragen")


def set_trigger_field(index: int, field_name: str, value: Any) -> None:
    if value is None:
        return

    config = trigger_configs[index]
    new_value = int(value)
    if getattr(config, field_name) == new_value:
        return

    setattr(config, field_name, new_value)
    if serial_connection is not None:
        apply_trigger(index)


def set_trigger_play_mode(index: int, value: Any) -> None:
    if value is None:
        return
    mode = int(value)
    config = trigger_performance_configs[index]
    if config.play_mode == mode:
        return
    config.play_mode = mode
    if serial_connection is not None:
        apply_trigger_performance(index)


def set_quantize_mode(value: Any) -> None:
    global quantize_mode

    if value is None:
        return
    quantize = int(value)
    if quantize == quantize_mode:
        return

    quantize_mode = quantize
    if serial_connection is not None:
        apply_performance_settings()
        set_status("Quantize live übertragen")


def apply_riff_preset_to_trigger(index: int, name: Any) -> None:
    if name is None:
        return
    preset_name = str(name)
    preset = riff_presets.get(preset_name)
    if preset is None:
        return

    trigger_selected_presets[index] = preset_name
    steps = preset.get("steps", [])
    if not isinstance(steps, list) or len(steps) == 0:
        return

    perf = trigger_performance_configs[index]
    perf.step_count = max(1, min(MAX_RIFF_STEPS, len(steps)))
    for step_index in range(MAX_RIFF_STEPS):
        if step_index < len(steps) and isinstance(steps[step_index], dict):
            step_values = steps[step_index]
            step = perf.steps[step_index]
            step.semitone_offset = int(step_values.get("semitone_offset", 0))
            step.velocity_percent = int(step_values.get("velocity_percent", 100))
            step.delay_ms = int(step_values.get("delay_ms", 0))
            step.length_ms = int(step_values.get("length_ms", 140))

    if serial_connection is not None:
        apply_trigger_performance(index)
        set_status(f"Trigger {index}: Preset '{preset_name}' live übertragen")


def connect_serial(selected_port: Optional[str]) -> bool:
    global serial_connection, serial_thread

    chosen_port = selected_port
    if not chosen_port:
        return False

    close_serial_connection()

    try:
        serial_connection = serial.Serial(chosen_port, 115200, timeout=0.1)
    except Exception as error:
        set_connection_state(
            "error", f"Verbindung {chosen_port} fehlgeschlagen: {error}"
        )
        return False

    serial_thread_stop.clear()
    serial_thread = threading.Thread(target=serial_reader, daemon=True)
    serial_thread.start()
    time.sleep(0.2)
    send_command("ID")
    send_command("GET")
    set_connection_state("connected", f"Verbunden mit {chosen_port}")
    return True


def detect_and_connect_once() -> bool:
    global last_detected_port

    ports = list(list_ports.comports())
    if not ports:
        set_connection_state("searching", "Suche Gerät... (kein Serial-Port)")
        return False

    first_probe_error = ""
    for port in ports:
        port_name = port.device
        try:
            if not probe_port_for_device(port_name):
                continue
        except Exception as error:
            if not first_probe_error:
                first_probe_error = str(error)
            continue

        last_detected_port = port_name
        if connect_serial(port_name):
            return True

    if first_probe_error:
        set_connection_state("error", first_probe_error)
    else:
        set_connection_state("searching", "Suche Gerät... (kein passender Handshake)")
    return False


def auto_connect_loop() -> None:
    while True:
        if serial_connection is None:
            detect_and_connect_once()
            time.sleep(1.0)
        else:
            time.sleep(0.4)


def ensure_auto_connect_loop() -> None:
    global auto_connect_loop_started
    if auto_connect_loop_started:
        return
    auto_connect_loop_started = True
    thread = threading.Thread(target=auto_connect_loop, daemon=True)
    thread.start()


def _apply_bpm_timeout() -> None:
    global current_bpm, bpm_estimates, bpm_prev_hit_time_global, bpm_last_any_hit_time

    if bpm_last_any_hit_time > 0 and time.time() - bpm_last_any_hit_time > BPM_TIMEOUT:
        current_bpm = 0.0
        bpm_estimates.clear()
        bpm_prev_hit_time_global = 0.0
        bpm_last_any_hit_time = 0.0


def refresh_trigger_card_values() -> None:
    now = time.time()
    for index in range(NUM_TRIGGERS):
        widgets = trigger_cards.get(index)
        if not widgets:
            continue

        config = trigger_configs[index]
        perf = trigger_performance_configs[index]
        widgets["note"].value = config.note
        widgets["channel"].value = config.channel
        widgets["threshold"].value = config.threshold
        widgets["release"].value = config.release
        widgets["peak_ms"].value = config.peak_ms
        widgets["noteoff_ms"].value = config.noteoff_ms
        widgets["retrigger_ms"].value = config.retrigger_ms
        widgets["instrument"].value = trigger_instruments[index]
        widgets["play_mode"].value = str(perf.play_mode)
        if widgets.get("preset") is not None and trigger_selected_presets[index]:
            widgets["preset"].value = trigger_selected_presets[index]
        if widgets.get("preset") is not None:
            if perf.play_mode == 1:
                widgets["preset"].enable()
            else:
                widgets["preset"].disable()
        widgets["peak_label"].set_text(f"Peak: {last_peak[index]}")
        widgets["velocity_label"].set_text(f"Velocity: {last_velocity[index]}")

        active = (now - last_trigger_time[index]) < 0.18
        widgets["card"].classes(
            remove="bg-slate-900 border-slate-800 bg-emerald-900/40 border-emerald-400"
        )
        widgets["card"].classes(
            add=(
                "bg-emerald-900/40 border-emerald-400"
                if active
                else "bg-slate-900 border-slate-800"
            )
        )

    if event_label is not None:
        event_label.set_text(f"Events empfangen: {event_counter}")
    if bpm_label is not None:
        _apply_bpm_timeout()
        bpm_label.set_text(f"BPM: {current_bpm:.1f}" if current_bpm > 0 else "BPM: 0")
    if quantize_select is not None:
        quantize_select.value = str(quantize_mode)


def apply_trigger(index: int) -> None:
    config = trigger_configs[index]

    command = (
        f"SET {index} {config.note} {config.channel} {config.threshold} {config.release} "
        f"{config.peak_ms} {config.noteoff_ms} {config.retrigger_ms}"
    )
    send_command(command)


def apply_trigger_step(index: int, step_index: int) -> None:
    step = trigger_performance_configs[index].steps[step_index]
    command = (
        f"RSTEP {index} {step_index} {step.semitone_offset} {step.velocity_percent} "
        f"{step.delay_ms} {step.length_ms}"
    )
    send_command(command)


def apply_trigger_performance(index: int) -> None:
    config = trigger_performance_configs[index]
    send_command(f"RCFG {index} {config.play_mode} {config.step_count}")
    for step_index in range(MAX_RIFF_STEPS):
        apply_trigger_step(index, step_index)


def apply_performance_settings() -> None:
    send_command(f"PERF {quantize_mode}")


def reset_defaults() -> None:
    send_command("RESET")
    send_command("GET")


riff_presets = load_riff_presets()
if riff_presets:
    first_preset = next(iter(riff_presets.keys()))
    for index in range(NUM_TRIGGERS):
        trigger_selected_presets[index] = first_preset


@ui.page("/")
def index_page() -> None:
    global status_label, event_label, bpm_label, connection_badge, connection_detail_label, quantize_select, trigger_cards

    trigger_cards = {}
    ui.dark_mode().enable()
    ui.query("body").classes(add="bg-slate-950 text-slate-100")

    with ui.column().classes(
        "w-full gap-3 p-3 bg-slate-900/90 rounded-xl border border-slate-800 shadow-2xl"
    ):
        with ui.column().classes("gap-0"):
            ui.label("BeatBridge").classes("text-h5 text-cyan-300 font-semibold")
            ui.label(f"Version {APP_VERSION}").classes("text-caption text-slate-400")

        with ui.row().classes("w-full items-center gap-2 flex-wrap"):
            ui.button(
                "Defaults laden", on_click=reset_defaults, icon="restart_alt"
            ).props("outline color=grey-5")

        with ui.row().classes("w-full items-center gap-2 flex-wrap"):
            ui.label("BPM Modus").classes("text-slate-300")
            bpm_mode_widget = ui.select(
                options=BPM_MODE_OPTIONS,
                value=bpm_mode,
                on_change=lambda e: set_bpm_mode(e.value),
            ).classes("min-w-[160px] w-[180px]")
            with ui.row().classes("items-center gap-2").bind_visibility_from(
                bpm_mode_widget, "value", backward=lambda v: v == "single"
            ):
                ui.select(
                    options={str(i): f"Trigger {i} (A{i})" for i in range(NUM_TRIGGERS)},
                    value=str(bpm_source_trigger),
                    on_change=lambda e: set_bpm_source(e.value),
                ).classes("min-w-[160px] w-[180px]")
            ui.label("Note").classes("text-slate-300")
            ui.select(
                options=BPM_NOTE_DIVISION_OPTIONS,
                value=str(bpm_note_division),
                on_change=lambda e: set_bpm_note_division(e.value),
            ).classes("min-w-[120px] w-[140px]")
            ui.button("BPM Reset", on_click=reset_bpm, icon="timer_off").props(
                "outline color=grey-5"
            )

        with ui.row().classes("w-full items-center gap-2 flex-wrap"):
            ui.label("Quantize").classes("text-slate-300")
            quantize_select = ui.select(
                options=QUANTIZE_OPTIONS,
                value=str(quantize_mode),
                on_change=lambda e: set_quantize_mode(e.value),
            ).classes("min-w-[140px] w-[160px]")

        with ui.row().classes("w-full items-center gap-3 flex-wrap"):
            connection_badge = ui.badge("Suche").props("color=blue")
            connection_detail_label = ui.label("Suche Gerät...").classes(
                "text-subtitle2 text-slate-300"
            )

        with ui.row().classes("w-full items-center justify-between gap-3 flex-wrap"):
            status_label = ui.label("Nicht verbunden").classes(
                "text-subtitle2 text-slate-200"
            )
            with ui.row().classes("items-center gap-4"):
                event_label = ui.label("Events empfangen: 0").classes(
                    "text-subtitle2 text-cyan-300 font-medium"
                )
                bpm_label = ui.label("BPM: 0").classes(
                    "text-subtitle2 text-emerald-300 font-medium"
                )

    with ui.element("div").classes("w-full").style(
        "display:grid;grid-template-columns:repeat(auto-fit,minmax(290px,1fr));gap:12px;"
    ):
        for index in range(NUM_TRIGGERS):
            config = trigger_configs[index]
            perf = trigger_performance_configs[index]
            with ui.card().classes(
                "w-full bg-slate-900 text-slate-100 border border-slate-800 rounded-lg shadow-lg transition-all p-3"
            ) as card:
                ui.label(f"Trigger {index} (A{index})").classes(
                    "text-subtitle1 text-cyan-200 font-semibold"
                )

                with ui.row().classes("w-full items-end gap-2"):
                    instrument = ui.select(
                        options=list(INSTRUMENT_NOTE_MAP.keys()),
                        value=trigger_instruments[index],
                        label="Instrument",
                        on_change=lambda e, i=index: set_trigger_instrument(i, e.value),
                    ).classes("w-full")

                with ui.row().classes("w-full items-end gap-2 flex-wrap"):
                    play_mode = ui.select(
                        options=PLAY_MODE_OPTIONS,
                        value=str(perf.play_mode),
                        label="Mode",
                        on_change=lambda e, i=index: set_trigger_play_mode(i, e.value),
                    ).classes("w-[120px]")
                    preset = ui.select(
                        options={name: name for name in riff_presets.keys()},
                        value=(
                            trigger_selected_presets[index]
                            if trigger_selected_presets[index]
                            else None
                        ),
                        label="Preset",
                        on_change=lambda e, i=index: apply_riff_preset_to_trigger(
                            i, e.value
                        ),
                    ).classes("flex-1 min-w-[190px]")
                    if perf.play_mode != 1:
                        preset.disable()

                with ui.row().classes("w-full justify-between"):
                    peak_label = ui.label("Peak: 0").classes(
                        "text-subtitle2 text-slate-300"
                    )
                    velocity_label = ui.label("Velocity: 0").classes(
                        "text-subtitle2 text-slate-300"
                    )

                with ui.expansion("Einstellungen", icon="tune").classes(
                    "w-full bg-slate-950/40 rounded-lg p-2 mt-1"
                ):
                    note = ui.number(
                        "MIDI Note",
                        value=config.note,
                        min=0,
                        max=127,
                        step=1,
                        on_change=lambda e, i=index: set_trigger_field(
                            i, "note", e.value
                        ),
                    ).classes("w-full")
                    channel = ui.number(
                        "MIDI Channel",
                        value=config.channel,
                        min=1,
                        max=16,
                        step=1,
                        on_change=lambda e, i=index: set_trigger_field(
                            i, "channel", e.value
                        ),
                    ).classes("w-full")
                    threshold = ui.slider(
                        min=1,
                        max=1023,
                        value=config.threshold,
                        on_change=lambda e, i=index: set_trigger_field(
                            i, "threshold", e.value
                        ),
                    ).classes("w-full")
                    ui.label().bind_text_from(
                        threshold, "value", backward=lambda v: f"Threshold: {int(v)}"
                    ).classes("w-full text-slate-300")
                    release = ui.slider(
                        min=1,
                        max=1023,
                        value=config.release,
                        on_change=lambda e, i=index: set_trigger_field(
                            i, "release", e.value
                        ),
                    ).classes("w-full")
                    ui.label().bind_text_from(
                        release, "value", backward=lambda v: f"Release: {int(v)}"
                    ).classes("w-full text-slate-300")
                    peak_ms = ui.number(
                        "Peak Window (ms)",
                        value=config.peak_ms,
                        min=1,
                        max=500,
                        step=1,
                        on_change=lambda e, i=index: set_trigger_field(
                            i, "peak_ms", e.value
                        ),
                    ).classes("w-full")
                    noteoff_ms = ui.number(
                        "NoteOff Delay (ms)",
                        value=config.noteoff_ms,
                        min=1,
                        max=1000,
                        step=1,
                        on_change=lambda e, i=index: set_trigger_field(
                            i, "noteoff_ms", e.value
                        ),
                    ).classes("w-full")
                    retrigger_ms = ui.number(
                        "Retrigger Guard (ms)",
                        value=config.retrigger_ms,
                        min=1,
                        max=1000,
                        step=1,
                        on_change=lambda e, i=index: set_trigger_field(
                            i, "retrigger_ms", e.value
                        ),
                    ).classes("w-full")

                trigger_cards[index] = {
                    "card": card,
                    "peak_label": peak_label,
                    "velocity_label": velocity_label,
                    "instrument": instrument,
                    "play_mode": play_mode,
                    "preset": preset,
                    "note": note,
                    "channel": channel,
                    "threshold": threshold,
                    "release": release,
                    "peak_ms": peak_ms,
                    "noteoff_ms": noteoff_ms,
                    "retrigger_ms": retrigger_ms,
                }

    ui.timer(0.12, refresh_trigger_card_values)
    ui.timer(0.15, flush_pending_status)
    ui.timer(0.2, refresh_connection_state_ui)

    ensure_auto_connect_loop()


native_mode = os.getenv("DRUM_UI_NATIVE", "1") not in {"0", "false", "False"}

ui.run(
    title="BeatBridge",
    reload=False,
    port=8081,
    native=native_mode,
    window_size=(1280, 900),
)
