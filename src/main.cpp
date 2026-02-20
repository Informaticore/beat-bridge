#include <Arduino.h>
#include <stdlib.h>
#include <string.h>

namespace {
constexpr uint8_t kNumTriggers = 5;
constexpr const char* kDeviceId = "BEATBRIDGE_FW";
constexpr const char* kDeviceVersion = "1.0";
constexpr uint8_t kAdcPins[kNumTriggers] = {A0, A1, A2, A3, A4};
constexpr uint8_t kDefaultMidiNotes[kNumTriggers] = {36, 38, 42, 46, 49};
constexpr uint8_t kDefaultMidiChannel = 1;
constexpr uint16_t kDefaultTriggerThreshold = 120;
constexpr uint16_t kDefaultReleaseThreshold = 80;
constexpr uint32_t kDefaultPeakWindowMs = 8;
constexpr uint32_t kDefaultNoteOffDelayMs = 20;
constexpr uint32_t kDefaultRetriggerGuardMs = 35;
constexpr size_t kSerialLineBufferSize = 128;

struct TriggerConfig {
  uint8_t midiNote = 36;
  uint8_t midiChannel = kDefaultMidiChannel;
  uint16_t triggerThreshold = kDefaultTriggerThreshold;
  uint16_t releaseThreshold = kDefaultReleaseThreshold;
  uint16_t peakWindowMs = kDefaultPeakWindowMs;
  uint16_t noteOffDelayMs = kDefaultNoteOffDelayMs;
  uint16_t retriggerGuardMs = kDefaultRetriggerGuardMs;
};

struct TriggerState {
  bool armed = true;
  bool collectingPeak = false;
  bool noteActive = false;
  uint16_t peak = 0;
  uint32_t peakStartMs = 0;
  uint32_t noteOnMs = 0;
  uint32_t lastTriggerMs = 0;
};

TriggerState triggerStates[kNumTriggers];
TriggerConfig triggerConfigs[kNumTriggers];
char serialLineBuffer[kSerialLineBufferSize];
size_t serialLineLength = 0;

void printConfigLine(uint8_t index) {
  const TriggerConfig& config = triggerConfigs[index];
  Serial.printf(
      "CFG %u %u %u %u %u %u %u %u\n",
      index,
      config.midiNote,
      config.midiChannel,
      config.triggerThreshold,
      config.releaseThreshold,
      config.peakWindowMs,
      config.noteOffDelayMs,
      config.retriggerGuardMs);
}

void printAllConfigs() {
  Serial.println("CFG_BEGIN");
  for (uint8_t i = 0; i < kNumTriggers; ++i) {
    printConfigLine(i);
  }
  Serial.println("CFG_END");
}

void printHelp() {
  Serial.println("OK COMMANDS: ID, GET, SET <idx> <note> <channel> <th> <rel> <peak_ms> <off_ms> <retrig_ms>, RESET");
}

void printIdentity() {
  Serial.printf("ID %s TEENSY41 %s\n", kDeviceId, kDeviceVersion);
}

bool parseUnsigned(const char* token, uint32_t* outValue) {
  if (token == nullptr || *token == '\0') {
    return false;
  }
  char* endPtr = nullptr;
  const unsigned long value = strtoul(token, &endPtr, 10);
  if (endPtr == token || *endPtr != '\0') {
    return false;
  }
  *outValue = static_cast<uint32_t>(value);
  return true;
}

void resetConfigsToDefaults() {
  for (uint8_t i = 0; i < kNumTriggers; ++i) {
    TriggerConfig& config = triggerConfigs[i];
    config.midiNote = kDefaultMidiNotes[i];
    config.midiChannel = kDefaultMidiChannel;
    config.triggerThreshold = kDefaultTriggerThreshold;
    config.releaseThreshold = kDefaultReleaseThreshold;
    config.peakWindowMs = kDefaultPeakWindowMs;
    config.noteOffDelayMs = kDefaultNoteOffDelayMs;
    config.retriggerGuardMs = kDefaultRetriggerGuardMs;
  }
}

void processSerialCommand(char* line) {
  char* command = strtok(line, " \t");
  if (command == nullptr) {
    return;
  }

  if (strcmp(command, "GET") == 0) {
    printAllConfigs();
    Serial.println("OK GET");
    return;
  }

  if (strcmp(command, "ID") == 0) {
    printIdentity();
    Serial.println("OK ID");
    return;
  }

  if (strcmp(command, "RESET") == 0) {
    resetConfigsToDefaults();
    printAllConfigs();
    Serial.println("OK RESET");
    return;
  }

  if (strcmp(command, "SET") == 0) {
    const char* tokens[8] = {};
    for (uint8_t i = 0; i < 8; ++i) {
      tokens[i] = strtok(nullptr, " \t");
      if (tokens[i] == nullptr) {
        Serial.println("ERR SET ARGUMENTS");
        return;
      }
    }

    uint32_t values[8] = {};
    for (uint8_t i = 0; i < 8; ++i) {
      if (!parseUnsigned(tokens[i], &values[i])) {
        Serial.println("ERR SET PARSE");
        return;
      }
    }

    const uint32_t indexValue = values[0];
    if (indexValue >= kNumTriggers) {
      Serial.println("ERR SET INDEX");
      return;
    }

    if (values[1] > 127 || values[2] < 1 || values[2] > 16 || values[3] > 1023 || values[4] > 1023 ||
        values[5] > 500 || values[6] > 1000 || values[7] > 1000) {
      Serial.println("ERR SET RANGE");
      return;
    }

    const uint8_t index = static_cast<uint8_t>(indexValue);
    TriggerConfig& config = triggerConfigs[index];
    config.midiNote = static_cast<uint8_t>(values[1]);
    config.midiChannel = static_cast<uint8_t>(values[2]);
    config.triggerThreshold = static_cast<uint16_t>(values[3]);
    config.releaseThreshold = static_cast<uint16_t>(values[4]);
    config.peakWindowMs = static_cast<uint16_t>(values[5]);
    config.noteOffDelayMs = static_cast<uint16_t>(values[6]);
    config.retriggerGuardMs = static_cast<uint16_t>(values[7]);

    if (config.releaseThreshold > config.triggerThreshold) {
      config.releaseThreshold = config.triggerThreshold;
    }

    printConfigLine(index);
    Serial.println("OK SET");
    return;
  }

  if (strcmp(command, "HELP") == 0) {
    printHelp();
    return;
  }

  Serial.println("ERR CMD");
}

void pollSerialCommands() {
  while (Serial.available() > 0) {
    const int incoming = Serial.read();
    if (incoming < 0) {
      return;
    }

    const char character = static_cast<char>(incoming);
    if (character == '\r') {
      continue;
    }

    if (character == '\n') {
      serialLineBuffer[serialLineLength] = '\0';
      if (serialLineLength > 0) {
        processSerialCommand(serialLineBuffer);
      }
      serialLineLength = 0;
      continue;
    }

    if (serialLineLength < (kSerialLineBufferSize - 1)) {
      serialLineBuffer[serialLineLength++] = character;
    }
  }
}

uint8_t mapPeakToVelocity(uint16_t peak, uint16_t threshold) {
  if (peak <= threshold) {
    return 1;
  }
  const long velocity = map(peak, threshold, 1023, 1, 127);
  return static_cast<uint8_t>(constrain(velocity, 1, 127));
}

void processTrigger(uint8_t index, uint32_t nowMs) {
  const uint16_t sample = analogRead(kAdcPins[index]);
  TriggerState& state = triggerStates[index];
  const TriggerConfig& config = triggerConfigs[index];

  if (state.collectingPeak) {
    if (sample > state.peak) {
      state.peak = sample;
    }

    if ((nowMs - state.peakStartMs) >= config.peakWindowMs) {
      const uint8_t velocity = mapPeakToVelocity(state.peak, config.triggerThreshold);
      usbMIDI.sendNoteOn(config.midiNote, velocity, config.midiChannel);
      Serial.printf("EVT %u %u %u\n", index, state.peak, velocity);
      state.noteActive = true;
      state.noteOnMs = nowMs;
      state.collectingPeak = false;
      state.lastTriggerMs = nowMs;
    }
  } else if (state.armed &&
             sample >= config.triggerThreshold &&
             (nowMs - state.lastTriggerMs) >= config.retriggerGuardMs) {
    state.collectingPeak = true;
    state.peak = sample;
    state.peakStartMs = nowMs;
    state.armed = false;
  }

  if (!state.armed && sample <= config.releaseThreshold) {
    state.armed = true;
  }

  if (state.noteActive && (nowMs - state.noteOnMs) >= config.noteOffDelayMs) {
    usbMIDI.sendNoteOff(config.midiNote, 0, config.midiChannel);
    state.noteActive = false;
  }
}
}  // namespace

void setup() {
  analogReadResolution(10);
  Serial.begin(115200);
  resetConfigsToDefaults();
  for (uint8_t i = 0; i < kNumTriggers; ++i) {
    pinMode(kAdcPins[i], INPUT_DISABLE);
  }
  Serial.println("READY");
  printIdentity();
  printHelp();
  printAllConfigs();
}

void loop() {
  pollSerialCommands();

  const uint32_t nowMs = millis();
  for (uint8_t i = 0; i < kNumTriggers; ++i) {
    processTrigger(i, nowMs);
  }

  while (usbMIDI.read()) {
  }
}
