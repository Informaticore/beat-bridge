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
constexpr uint8_t kPlayModeSingle = 0;
constexpr uint8_t kPlayModeRiff = 1;
constexpr uint8_t kMaxRiffSteps = 4;
constexpr uint8_t kMaxScheduledNotes = 32;
constexpr uint8_t kDefaultQuantizeMode = 0;
constexpr uint8_t kQuantizeEighth = 0;
constexpr uint8_t kQuantizeSixteenth = 1;

struct RiffStep {
  int8_t semitoneOffset = 0;
  uint8_t velocityPercent = 100;
  uint16_t delayMs = 0;
  uint16_t lengthMs = 50;
};

struct ScheduledNote {
  bool active = false;
  bool started = false;
  uint8_t note = 0;
  uint8_t channel = 1;
  uint8_t velocity = 1;
  uint32_t onAtMs = 0;
  uint32_t offAtMs = 0;
};

struct PerformanceConfig {
  uint8_t quantizeMode = kDefaultQuantizeMode;
};

struct TriggerRiffConfig {
  uint8_t playMode = kPlayModeSingle;
  uint8_t stepCount = 3;
  RiffStep steps[kMaxRiffSteps] = {};
};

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
  uint16_t peak = 0;
  uint32_t peakStartMs = 0;
  uint32_t lastTriggerMs = 0;
};

TriggerState triggerStates[kNumTriggers];
TriggerConfig triggerConfigs[kNumTriggers];
TriggerRiffConfig triggerRiffConfigs[kNumTriggers];
ScheduledNote scheduledNotes[kMaxScheduledNotes];
PerformanceConfig performanceConfig;
char serialLineBuffer[kSerialLineBufferSize];
size_t serialLineLength = 0;
uint32_t grooveLastHitMs = 0;
uint16_t grooveBeatMs = 500;

constexpr RiffStep kDefaultRiffSteps[kNumTriggers][kMaxRiffSteps] = {
  {{0, 115, 0, 180}, {7, 100, 190, 170}, {12, 95, 380, 180}, {0, 90, 560, 160}},
  {{3, 110, 0, 170}, {10, 95, 180, 160}, {15, 90, 360, 170}, {10, 85, 540, 150}},
  {{7, 110, 0, 165}, {12, 95, 180, 155}, {19, 90, 360, 165}, {12, 85, 540, 150}},
  {{10, 110, 0, 165}, {15, 95, 180, 155}, {22, 90, 360, 165}, {15, 85, 540, 150}},
  {{12, 115, 0, 180}, {19, 100, 190, 170}, {24, 95, 380, 180}, {19, 90, 560, 160}},
};

uint8_t clampMidiNote(int note) {
  if (note < 0) {
    return 0;
  }
  if (note > 127) {
    return 127;
  }
  return static_cast<uint8_t>(note);
}

uint8_t clampVelocity(int velocity) {
  if (velocity < 1) {
    return 1;
  }
  if (velocity > 127) {
    return 127;
  }
  return static_cast<uint8_t>(velocity);
}

void printPerformanceLine() {
  Serial.printf("PERF %u\n", performanceConfig.quantizeMode);
}

void printRiffConfigLine(uint8_t index) {
  const TriggerRiffConfig& riff = triggerRiffConfigs[index];
  Serial.printf("RCFG %u %u %u\n", index, riff.playMode, riff.stepCount);
}

void printRiffStepLine(uint8_t index, uint8_t stepIndex) {
  const RiffStep& step = triggerRiffConfigs[index].steps[stepIndex];
  Serial.printf("RSTEP %u %u %d %u %u %u\n",
                index,
                stepIndex,
                static_cast<int>(step.semitoneOffset),
                step.velocityPercent,
                step.delayMs,
                step.lengthMs);
}

void resetPerformanceDefaults() {
  performanceConfig.quantizeMode = kDefaultQuantizeMode;
  grooveLastHitMs = 0;
  grooveBeatMs = 500;

  for (uint8_t i = 0; i < kNumTriggers; ++i) {
    TriggerRiffConfig& riff = triggerRiffConfigs[i];
    riff.playMode = kPlayModeSingle;
    riff.stepCount = 3;
    for (uint8_t stepIndex = 0; stepIndex < kMaxRiffSteps; ++stepIndex) {
      riff.steps[stepIndex] = kDefaultRiffSteps[i][stepIndex];
    }
  }
}

uint32_t quantizeBaseTime(uint32_t nowMs) {
  uint16_t beatMs = grooveBeatMs;
  if (beatMs < 120) {
    beatMs = 120;
  }
  if (beatMs > 2000) {
    beatMs = 2000;
  }

  uint16_t gridMs = beatMs / (performanceConfig.quantizeMode == kQuantizeSixteenth ? 4 : 2);
  if (gridMs < 20) {
    gridMs = 20;
  }

  const uint32_t remainder = nowMs % gridMs;
  if (remainder == 0) {
    return nowMs;
  }
  return nowMs + (gridMs - remainder);
}

void updateGrooveClock(uint32_t nowMs) {
  if (grooveLastHitMs == 0) {
    grooveLastHitMs = nowMs;
    return;
  }

  const uint32_t interval = nowMs - grooveLastHitMs;
  grooveLastHitMs = nowMs;
  if (interval < 120 || interval > 2000) {
    return;
  }

  grooveBeatMs = static_cast<uint16_t>((grooveBeatMs * 3 + interval) / 4);
}

void scheduleNote(uint8_t note, uint8_t velocity, uint8_t channel, uint32_t onAtMs, uint32_t offAtMs) {
  for (uint8_t i = 0; i < kMaxScheduledNotes; ++i) {
    if (!scheduledNotes[i].active) {
      ScheduledNote& slot = scheduledNotes[i];
      slot.active = true;
      slot.started = false;
      slot.note = note;
      slot.velocity = velocity;
      slot.channel = channel;
      slot.onAtMs = onAtMs;
      slot.offAtMs = offAtMs;
      return;
    }
  }

  ScheduledNote& fallback = scheduledNotes[0];
  if (fallback.active && fallback.started) {
    usbMIDI.sendNoteOff(fallback.note, 0, fallback.channel);
  }
  fallback.active = true;
  fallback.started = false;
  fallback.note = note;
  fallback.velocity = velocity;
  fallback.channel = channel;
  fallback.onAtMs = onAtMs;
  fallback.offAtMs = offAtMs;
}

void scheduleSingleHit(uint8_t index, uint32_t nowMs, uint8_t velocity) {
  const TriggerConfig& config = triggerConfigs[index];
  const uint32_t offAtMs = nowMs + config.noteOffDelayMs;
  scheduleNote(config.midiNote, velocity, config.midiChannel, nowMs, offAtMs);
}

void scheduleRiff(uint8_t index, uint32_t nowMs, uint8_t velocity) {
  const TriggerConfig& config = triggerConfigs[index];
  const TriggerRiffConfig& riff = triggerRiffConfigs[index];
  const uint32_t baseMs = quantizeBaseTime(nowMs);
  for (uint8_t stepIndex = 0; stepIndex < riff.stepCount; ++stepIndex) {
    const RiffStep& step = riff.steps[stepIndex];
    const uint32_t onAt = baseMs + step.delayMs;
    const uint32_t offAt = onAt + max(config.noteOffDelayMs, step.lengthMs);
    const uint8_t note = clampMidiNote(static_cast<int>(config.midiNote) + step.semitoneOffset);
    const uint8_t stepVelocity = clampVelocity((static_cast<int>(velocity) * step.velocityPercent) / 100);
    scheduleNote(note, stepVelocity, config.midiChannel, onAt, offAt);
  }
}

void processScheduledNotes(uint32_t nowMs) {
  for (uint8_t i = 0; i < kMaxScheduledNotes; ++i) {
    ScheduledNote& slot = scheduledNotes[i];
    if (!slot.active) {
      continue;
    }

    if (!slot.started && nowMs >= slot.onAtMs) {
      usbMIDI.sendNoteOn(slot.note, slot.velocity, slot.channel);
      slot.started = true;
    }

    if (slot.started && nowMs >= slot.offAtMs) {
      usbMIDI.sendNoteOff(slot.note, 0, slot.channel);
      slot.active = false;
      slot.started = false;
    }
  }
}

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
    printRiffConfigLine(i);
    for (uint8_t stepIndex = 0; stepIndex < kMaxRiffSteps; ++stepIndex) {
      printRiffStepLine(i, stepIndex);
    }
  }
  printPerformanceLine();
  Serial.println("CFG_END");
}

void printHelp() {
  Serial.println(
      "OK COMMANDS: ID, GET, SET <idx> <note> <channel> <th> <rel> <peak_ms> <off_ms> <retrig_ms>, PERF <quantize>, RCFG <idx> <mode> <steps>, RSTEP <idx> <step> <offset> <vel> <delay> <len>, RESET");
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

bool parseSigned(const char* token, int32_t* outValue) {
  if (token == nullptr || *token == '\0') {
    return false;
  }
  char* endPtr = nullptr;
  const long value = strtol(token, &endPtr, 10);
  if (endPtr == token || *endPtr != '\0') {
    return false;
  }
  *outValue = static_cast<int32_t>(value);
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
  resetPerformanceDefaults();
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

  if (strcmp(command, "PERF") == 0) {
    const char* quantizeToken = strtok(nullptr, " \t");
    if (quantizeToken == nullptr) {
      Serial.println("ERR PERF ARGUMENTS");
      return;
    }

    uint32_t quantizeValue = kDefaultQuantizeMode;
    if (!parseUnsigned(quantizeToken, &quantizeValue)) {
      Serial.println("ERR PERF PARSE");
      return;
    }

    if (quantizeValue > kQuantizeSixteenth) {
      Serial.println("ERR PERF RANGE");
      return;
    }

    performanceConfig.quantizeMode = static_cast<uint8_t>(quantizeValue);
    printPerformanceLine();
    Serial.println("OK PERF");
    return;
  }

  if (strcmp(command, "RCFG") == 0) {
    const char* tokens[3] = {};
    for (uint8_t i = 0; i < 3; ++i) {
      tokens[i] = strtok(nullptr, " \t");
      if (tokens[i] == nullptr) {
        Serial.println("ERR RCFG ARGUMENTS");
        return;
      }
    }

    uint32_t values[3] = {};
    for (uint8_t i = 0; i < 3; ++i) {
      if (!parseUnsigned(tokens[i], &values[i])) {
        Serial.println("ERR RCFG PARSE");
        return;
      }
    }

    if (values[0] >= kNumTriggers || values[1] > kPlayModeRiff || values[2] < 1 || values[2] > kMaxRiffSteps) {
      Serial.println("ERR RCFG RANGE");
      return;
    }

    const uint8_t index = static_cast<uint8_t>(values[0]);
    TriggerRiffConfig& riff = triggerRiffConfigs[index];
    riff.playMode = static_cast<uint8_t>(values[1]);
    riff.stepCount = static_cast<uint8_t>(values[2]);
    printRiffConfigLine(index);
    Serial.println("OK RCFG");
    return;
  }

  if (strcmp(command, "RSTEP") == 0) {
    const char* indexToken = strtok(nullptr, " \t");
    const char* stepToken = strtok(nullptr, " \t");
    const char* offsetToken = strtok(nullptr, " \t");
    const char* velocityToken = strtok(nullptr, " \t");
    const char* delayToken = strtok(nullptr, " \t");
    const char* lengthToken = strtok(nullptr, " \t");
    if (indexToken == nullptr || stepToken == nullptr || offsetToken == nullptr || velocityToken == nullptr ||
        delayToken == nullptr || lengthToken == nullptr) {
      Serial.println("ERR RSTEP ARGUMENTS");
      return;
    }

    uint32_t indexValue = 0;
    uint32_t stepValue = 0;
    int32_t offsetValue = 0;
    uint32_t velocityValue = 0;
    uint32_t delayValue = 0;
    uint32_t lengthValue = 0;

    if (!parseUnsigned(indexToken, &indexValue) || !parseUnsigned(stepToken, &stepValue) ||
        !parseSigned(offsetToken, &offsetValue) || !parseUnsigned(velocityToken, &velocityValue) ||
        !parseUnsigned(delayToken, &delayValue) || !parseUnsigned(lengthToken, &lengthValue)) {
      Serial.println("ERR RSTEP PARSE");
      return;
    }

    if (indexValue >= kNumTriggers || stepValue >= kMaxRiffSteps || offsetValue < -48 || offsetValue > 48 ||
        velocityValue < 1 || velocityValue > 127 || delayValue > 2000 || lengthValue < 1 || lengthValue > 2000) {
      Serial.println("ERR RSTEP RANGE");
      return;
    }

    const uint8_t index = static_cast<uint8_t>(indexValue);
    const uint8_t stepIndex = static_cast<uint8_t>(stepValue);
    RiffStep& step = triggerRiffConfigs[index].steps[stepIndex];
    step.semitoneOffset = static_cast<int8_t>(offsetValue);
    step.velocityPercent = static_cast<uint8_t>(velocityValue);
    step.delayMs = static_cast<uint16_t>(delayValue);
    step.lengthMs = static_cast<uint16_t>(lengthValue);
    printRiffStepLine(index, stepIndex);
    Serial.println("OK RSTEP");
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
      updateGrooveClock(nowMs);
      if (triggerRiffConfigs[index].playMode == kPlayModeRiff) {
        scheduleRiff(index, nowMs, velocity);
      } else {
        scheduleSingleHit(index, nowMs, velocity);
      }
      Serial.printf("EVT %u %u %u\n", index, state.peak, velocity);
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
  processScheduledNotes(nowMs);

  while (usbMIDI.read()) {
  }
}
