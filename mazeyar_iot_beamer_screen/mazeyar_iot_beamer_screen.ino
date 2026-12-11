#include <AES.h>
#include <GCM.h>
#include "secure_commands.h"

// Beetle Bluno v1.1 / DFR0339. Seriele monitor: 115200 baud.
// Hardware, veiligheidsgrenzen en aansluitingen.
const bool MOTOR_ENABLED = true;
const unsigned long MOVE_TIMEOUT = 60000;
const unsigned long RELEASE_TIMEOUT = 10000;
const unsigned long PULSE_TIMEOUT = 5000;
const unsigned long MAGNET_CALIBRATION_TIMEOUT = 120000;
const unsigned long SWITCH_DEBOUNCE = 30;
const unsigned long HALL_DEBOUNCE = 30;
const unsigned long HALL_MIN_PERIOD = 80; // Negeer een tweede flank van dezelfde magneet.
const unsigned long HALL_MIN_GAP = 50; // Een echte volgende magneet vereist een stabiele tussenruimte.
const unsigned long MAX_HOME_PULSES = 500;
const byte SPEED_HOME = 90, SPEED_MOVE = 120;
const byte RPWM = 3, LPWM = 5, HALL = 2, LED = 4;
const byte LIMIT_NC = A0, LIMIT_NO = A1;
const byte LED_GREEN = A2, LED_BLUE = A3;
const unsigned long PULSE_PERIOD = 4000; // milliseconden per volledige puls
const byte LED_MAX = 80; // maximale helderheid (0-255)
// RGB met gemeenschappelijke kathode.
byte testColor = 0;
unsigned long colorTestStarted = 0;
unsigned long confirmationStarted = 0;
bool confirming = false;
// Verwissel true/false als de motor bij homing de verkeerde kant op draait.
const bool RETRACT_USES_RPWM = true;

enum State {
  UNINITIALIZED, HOMING, RELEASING_SWITCH, READY, EXTENDING, EXTENDED,
  RETRACTING, MAGNET_CALIBRATING, ERROR_NO_HALL_PULSE,
  ERROR_MOVE_TIMEOUT, ERROR_LIMIT_WIRING, ERROR_HOME_PULSES,
  ERROR_LIMIT_UNEXPECTED, ERROR_CALIBRATION_INCOMPLETE,
  ERROR_CALIBRATION_STORAGE, ERROR_MANUAL_STOP
};
State state = UNINITIALIZED;
long position = 0;
bool positionKnown = false;
unsigned long entered = 0, lastPulse = 0, homePulses = 0;
unsigned long invalidSince = 0, switchChanged = 0, buttonChanged = 0;
unsigned long lastHallStart = 0;
unsigned long lastHallRelease = 0;
bool hallLowAccepted = false;
bool invalidTiming = false, stablePressed = false, candidatePressed = false;
bool buttonRaw = HIGH, buttonStable = HIGH, extendAfterHome = false;

// Persistente configuratie. De replay-teller gebruikt EEPROM 0..319;
// deze twee transactionele slots staan daar bewust ruim buiten.
const byte CONFIG_MARKER = 0xc7, CONFIG_VERSION = 1, CONFIG_SLOTS = 2, CONFIG_RECORD_BYTES = 15;
const int CONFIG_EEPROM_BASE = 512;
const byte CALIBRATED_FLAG = 0x01;
const byte PULSE_TARGET_FLAG = 0x02;
struct DeviceConfig {
  byte magnetCount;
  uint16_t travelValue; // Graden of direct pulstarget, afhankelijk van PULSE_TARGET_FLAG.
  uint16_t magnetPeriodMs;
  uint16_t magnetWidthMs;
  uint16_t magnetGapMs;
  byte flags;
  uint16_t generation;
};
DeviceConfig config = {5, 360, 0, 0, 0, 0, 0};

// Meetwaarden van één magneetkalibratiesessie.
bool calibrateAfterHome = false, calibrationIgnoringCurrentMagnet = false, calibrationAwaitingRelease = false;
byte calibrationMagnetsSeen = 0, calibrationPeriodSamples = 0, calibrationWidthSamples = 0, calibrationGapSamples = 0;
unsigned long calibrationLastStart = 0, calibrationLastRelease = 0, calibrationSignalStarted = 0;
unsigned long calibrationPeriodsTotal = 0, calibrationWidthsTotal = 0, calibrationGapsTotal = 0;
unsigned long calibrationLastPeriod = 0, calibrationLastWidth = 0, calibrationLastGap = 0;

// EEPROM-indeling en doelpositie.
bool validConfiguration(const DeviceConfig &candidate) {
  return candidate.magnetCount >= 2 && candidate.magnetCount <= 32 &&
         candidate.travelValue >= 1 && candidate.travelValue <= ((candidate.flags & PULSE_TARGET_FLAG) ? 320 : 3600);
}
byte configChecksum(const byte *data) {
  byte checksum = 0x3d;
  for (byte i = 0; i < 13; ++i) { checksum = (checksum << 1) | (checksum >> 7); checksum ^= data[i]; }
  return checksum;
}
void encodeConfig(const DeviceConfig &source, byte *data) {
  data[0] = CONFIG_VERSION; data[1] = source.magnetCount;
  data[2] = source.travelValue >> 8; data[3] = source.travelValue;
  data[4] = source.magnetPeriodMs >> 8; data[5] = source.magnetPeriodMs;
  data[6] = source.magnetWidthMs >> 8; data[7] = source.magnetWidthMs;
  data[8] = source.magnetGapMs >> 8; data[9] = source.magnetGapMs;
  data[10] = source.flags; data[11] = source.generation >> 8; data[12] = source.generation;
}
bool decodeConfig(const byte *data, DeviceConfig &target) {
  if (data[0] != CONFIG_VERSION) return false;
  target.magnetCount = data[1]; target.travelValue = ((uint16_t)data[2] << 8) | data[3];
  target.magnetPeriodMs = ((uint16_t)data[4] << 8) | data[5];
  target.magnetWidthMs = ((uint16_t)data[6] << 8) | data[7];
  target.magnetGapMs = ((uint16_t)data[8] << 8) | data[9];
  target.flags = data[10]; target.generation = ((uint16_t)data[11] << 8) | data[12];
  return validConfiguration(target);
}
bool loadConfiguration() {
  bool found = false; DeviceConfig newest;
  for (byte slot = 0; slot < CONFIG_SLOTS; ++slot) {
    int base = CONFIG_EEPROM_BASE + slot * CONFIG_RECORD_BYTES; byte data[13];
    if (EEPROM.read(base) != CONFIG_MARKER) continue;
    for (byte i = 0; i < 13; ++i) data[i] = EEPROM.read(base + 1 + i);
    if (EEPROM.read(base + 14) != configChecksum(data)) continue;
    DeviceConfig candidate;
    if (!decodeConfig(data, candidate)) continue;
    if (!found || candidate.generation >= newest.generation) { newest = candidate; found = true; }
  }
  if (found) config = newest;
  return found;
}
bool saveConfiguration(DeviceConfig next) {
  next.generation = config.generation + 1;
  byte latest = CONFIG_SLOTS - 1; uint16_t largest = 0;
  for (byte slot = 0; slot < CONFIG_SLOTS; ++slot) {
    int base = CONFIG_EEPROM_BASE + slot * CONFIG_RECORD_BYTES; byte data[13];
    if (EEPROM.read(base) != CONFIG_MARKER) continue;
    for (byte i = 0; i < 13; ++i) data[i] = EEPROM.read(base + 1 + i);
    DeviceConfig candidate;
    if (EEPROM.read(base + 14) == configChecksum(data) && decodeConfig(data, candidate) && candidate.generation >= largest) {
      largest = candidate.generation; latest = slot;
    }
  }
  int base = CONFIG_EEPROM_BASE + ((latest + 1) % CONFIG_SLOTS) * CONFIG_RECORD_BYTES; byte data[13];
  encodeConfig(next, data);
  EEPROM.update(base, 0);
  for (byte i = 0; i < 13; ++i) EEPROM.update(base + 1 + i, data[i]);
  EEPROM.update(base + 14, configChecksum(data)); EEPROM.update(base, CONFIG_MARKER);
  for (byte i = 0; i < 13; ++i) if (EEPROM.read(base + 1 + i) != data[i]) return false;
  if (EEPROM.read(base) != CONFIG_MARKER || EEPROM.read(base + 14) != configChecksum(data)) return false;
  config = next; return true;
}
long targetPulseCount() {
  if (config.flags & PULSE_TARGET_FLAG) return config.travelValue;
  unsigned long pulses = ((unsigned long)config.magnetCount * config.travelValue + 180UL) / 360UL;
  return pulses > 0 ? pulses : 1;
}

// Motoruitgang: nooit beide richtingen tegelijk aansturen.
void stopMotor() { analogWrite(RPWM, 0); analogWrite(LPWM, 0); }
void drive(bool retract, byte speed) {
  if (!MOTOR_ENABLED) { stopMotor(); return; }
  bool right = retract == RETRACT_USES_RPWM;
  analogWrite(right ? LPWM : RPWM, 0);
  analogWrite(right ? RPWM : LPWM, speed);
}

// Machineleesbare BLE/seriële interface. Alle regels eindigen op LF.
// Onbekende velden mogen door een ESP32-gateway genegeerd worden.
void printStateName() {
  switch (state) {
    case UNINITIALIZED: Serial.print(F("UNINITIALIZED")); break;
    case HOMING: Serial.print(F("HOMING")); break;
    case RELEASING_SWITCH: Serial.print(F("RELEASING_SWITCH")); break;
    case READY: Serial.print(F("READY")); break;
    case EXTENDING: Serial.print(F("EXTENDING")); break;
    case EXTENDED: Serial.print(F("EXTENDED")); break;
    case RETRACTING: Serial.print(F("RETRACTING")); break;
    case MAGNET_CALIBRATING: Serial.print(F("MAGNET_CALIBRATING")); break;
    case ERROR_NO_HALL_PULSE: Serial.print(F("ERROR_NO_HALL_PULSE")); break;
    case ERROR_MOVE_TIMEOUT: Serial.print(F("ERROR_MOVE_TIMEOUT")); break;
    case ERROR_LIMIT_WIRING: Serial.print(F("ERROR_LIMIT_WIRING")); break;
    case ERROR_HOME_PULSES: Serial.print(F("ERROR_HOME_PULSES")); break;
    case ERROR_LIMIT_UNEXPECTED: Serial.print(F("ERROR_LIMIT_UNEXPECTED")); break;
    case ERROR_CALIBRATION_INCOMPLETE: Serial.print(F("ERROR_CALIBRATION_INCOMPLETE")); break;
    case ERROR_CALIBRATION_STORAGE: Serial.print(F("ERROR_CALIBRATION_STORAGE")); break;
    case ERROR_MANUAL_STOP: Serial.print(F("ERROR_MANUAL_STOP")); break;
  }
}
bool isErrorState() { return state >= ERROR_NO_HALL_PULSE; }
bool isMovingState() {
  return state == HOMING || state == RETRACTING || state == RELEASING_SWITCH ||
         state == EXTENDING || state == MAGNET_CALIBRATING;
}
void publishState(const __FlashStringHelper* event) {
  bool nc = digitalRead(LIMIT_NC), no = digitalRead(LIMIT_NO);
  Serial.print(F("BEAMER|1|STATE|event=")); Serial.print(event);
  Serial.print(F("|state=")); printStateName();
  Serial.print(F("|position=")); Serial.print(position);
  Serial.print(F("|position_known=")); Serial.print(positionKnown ? 1 : 0);
  Serial.print(F("|target_pulses=")); Serial.print(targetPulseCount());
  Serial.print(F("|moving=")); Serial.print(isMovingState() ? 1 : 0);
  Serial.print(F("|limit="));
  if (nc == no) Serial.print(F("INVALID"));
  else Serial.print(nc == HIGH ? F("PRESSED") : F("RELEASED"));
  Serial.print(F("|motor_enabled=")); Serial.print(MOTOR_ENABLED ? 1 : 0);
  Serial.print(F("|magnets=")); Serial.print(config.magnetCount);
  Serial.print(F("|travel_mode=")); Serial.print(config.flags & PULSE_TARGET_FLAG ? F("pulses") : F("degrees"));
  Serial.print(F("|travel_degrees=")); Serial.print(config.flags & PULSE_TARGET_FLAG ? 0 : config.travelValue);
  Serial.print(F("|travel_pulses=")); Serial.print(targetPulseCount());
  Serial.print(F("|magnet_calibrated=")); Serial.print(config.flags & CALIBRATED_FLAG ? 1 : 0);
  Serial.print(F("|magnet_period_ms=")); Serial.print(config.magnetPeriodMs);
  Serial.print(F("|magnet_width_ms=")); Serial.print(config.magnetWidthMs);
  Serial.print(F("|magnet_gap_ms=")); Serial.println(config.magnetGapMs);
}
void publishAck(char command) {
  Serial.print(F("BEAMER|1|ACK|command=")); Serial.println(command);
}
void publishNack(char command, const __FlashStringHelper* reason) {
  Serial.print(F("BEAMER|1|NACK|command=")); Serial.print(command);
  Serial.print(F("|reason=")); Serial.println(reason);
}

// Toestandswisselingen en magneetkalibratie.
void transition(State next) {
  stopMotor(); state = next; entered = lastPulse = millis();
  publishState(isErrorState() ? F("error") : F("transition"));
}
void fail(State error) {
  stopMotor(); transition(error);
}
void beginHome(bool extend, bool retractState) {
  extendAfterHome = extend; homePulses = 0;
  transition(retractState ? RETRACTING : HOMING);
}
void publishCalibration(const __FlashStringHelper* phase) {
  Serial.print(F("BEAMER|1|CALIBRATION|phase=")); Serial.print(phase);
  Serial.print(F("|magnets_seen=")); Serial.print(calibrationMagnetsSeen);
  Serial.print(F("|magnets_required=")); Serial.print(config.magnetCount);
  Serial.print(F("|period_ms=")); Serial.print(calibrationLastPeriod);
  Serial.print(F("|width_ms=")); Serial.print(calibrationLastWidth);
  Serial.print(F("|gap_ms=")); Serial.println(calibrationLastGap);
}
void beginMagnetCalibration() {
  positionKnown = false; // De kalibratie beweegt zonder de normale positieteller.
  calibrationMagnetsSeen = calibrationPeriodSamples = calibrationWidthSamples = calibrationGapSamples = 0;
  calibrationPeriodsTotal = calibrationWidthsTotal = calibrationGapsTotal = 0;
  calibrationLastPeriod = calibrationLastWidth = calibrationLastGap = 0;
  calibrationLastStart = calibrationLastRelease = calibrationSignalStarted = 0;
  calibrationAwaitingRelease = false;
  // Een actieve Hall-magneet op de nulpositie is geen nieuwe magneet in de meting.
  calibrationIgnoringCurrentMagnet = buttonStable == LOW;
  if (calibrationIgnoringCurrentMagnet) hallLowAccepted = true;
  lastHallStart = lastHallRelease = 0;
  transition(MAGNET_CALIBRATING); publishCalibration(F("started"));
}
uint16_t averageCalibrationValue(unsigned long total, byte samples) {
  if (!samples) return 0;
  unsigned long average = total / samples;
  return average > 65535UL ? 65535 : (uint16_t)average;
}
void finishMagnetCalibration() {
  if (calibrationPeriodSamples == 0 || calibrationWidthSamples != config.magnetCount) {
    fail(ERROR_CALIBRATION_INCOMPLETE); return;
  }
  DeviceConfig next = config;
  next.magnetPeriodMs = averageCalibrationValue(calibrationPeriodsTotal, calibrationPeriodSamples);
  next.magnetWidthMs = averageCalibrationValue(calibrationWidthsTotal, calibrationWidthSamples);
  next.magnetGapMs = averageCalibrationValue(calibrationGapsTotal, calibrationGapSamples);
  next.flags |= CALIBRATED_FLAG;
  if (!saveConfiguration(next)) { fail(ERROR_CALIBRATION_STORAGE); return; }
  publishCalibration(F("saved")); publishState(F("magnet_calibrated"));
  // De meting beweegt het scherm; zoek daarna altijd opnieuw de fysieke nulpositie.
  beginHome(false, true);
}
void hallSignalStarted(unsigned long now) {
  lastPulse = now;
  if (state == EXTENDING) { position++; publishState(F("position")); }
  if ((state == HOMING || state == RETRACTING) && position > 0) {
    position--;
    publishState(F("position"));
  }
  if (state == HOMING || state == RETRACTING || state == RELEASING_SWITCH) homePulses++;
  if (state != MAGNET_CALIBRATING) return;
  if (calibrationIgnoringCurrentMagnet) return;
  calibrationMagnetsSeen++;
  calibrationSignalStarted = now;
  calibrationLastPeriod = calibrationLastStart ? now - calibrationLastStart : 0;
  calibrationLastGap = calibrationLastRelease ? now - calibrationLastRelease : 0;
  calibrationLastWidth = 0;
  if (calibrationLastStart) { calibrationPeriodsTotal += calibrationLastPeriod; calibrationPeriodSamples++; }
  if (calibrationLastRelease) { calibrationGapsTotal += calibrationLastGap; calibrationGapSamples++; }
  calibrationLastStart = now;
  if (calibrationMagnetsSeen >= config.magnetCount) calibrationAwaitingRelease = true;
}
void hallSignalEnded(unsigned long now) {
  if (state != MAGNET_CALIBRATING) return;
  if (calibrationIgnoringCurrentMagnet) { calibrationIgnoringCurrentMagnet = false; calibrationLastRelease = now; return; }
  if (calibrationSignalStarted) {
    calibrationLastWidth = now - calibrationSignalStarted;
    calibrationWidthsTotal += calibrationLastWidth; calibrationWidthSamples++;
    calibrationLastRelease = now; calibrationSignalStarted = 0;
    publishCalibration(F("magnet"));
  }
  if (calibrationAwaitingRelease) finishMagnetCalibration();
}
void setup() {
  pinMode(RPWM, OUTPUT); pinMode(LPWM, OUTPUT); stopMotor();
  pinMode(LED, OUTPUT); pinMode(LED_GREEN, OUTPUT); pinMode(LED_BLUE, OUTPUT);
  digitalWrite(LED, LOW); digitalWrite(LED_GREEN, LOW); digitalWrite(LED_BLUE, LOW);
  pinMode(HALL, INPUT_PULLUP);
  pinMode(LIMIT_NC, INPUT_PULLUP); pinMode(LIMIT_NO, INPUT_PULLUP);
  Serial.begin(115200);
  entered = millis();
  loadSequence();
  if (!loadConfiguration() && !saveConfiguration(config)) { fail(ERROR_CALIBRATION_STORAGE); return; }
  publishState(F("boot"));
  // Positie is na een stroomuitval onbekend, ook met een opgeslagen configuratie.
  // Zoek daarom altijd opnieuw de fysieke nulpositie voordat uitrollen mogelijk is.
  beginHome(false, false);
}
// Statusled: toestand, kleurtest en commandobevestiging.
void updateStatusLed(unsigned long now) {
  // Software-PWM: de twee hardware-PWM-pinnen zijn voor de motor.
  if (now - colorTestStarted >= 3000) testColor = 0;
  unsigned long elapsed = now - entered;
  unsigned long phase = elapsed % PULSE_PERIOD;
  unsigned long half = PULSE_PERIOD / 2;
  unsigned long x = phase <= half ? phase * 255UL / half : (PULSE_PERIOD - phase) * 255UL / half;
  // Smoothstep: nul helling aan het begin en einde van elke fade.
  unsigned long eased = x * x * (765UL - 2UL * x) / 65025UL;
  byte brightness = (byte)(eased * LED_MAX / 255UL);
  if (state == EXTENDED && elapsed >= PULSE_PERIOD) brightness = 0;
  byte red = 0, green = 0, blue = 0;
  if (isErrorState()) red = brightness;
  else if (state == READY || state == EXTENDED) green = brightness;
  else { red = brightness; green = brightness; } // aandacht: geel
  if (testColor) {
    red = testColor == 1 ? LED_MAX : 0;
    green = testColor == 2 ? LED_MAX : 0;
    blue = testColor == 3 ? LED_MAX : 0;
  }
  if (confirming) {
    unsigned long t = now - confirmationStarted;
    if (t >= 600) confirming = false;
    else { red = 0; green = (t / 100) % 2 ? LED_MAX : 0; blue = (t / 100) % 2 ? 0 : LED_MAX; }
  }
  byte pwmPhase = (micros() % 2048UL) / 8;
  digitalWrite(LED, pwmPhase < red ? HIGH : LOW);
  digitalWrite(LED_GREEN, pwmPhase < green ? HIGH : LOW);
  digitalWrite(LED_BLUE, pwmPhase < blue ? HIGH : LOW);
}

// Hall-ingang: één flank per gedebouncete magneet.
void pollHall(unsigned long now) {
  bool raw = digitalRead(HALL);
  if (raw != buttonRaw) { buttonRaw = raw; buttonChanged = now; }
  if (now - buttonChanged >= HALL_DEBOUNCE && raw != buttonStable) {
    buttonStable = raw;
    if (raw == LOW) {
      hallLowAccepted = (!lastHallStart || now - lastHallStart >= HALL_MIN_PERIOD) &&
                        (!lastHallRelease || now - lastHallRelease >= HALL_MIN_GAP);
      if (hallLowAccepted) {
        lastHallStart = now;
        hallSignalStarted(now);
      }
    }
    else {
      lastHallRelease = now;
      if (hallLowAccepted) hallSignalEnded(now);
      hallLowAccepted = false;
    }
  }
}

// Alleen geauthenticeerde opdrachten bereiken deze dispatcher.
void processCommands(bool valid) {
  while (Serial.available()) {
    char c; uint16_t value; bool hasValue;
    if (!consumeSecureCommand(Serial.read(), c, value, hasValue)) continue;
    bool accepted = false;
    const __FlashStringHelper* rejectReason = F("invalid_state");
    if (c == 'q') { publishState(F("query")); accepted = true; }
    else if (c == 'p') { Serial.println(F("BEAMER|1|DIAGNOSTIC|event=return_test")); accepted = true; }
    else if (c >= '1' && c <= '3') { testColor = c - '0'; colorTestStarted = millis(); accepted = true; }
    else if (c == 's') { fail(ERROR_MANUAL_STOP); accepted = true; }
    else if (c == 'c' && isErrorState()) { positionKnown = false; transition(UNINITIALIZED); accepted = true; }
    else if (c == 'm' && hasValue && state == READY && value >= 2 && value <= 32) {
      DeviceConfig next = config; next.magnetCount = value;
      next.magnetPeriodMs = next.magnetWidthMs = next.magnetGapMs = 0; next.flags &= ~CALIBRATED_FLAG;
      if (saveConfiguration(next)) { publishState(F("magnet_count_changed")); accepted = true; }
      else rejectReason = F("storage_failed");
    }
    else if (c == 'd' && hasValue && state == READY && value >= 1 && value <= 3600) {
      DeviceConfig next = config; next.travelValue = value; next.flags &= ~PULSE_TARGET_FLAG;
      if (saveConfiguration(next)) { publishState(F("travel_changed")); accepted = true; }
      else rejectReason = F("storage_failed");
    }
    else if (c == 't' && hasValue && state == READY && value >= 1 && value <= 320) {
      DeviceConfig next = config; next.travelValue = value; next.flags |= PULSE_TARGET_FLAG;
      if (saveConfiguration(next)) { publishState(F("travel_changed")); accepted = true; }
      else rejectReason = F("storage_failed");
    }
    else if (c == 'k' && valid && !isErrorState() && (state == UNINITIALIZED || state == READY || state == EXTENDED)) {
      if (state == READY) beginMagnetCalibration();
      else { calibrateAfterHome = true; beginHome(false, state == EXTENDED); }
      accepted = true;
    }
    else if (valid && !isErrorState() && (state == UNINITIALIZED || state == READY || state == EXTENDED)) {
      if (c == 'h') { beginHome(false, false); accepted = true; }
      if (c == 'e') { beginHome(true, false); accepted = true; }
      if (c == 'r') { beginHome(false, true); accepted = true; }
    }
    if (accepted) { publishAck(c); confirming = true; confirmationStarted = millis(); }
    else publishNack(c, rejectReason);
  }
}

// Tijdslimieten en de mechanische toestandsmachine.
void updateMotion(unsigned long now, bool valid, bool pressed) {
  if (!valid || isErrorState()) return;
  bool moving = isMovingState();
  if (moving && now - entered >= (state == MAGNET_CALIBRATING ? MAGNET_CALIBRATION_TIMEOUT : (state == RELEASING_SWITCH ? RELEASE_TIMEOUT : MOVE_TIMEOUT))) { fail(ERROR_MOVE_TIMEOUT); return; }
  if (moving && now - lastPulse >= PULSE_TIMEOUT) { fail(ERROR_NO_HALL_PULSE); return; }
  if ((state == HOMING || state == RETRACTING || state == RELEASING_SWITCH) && homePulses >= MAX_HOME_PULSES) { fail(ERROR_HOME_PULSES); return; }
  switch (state) {
    case HOMING: case RETRACTING:
      if (pressed) { stopMotor(); if (stablePressed) transition(RELEASING_SWITCH); }
      else drive(true, SPEED_HOME);
      break;
    case RELEASING_SWITCH:
      if (!pressed) {
        stopMotor();
        if (!stablePressed) {
          position = 0;
          positionKnown = true;
          if (calibrateAfterHome) { calibrateAfterHome = false; beginMagnetCalibration(); }
          else { transition(READY); if (extendAfterHome) transition(EXTENDING); }
        }
      }
      else drive(false, SPEED_HOME);
      break;
    case EXTENDING:
      if (pressed) { fail(ERROR_LIMIT_UNEXPECTED); break; }
      if (position >= targetPulseCount()) transition(EXTENDED); else drive(false, SPEED_MOVE);
      break;
    case MAGNET_CALIBRATING:
      if (pressed) { fail(ERROR_LIMIT_UNEXPECTED); break; }
      drive(false, SPEED_HOME);
      break;
    case READY: case EXTENDED:
      if (pressed) fail(ERROR_LIMIT_UNEXPECTED);
      break;
    default: stopMotor(); break;
  }
}

void loop() {
  unsigned long now = millis();
  bool nc = digitalRead(LIMIT_NC), no = digitalRead(LIMIT_NO);
  bool valid = nc != no;
  bool pressed = (nc == HIGH && no == LOW);
  // Een ongeldige combinatie stopt de motor onmiddellijk; korte dender wordt gedoogd.
  if (!valid) {
    stopMotor();
    if (!invalidTiming) { invalidTiming = true; invalidSince = now; }
    if (now - invalidSince >= SWITCH_DEBOUNCE && !isErrorState()) fail(ERROR_LIMIT_WIRING);
  } else {
    invalidTiming = false;
    if (pressed != candidatePressed) { candidatePressed = pressed; switchChanged = now; }
    if (now - switchChanged >= SWITCH_DEBOUNCE) stablePressed = candidatePressed;
  }
  updateStatusLed(now);
  pollHall(now);
  processCommands(valid);
  // Cryptografie en EEPROM kunnen tijd kosten: meet veiligheidslimieten opnieuw.
  updateMotion(millis(), valid, pressed);
}
