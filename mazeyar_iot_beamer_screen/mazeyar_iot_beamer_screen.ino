#include <WiFi.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <Preferences.h>
#include <ArduinoOTA.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include "authentication.h"
#include "web_assets.h"
#include "setup_page.h"
#include "wifi_config.h"

// ESP32-WROOM-32 devboard. Seriele monitor: 115200 baud.
// Hardware, veiligheidsgrenzen en aansluitingen.
const bool MOTOR_ENABLED = true;
const unsigned long MOVE_TIMEOUT = 60000;
const unsigned long RELEASE_TIMEOUT = 10000;
const unsigned long PULSE_TIMEOUT = 5000;
const unsigned long MAGNET_CALIBRATION_TIMEOUT = 120000;
const unsigned long STATE_HEARTBEAT = 10000;
const unsigned long WIFI_RETRY_INITIAL = 10000;
const unsigned long WIFI_RETRY_MAX = 300000;
const unsigned long WIFI_CONNECTING_GRACE = 30000;
const unsigned long WIFI_SETUP_FALLBACK = 90000;
const unsigned long WIFI_SETUP_AP_LIFETIME = 120000;
const unsigned long SWITCH_DEBOUNCE = 30;
const unsigned long MANUAL_BUTTON_DEBOUNCE = 30;
const unsigned long MANUAL_BUTTON_RESET_HOLD = 10000;
const unsigned long MANUAL_BUTTON_FACTORY_RESET_HOLD = 30000;
const unsigned long HALL_DEBOUNCE = 30;
const unsigned long HALL_MIN_PERIOD = 80; // Negeer een tweede flank van dezelfde magneet.
const unsigned long HALL_MIN_GAP = 50; // Een echte volgende magneet vereist een stabiele tussenruimte.
const unsigned long MAX_HOME_PULSES = 500;
const byte SPEED_HOME = 90, SPEED_MOVE = 120, SPEED_DIAGNOSTIC = 75;
const unsigned long DIAGNOSTIC_JOG_MS = 250;
const byte RPWM = 25, LPWM = 26, HALL = 27, LED = 16;
const byte LIMIT_NC = 32, LIMIT_NO = 33;
const byte LED_GREEN = 17, LED_BLUE = 18, BUTTON_LED = 19, MANUAL_BUTTON = 23;
const unsigned long MAGNET_FLASH_MS = 60;
const unsigned long PULSE_PERIOD = 4000; // milliseconden per volledige puls
const byte LED_MAX = 80; // maximale helderheid (0-255)
// RGB met gemeenschappelijke kathode.
byte testColor = 0;
unsigned long colorTestStarted = 0;
unsigned long confirmationStarted = 0;
bool confirming = false;
bool magnetFlashActive = false;
unsigned long magnetFlashStarted = 0;
// Verwissel true/false als de motor bij homing de verkeerde kant op draait.
const bool RETRACT_USES_RPWM = true;

enum State {
  UNINITIALIZED, HOMING, RELEASING_SWITCH, READY, PAUSED, EXTENDING, EXTENDED,
  RETRACTING, MAGNET_CALIBRATING, ERROR_NO_HALL_PULSE,
  ERROR_MOVE_TIMEOUT, ERROR_LIMIT_WIRING, ERROR_HOME_PULSES,
  ERROR_LIMIT_UNEXPECTED, ERROR_CALIBRATION_INCOMPLETE,
  ERROR_CALIBRATION_STORAGE, ERROR_MANUAL_STOP
};
State state = UNINITIALIZED;
enum class DiagnosticJog : byte { Stopped, Extend, Retract };
enum class ManualDirection : byte { Automatic, Extend, Retract };
ManualDirection nextManualDirection = ManualDirection::Automatic;
bool magnetDiagnostic = false;
DiagnosticJog diagnosticJog = DiagnosticJog::Stopped;
unsigned long diagnosticJogStarted = 0;
long position = 0;
bool positionKnown = false;
unsigned long entered = 0, lastPulse = 0, homePulses = 0;
unsigned long lastStateHeartbeat = 0;
unsigned long invalidSince = 0, switchChanged = 0, buttonChanged = 0;
unsigned long lastHallStart = 0;
unsigned long lastHallRelease = 0;
bool hallLowAccepted = false;
bool invalidTiming = false, stablePressed = false, candidatePressed = false;
bool buttonRaw = HIGH, buttonStable = HIGH, extendAfterHome = false;
// Een bij het opstarten ingedrukte knop moet eerst worden losgelaten.
bool manualButtonRaw = HIGH, manualButtonStable = HIGH;
bool manualButtonArmed = false, manualButtonLongHandled = false, manualButtonClickEligible = false;
bool manualButtonInterrupted = false, manualButtonFactoryResetHandled = false;
unsigned long manualButtonChanged = 0, manualButtonPressedAt = 0;

// Persistente configuratie in de NVS van de ESP32.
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

// Opgeslagen configuratie en doelpositie.
bool validConfiguration(const DeviceConfig &candidate) {
  return candidate.magnetCount >= 2 && candidate.magnetCount <= 32 &&
         candidate.travelValue >= 1 && candidate.travelValue <= ((candidate.flags & PULSE_TARGET_FLAG) ? 320 : 3600);
}
Preferences preferences;
Authentication authentication(preferences);
WebServer server(80);
DNSServer setupDns;
String lastCommandResponse;
String diagnosticResponse;
unsigned long lastWifiAttempt = 0;
unsigned long wifiRetryDelay = WIFI_RETRY_INITIAL;
unsigned long wifiOutageStartedAt = 0;
unsigned long lastSetupApAttempt = 0;
unsigned long setupSucceededAt = 0;
bool setupApActive = false;
bool saveWifiAfterConnect = false;
bool homeAfterWifiSetup = false;
bool otaStarted = false;
bool otaUnavailable = false;
unsigned int otaNextProgressPercent = 10;
String setupToken;
String setupApName;

enum class WifiSetupState : byte { Unconfigured, Connecting, Ready, StorageError };
WifiSetupState wifiSetupState = WifiSetupState::Unconfigured;

const uint32_t WIFI_CONFIG_VERSION = 1;
SavedWifi savedWifi = {};
SavedWifi pendingWifi = {};

bool validWifiConfig(const SavedWifi& value) {
  return value.version == WIFI_CONFIG_VERSION &&
         strnlen(value.ssid, sizeof(value.ssid)) > 0 &&
         strnlen(value.ssid, sizeof(value.ssid)) <= 32 &&
         strnlen(value.password, sizeof(value.password)) <= 63;
}

bool loadWifiConfig(SavedWifi& value) {
  if (preferences.getBytesLength("wifi") != sizeof(value)) return false;
  return preferences.getBytes("wifi", &value, sizeof(value)) == sizeof(value) && validWifiConfig(value);
}

bool startSetupAccessPoint() {
  if (setupApActive) return true;
  lastSetupApAttempt = millis();
  WiFi.mode(WIFI_AP_STA);
  setupApName = "Bioscoopscherm van Mazeyar";
  if (!WiFi.softAP(setupApName.c_str(), "mazeyar.nl")) {
    Serial.println(F("Installatiewifi kon niet starten"));
    return false;
  }
  setupToken = String(esp_random(), HEX) + String(esp_random(), HEX);
  setupDns.start(53, "*", WiFi.softAPIP());
  setupApActive = true;
  Serial.print(F("Installatiewifi: ")); Serial.println(setupApName);
  Serial.print(F("Open: http://")); Serial.println(WiFi.softAPIP());
  return true;
}

void connectToWifi(const SavedWifi& value) {
  WiFi.mode(setupApActive ? WIFI_AP_STA : WIFI_STA);
  WiFi.setAutoReconnect(false);
  WiFi.begin(value.ssid, value.password);
  lastWifiAttempt = millis();
  wifiOutageStartedAt = lastWifiAttempt;
  wifiRetryDelay = WIFI_RETRY_INITIAL;
  wifiSetupState = WifiSetupState::Connecting;
}

void retryWifiConnection(unsigned long now, wl_status_t status) {
  if (wifiSetupState != WifiSetupState::Connecting) return;
  if (status == WL_CONNECTED) {
    wifiRetryDelay = WIFI_RETRY_INITIAL;
    return;
  }
  if (status == WL_IDLE_STATUS) return; // Verbonden met access point; IP-adres volgt nog.
  unsigned long waitTime = wifiRetryDelay;
  if (status == WL_DISCONNECTED && waitTime < WIFI_CONNECTING_GRACE) {
    waitTime = WIFI_CONNECTING_GRACE; // Deze status kan ook tijdens verbinden voorkomen.
  }
  if (now - lastWifiAttempt < waitTime) return;
  WiFi.STA.connect(); // Verbreekt een inmiddels geslaagde verbinding niet.
  lastWifiAttempt = now;
  wifiRetryDelay = wifiRetryDelay >= WIFI_RETRY_MAX / 2 ? WIFI_RETRY_MAX : wifiRetryDelay * 2;
}

void finishWifiConnection(unsigned long now) {
  if (wifiSetupState != WifiSetupState::Connecting) return;
  if (saveWifiAfterConnect) {
    if (WiFi.SSID() != String(pendingWifi.ssid)) return;
    if (preferences.putBytes("wifi", &pendingWifi, sizeof(pendingWifi)) != sizeof(pendingWifi)) {
      wifiSetupState = WifiSetupState::StorageError;
      return;
    }
    savedWifi = pendingWifi;
    memset(&pendingWifi, 0, sizeof(pendingWifi));
    saveWifiAfterConnect = false;
  }
  wifiSetupState = WifiSetupState::Ready;
  setupSucceededAt = now;
  if (homeAfterWifiSetup && state == UNINITIALIZED) {
    homeAfterWifiSetup = false;
    beginHome(false, false);
  }
}

bool loadConfiguration() {
  if (preferences.getBytesLength("config") != sizeof(DeviceConfig)) return false;
  DeviceConfig candidate;
  if (preferences.getBytes("config", &candidate, sizeof(candidate)) != sizeof(candidate) || !validConfiguration(candidate)) return false;
  config = candidate;
  return true;
}
bool saveConfiguration(DeviceConfig next) {
  if (!validConfiguration(next)) return false;
  next.generation = config.generation + 1;
  if (preferences.putBytes("config", &next, sizeof(next)) != sizeof(next)) return false;
  config = next;
  return true;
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

// Machineleesbare statusregels voor seriële diagnose en de HTTP-interface.
const char* stateName() {
  switch (state) {
    case UNINITIALIZED: return "UNINITIALIZED";
    case HOMING: return "HOMING";
    case RELEASING_SWITCH: return "RELEASING_SWITCH";
    case READY: return "READY";
    case PAUSED: return "PAUSED";
    case EXTENDING: return "EXTENDING";
    case EXTENDED: return "EXTENDED";
    case RETRACTING: return "RETRACTING";
    case MAGNET_CALIBRATING: return "MAGNET_CALIBRATING";
    case ERROR_NO_HALL_PULSE: return "ERROR_NO_HALL_PULSE";
    case ERROR_MOVE_TIMEOUT: return "ERROR_MOVE_TIMEOUT";
    case ERROR_LIMIT_WIRING: return "ERROR_LIMIT_WIRING";
    case ERROR_HOME_PULSES: return "ERROR_HOME_PULSES";
    case ERROR_LIMIT_UNEXPECTED: return "ERROR_LIMIT_UNEXPECTED";
    case ERROR_CALIBRATION_INCOMPLETE: return "ERROR_CALIBRATION_INCOMPLETE";
    case ERROR_CALIBRATION_STORAGE: return "ERROR_CALIBRATION_STORAGE";
    case ERROR_MANUAL_STOP: return "ERROR_MANUAL_STOP";
  }
  return "UNKNOWN";
}
bool isErrorState() { return state >= ERROR_NO_HALL_PULSE; }
bool isMovingState() {
  return state == HOMING || state == RETRACTING || state == RELEASING_SWITCH ||
         state == EXTENDING || state == MAGNET_CALIBRATING;
}

// Een uniek wachtwoord blijft buiten de broncode en wordt alleen lokaal serieel getoond.
void startOtaIfAvailable() {
  if (otaStarted || otaUnavailable || !authentication.isConfigured() || wifiSetupState != WifiSetupState::Ready || WiFi.status() != WL_CONNECTED) return;
  if (!esp_ota_get_next_update_partition(nullptr)) {
    Serial.println(F("OTA niet beschikbaar: tweede firmwarepartitie ontbreekt"));
    otaUnavailable = true;
    return;
  }
  String password = preferences.getString("ota_password", "");
  if (password.length() != 32) {
    uint8_t randomBytes[16];
    esp_fill_random(randomBytes, sizeof(randomBytes));
    const char hex[] = "0123456789abcdef";
    password = "";
    for (uint8_t value : randomBytes) {
      password += hex[value >> 4];
      password += hex[value & 15];
    }
    if (preferences.putString("ota_password", password) != password.length()) {
      Serial.println(F("OTA niet beschikbaar: wachtwoord opslaan mislukt"));
      otaUnavailable = true;
      return;
    }
  }
  ArduinoOTA.setHostname("bioscoopscherm");
  ArduinoOTA.setPassword(password.c_str());
  // De standaardwachttijd van core 3.0.3 is 1 s per ontvangen gegevensblok.
  ArduinoOTA.setTimeout(5000);
  ArduinoOTA.onStart([]() {
    stopMotor();
    otaNextProgressPercent = 10;
    if (ArduinoOTA.getCommand() != U_FLASH) {
      Update.abort();
      Serial.println(F("OTA: alleen firmware-updates zijn toegestaan"));
    } else {
      Serial.println(F("OTA: firmware ontvangen; motor blijft uit"));
    }
  });
  ArduinoOTA.onProgress([](unsigned int received, unsigned int total) {
    if (!total) return;
    unsigned int percent = (uint64_t)received * 100 / total;
    if (percent >= otaNextProgressPercent) {
      Serial.printf("OTA: %u%% ontvangen\n", percent);
      otaNextProgressPercent = (percent / 10 + 1) * 10;
    }
  });
  ArduinoOTA.onError([](ota_error_t error) {
    stopMotor();
    Serial.printf("OTA mislukt (code %u)\n", static_cast<unsigned>(error));
    if (error == OTA_RECEIVE_ERROR) Serial.println(F("OTA: te lang geen gegevens ontvangen"));
  });
  ArduinoOTA.onEnd([]() { Serial.println(F("OTA ontvangen; opnieuw opstarten")); });
  ArduinoOTA.begin();
  otaStarted = true;
  Serial.println(F("OTA beschikbaar als bioscoopscherm; bewaar deze code prive:"));
  Serial.println(password);
}
String stateLine(const char* event) {
  bool nc = digitalRead(LIMIT_NC), no = digitalRead(LIMIT_NO);
  String line = "BEAMER|1|STATE|event=";
  line += event;
  line += "|state="; line += stateName();
  line += "|position="; line += position;
  line += "|position_known="; line += positionKnown ? 1 : 0;
  line += "|target_pulses="; line += targetPulseCount();
  line += "|moving="; line += (isMovingState() || diagnosticJog != DiagnosticJog::Stopped) ? 1 : 0;
  line += "|magnet_diagnostic="; line += magnetDiagnostic ? 1 : 0;
  line += "|hall_active="; line += digitalRead(HALL) == LOW ? 1 : 0;
  line += "|limit="; line += nc == no ? "INVALID" : nc == HIGH ? "PRESSED" : "RELEASED";
  line += "|motor_enabled="; line += MOTOR_ENABLED ? 1 : 0;
  line += "|magnets="; line += config.magnetCount;
  line += "|travel_mode="; line += config.flags & PULSE_TARGET_FLAG ? "pulses" : "degrees";
  line += "|travel_degrees="; line += config.flags & PULSE_TARGET_FLAG ? 0 : config.travelValue;
  line += "|travel_pulses="; line += targetPulseCount();
  line += "|magnet_calibrated="; line += config.flags & CALIBRATED_FLAG ? 1 : 0;
  line += "|magnet_period_ms="; line += config.magnetPeriodMs;
  line += "|magnet_width_ms="; line += config.magnetWidthMs;
  line += "|magnet_gap_ms="; line += config.magnetGapMs;
  line += "|magnets_seen="; line += calibrationMagnetsSeen;
  return line;
}
void publishState(const __FlashStringHelper* event) {
  Serial.println(stateLine(String(event).c_str()));
}
void publishAck(char command) {
  lastCommandResponse = String("BEAMER|1|ACK|command=") + command;
  Serial.println(lastCommandResponse);
}
void publishNack(char command, const __FlashStringHelper* reason) {
  lastCommandResponse = String("BEAMER|1|NACK|command=") + command + "|reason=" + String(reason);
  Serial.println(lastCommandResponse);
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
  if (isMovingState() || diagnosticJog != DiagnosticJog::Stopped) {
    magnetFlashActive = true;
    magnetFlashStarted = now;
  }
  lastPulse = now;
  // Na een knopstop kunnen nog pulsen van het uitlopen binnenkomen.
  bool coastingOut = state == PAUSED && nextManualDirection == ManualDirection::Retract;
  bool coastingIn = state == PAUSED && nextManualDirection == ManualDirection::Extend;
  if (state == EXTENDING || coastingOut) { position++; publishState(F("position")); }
  if ((state == HOMING || state == RETRACTING || coastingIn) && position > 0) {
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
bool supportedCommand(char command, bool hasValue);
void executeCommand(char c, uint16_t value, bool hasValue, bool valid);

bool isSetupClient() {
  return setupApActive && server.client().localIP() == WiFi.softAPIP();
}

String requestSessionToken() {
  String header = server.header("Authorization");
  return header.startsWith("Bearer ") ? header.substring(7) : String();
}

bool requireAuthentication() {
  server.sendHeader("Cache-Control", "no-store");
  if (!isSetupClient() && authentication.authorized(requestSessionToken())) return true;
  server.send(401, "text/plain", "Log eerst in");
  return false;
}

bool redirectSetupClient() {
  if (!isSetupClient()) return false;
  server.sendHeader("Location", "/setup");
  server.send(302, "text/plain", "Installatie openen");
  return true;
}

String escapeHtml(const String& text) {
  String escaped;
  for (size_t i = 0; i < text.length(); ++i) {
    switch (text[i]) {
      case '&': escaped += F("&amp;"); break;
      case '<': escaped += F("&lt;"); break;
      case '>': escaped += F("&gt;"); break;
      case '"': escaped += F("&quot;"); break;
      case '\'': escaped += F("&#39;"); break;
      default: escaped += text[i]; break;
    }
  }
  return escaped;
}

void showSetupPage() {
  if (!isSetupClient()) { server.send(403, "text/plain", "Alleen via installatiewifi"); return; }
  if (wifiSetupState == WifiSetupState::Ready && !authentication.isConfigured()) {
    server.sendHeader("Location", "/setup/status");
    server.send(302, "text/plain", "Account instellen"); return;
  }
  if (isMovingState()) { server.send(503, "text/plain", "Wacht tot de motor stilstaat"); return; }
  String networks;
  int found = WiFi.scanNetworks();
  for (int i = 0; i < found; ++i) {
    String ssid = WiFi.SSID(i);
    if (ssid.isEmpty()) continue;
    String safeName = escapeHtml(ssid);
    networks += "<option value=\"" + safeName + "\">" + safeName + "</option>";
  }
  WiFi.scanDelete();
  String page = FPSTR(SETUP_PAGE);
  page.replace("%TOKEN%", setupToken);
  page.replace("%NETWORKS%", networks);
  page.replace("%AUTH%", authentication.isConfigured() ?
    "<p>Bevestig je bestaande account om wifi te wijzigen.</p><label>Gebruikersnaam</label><input name='username' maxlength='32' required autocomplete='username'><label>Accountwachtwoord</label><input name='account_password' type='password' maxlength='64' required autocomplete='current-password'>" : "");
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/html; charset=utf-8", page);
}

void showSetupStatus() {
  if (!isSetupClient()) { server.send(403, "text/plain", "Alleen via installatiewifi"); return; }
  String page = F("<!doctype html><html lang='nl'><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>");
  if (wifiSetupState == WifiSetupState::Connecting) page += F("<meta http-equiv='refresh' content='3'>");
  page += F("<title>Wifi instellen</title></head><body style='font:16px system-ui;max-width:32rem;margin:2rem auto;padding:1rem'><h1>Beamer instellen</h1>");
  if (wifiSetupState == WifiSetupState::Ready && authentication.hasStorageError()) {
    page += F("<p>Accountopslag is ongeldig. Een fabrieksreset is nodig om opnieuw te beginnen; die wist ook wifi en kalibratie.</p>");
  } else if (wifiSetupState == WifiSetupState::Ready && !authentication.isConfigured()) {
    page += F("<p>Wifi is verbonden. Maak nu je account aan.</p><form method='post' action='/setup/account'>");
    page += F("<input type='hidden' name='token' value='"); page += escapeHtml(setupToken); page += F("'>");
    page += F("<p><label>Gebruikersnaam<br><input name='username' maxlength='32' required autocomplete='username'></label></p>");
    page += F("<p><label>Wachtwoord (minimaal 12 tekens)<br><input type='password' name='password' minlength='12' maxlength='64' required autocomplete='new-password'></label></p>");
    page += F("<p><label>Herhaal wachtwoord<br><input type='password' name='confirmation' minlength='12' maxlength='64' required autocomplete='new-password'></label></p>");
    page += F("<button type='submit'>Account aanmaken</button></form>");
  } else if (wifiSetupState == WifiSetupState::Ready) {
    page += F("<p>Verbonden. Open na het verbinden met je thuiswifi:</p><p><a href='http://");
    page += WiFi.localIP().toString();
    page += F("/'>http://"); page += WiFi.localIP().toString(); page += F("/</a></p>");
  } else if (wifiSetupState == WifiSetupState::StorageError) {
    page += F("<p>Verbonden, maar opslaan is mislukt. Probeer de installatie opnieuw.</p><p><a href='/setup'>Opnieuw instellen</a></p>");
  } else {
    page += F("<p>Verbinden met je thuiswifi. Dit kan even duren.</p><p>Duurt het langer dan een minuut? Controleer de netwerknaam en het wachtwoord.</p><p><a href='/setup'>Andere gegevens invoeren</a></p>");
  }
  page += F("</body></html>");
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/html; charset=utf-8", page);
}

void receiveSetupAccount() {
  if (!isSetupClient() || setupToken.isEmpty() || server.arg("token") != setupToken || authentication.isConfigured()) {
    server.send(403, "text/plain", "Installatiesessie ongeldig"); return;
  }
  if (wifiSetupState != WifiSetupState::Ready || WiFi.status() != WL_CONNECTED || isMovingState() || diagnosticJog != DiagnosticJog::Stopped) {
    server.send(503, "text/plain", "Wacht tot wifi verbonden is en de motor stilstaat; ga dan terug en probeer opnieuw."); return;
  }
  String username = server.arg("username"), password = server.arg("password");
  if (password != server.arg("confirmation") || username.isEmpty() || username.length() > 32 || password.length() < 12 || password.length() > 64) {
    server.send(400, "text/plain", "Gebruik een gebruikersnaam en tweemaal hetzelfde wachtwoord van 12 tot 64 tekens."); return;
  }
  if (!authentication.createAccount(username, password)) { server.send(500, "text/plain", "Account opslaan mislukt"); return; }
  setupSucceededAt = millis();
  server.sendHeader("Location", "/setup/status");
  server.send(303, "text/plain", "Account aangemaakt");
}

void receiveSetupCredentials() {
  if (!isSetupClient() || server.arg("token") != setupToken) {
    server.send(403, "text/plain", "Installatiesessie ongeldig"); return;
  }
  if (authentication.hasStorageError()) {
    server.send(503, "text/plain", "Accountopslag ongeldig; fabrieksreset nodig."); return;
  }
  if (isMovingState()) { server.send(503, "text/plain", "Wacht tot de motor stilstaat"); return; }
  if (authentication.isConfigured()) {
    static unsigned long previousAttempt = 0;
    static bool attempted = false;
    if (attempted && millis() - previousAttempt < 3000) { server.send(429, "text/plain", "Wacht enkele seconden en probeer opnieuw."); return; }
    attempted = true; previousAttempt = millis();
    if (!authentication.verify(server.arg("username"), server.arg("account_password"))) {
      server.send(401, "text/plain", "Gebruikersnaam of wachtwoord onjuist"); return;
    }
  }
  String ssid = server.arg("ssid");
  if (ssid.isEmpty()) ssid = server.arg("network");
  String password = server.arg("password");
  if (ssid.isEmpty() || ssid.length() > 32 || password.length() > 63 ||
      strlen(ssid.c_str()) != ssid.length() || strlen(password.c_str()) != password.length()) {
    server.send(400, "text/plain", "Ongeldige netwerknaam of wachtwoord"); return;
  }
  memset(&pendingWifi, 0, sizeof(pendingWifi));
  pendingWifi.version = WIFI_CONFIG_VERSION;
  ssid.toCharArray(pendingWifi.ssid, sizeof(pendingWifi.ssid));
  password.toCharArray(pendingWifi.password, sizeof(pendingWifi.password));
  saveWifiAfterConnect = true;
  connectToWifi(pendingWifi);
  server.sendHeader("Location", "/setup/status");
  server.send(303, "text/plain", "Verbinden");
}

void setup() {
  pinMode(RPWM, OUTPUT); pinMode(LPWM, OUTPUT); stopMotor();
  pinMode(LED, OUTPUT); pinMode(LED_GREEN, OUTPUT); pinMode(LED_BLUE, OUTPUT);
  digitalWrite(LED, LOW); digitalWrite(LED_GREEN, LOW); digitalWrite(LED_BLUE, LOW);
  pinMode(BUTTON_LED, OUTPUT); digitalWrite(BUTTON_LED, LOW);
  pinMode(MANUAL_BUTTON, INPUT_PULLUP);
  pinMode(HALL, INPUT_PULLUP);
  pinMode(LIMIT_NC, INPUT_PULLUP); pinMode(LIMIT_NO, INPUT_PULLUP);
  Serial.begin(115200);
  entered = millis();
  if (!preferences.begin("beamer", false)) { fail(ERROR_CALIBRATION_STORAGE); return; }
  if (!loadConfiguration() && !saveConfiguration(config)) { fail(ERROR_CALIBRATION_STORAGE); return; }
  authentication.load();
  publishState(F("boot"));
  WiFi.persistent(false);
  if (loadWifiConfig(savedWifi)) {
    // Na herstart is de positie onbekend, ook als wifi en kalibratie bewaard zijn.
    if (!authentication.isConfigured()) startSetupAccessPoint();
    beginHome(false, false);
    connectToWifi(savedWifi);
  } else {
    homeAfterWifiSetup = true;
    startSetupAccessPoint();
  }
  server.on("/setup", HTTP_GET, showSetupPage);
  server.on("/setup/status", HTTP_GET, showSetupStatus);
  server.on("/setup/connect", HTTP_POST, receiveSetupCredentials);
  server.on("/setup/account", HTTP_POST, receiveSetupAccount);
  server.on(WEB_INDEX_PATH, HTTP_GET, []() {
    if (redirectSetupClient()) return;
    server.sendHeader("Content-Encoding", "gzip");
    server.sendHeader("Cache-Control", "no-cache");
    server.send_P(200, "text/html; charset=utf-8", WEB_INDEX_GZ, WEB_INDEX_GZ_SIZE);
  });
  server.on(WEB_JS_PATH, HTTP_GET, []() {
    server.sendHeader("Content-Encoding", "gzip");
    server.send_P(200, "application/javascript; charset=utf-8", WEB_JS_GZ, WEB_JS_GZ_SIZE);
  });
  server.on(WEB_CSS_PATH, HTTP_GET, []() {
    server.sendHeader("Content-Encoding", "gzip");
    server.send_P(200, "text/css; charset=utf-8", WEB_CSS_GZ, WEB_CSS_GZ_SIZE);
  });
  server.on("/api/login", HTTP_POST, []() {
    server.sendHeader("Cache-Control", "no-store");
    if (isSetupClient() || server.header("X-Beamer-UI") != "1") { server.send(403, "text/plain", "Ongeldige aanvraag"); return; }
    if (!authentication.isConfigured()) { server.send(503, "text/plain", "Stel eerst een account in via de installatiewifi."); return; }
    if (isMovingState() || diagnosticJog != DiagnosticJog::Stopped) { server.send(503, "text/plain", "Wacht tot de motor stilstaat."); return; }
    static unsigned long previousAttempt = 0;
    static bool attempted = false;
    if (attempted && millis() - previousAttempt < 3000) { server.send(429, "text/plain", "Wacht enkele seconden en probeer opnieuw."); return; }
    attempted = true; previousAttempt = millis();
    if (!authentication.verify(server.arg("username"), server.arg("password"))) { server.send(401, "text/plain", "Gebruikersnaam of wachtwoord onjuist"); return; }
    String token;
    if (!authentication.createSession(server.arg("remember") == "1", token)) { server.send(503, "text/plain", "Geen vrije sessie of opslaan mislukt; log uit op een ander apparaat."); return; }
    server.send(200, "text/plain", token);
  });
  server.on("/api/logout", HTTP_POST, []() {
    if (!requireAuthentication()) return;
    if (server.header("X-Beamer-UI") != "1") { server.send(403, "text/plain", "Ongeldige aanvraag"); return; }
    if (!authentication.revoke(requestSessionToken())) { server.send(500, "text/plain", "Uitloggen mislukt"); return; }
    server.send(200, "text/plain", "Uitgelogd");
  });
  server.on("/api/state", HTTP_GET, []() {
    if (!requireAuthentication()) return;
    server.send(200, "text/plain; charset=utf-8", stateLine("query") + "\n");
  });
  server.on("/api/ota-code", HTTP_POST, []() {
    if (!requireAuthentication()) return;
    if (server.header("X-Beamer-UI") != "1") {
      server.send(403, "text/plain", "Alleen via de webapp op het lokale netwerk");
      return;
    }
    if (!otaStarted || wifiSetupState != WifiSetupState::Ready || WiFi.status() != WL_CONNECTED) {
      server.send(503, "text/plain", "OTA is nog niet beschikbaar; wacht tot wifi verbonden is en de motor stilstaat.");
      return;
    }
    String password = preferences.getString("ota_password", "");
    if (password.length() != 32) {
      server.send(503, "text/plain", "OTA-code niet beschikbaar");
      return;
    }
    server.send(200, "text/plain", password);
  });
  const char* acceptedHeaders[] = {"X-Beamer-UI", "Authorization"};
  server.collectHeaders(acceptedHeaders, 2);
  server.on("/api/command", HTTP_POST, []() {
    if (!requireAuthentication()) return;
    if (server.header("X-Beamer-UI") != "1") {
      server.send(403, "text/plain", "Bediening via de webapp vereist");
      return;
    }
    const String commandText = server.arg("command");
    const String valueText = server.arg("value");
    bool hasValue = valueText.length() > 0;
    unsigned long parsedValue = 0;
    bool validValue = !hasValue;
    if (hasValue && valueText.length() <= 5) {
      validValue = true;
      for (size_t i = 0; i < valueText.length(); ++i) {
        if (valueText[i] < '0' || valueText[i] > '9') { validValue = false; break; }
        parsedValue = parsedValue * 10 + valueText[i] - '0';
      }
      if (parsedValue > 65535) validValue = false;
    }
    if (commandText.length() != 1 || !validValue || !supportedCommand(commandText[0], hasValue)) {
      server.send(400, "text/plain; charset=utf-8", "BEAMER|1|NACK|reason=invalid_command\n");
      return;
    }
    diagnosticResponse = "";
    executeCommand(commandText[0], (uint16_t)parsedValue, hasValue,
                   digitalRead(LIMIT_NC) != digitalRead(LIMIT_NO));
    server.send(200, "text/plain; charset=utf-8", lastCommandResponse + "\n" + diagnosticResponse + stateLine("query") + "\n");
  });
  server.onNotFound([]() {
    if (redirectSetupClient()) return;
    server.send(404, "text/plain", "Niet gevonden");
  });
  server.begin();
}
// Statusled: toestand, kleurtest en commandobevestiging.
void updateStatusLed(unsigned long now) {
  // ESP32 LEDC genereert PWM onafhankelijk van netwerk en hoofdloop.
  if (magnetFlashActive && now - magnetFlashStarted >= MAGNET_FLASH_MS) magnetFlashActive = false;
  if (magnetFlashActive && (!isErrorState() || magnetDiagnostic)) {
    analogWrite(LED, 40); analogWrite(LED_GREEN, 150); analogWrite(LED_BLUE, 255);
    return;
  }
  if (magnetDiagnostic) {
    analogWrite(LED, 0); analogWrite(LED_GREEN, 0);
    analogWrite(LED_BLUE, digitalRead(HALL) == LOW ? 255 : 0);
    return;
  }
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
  analogWrite(LED, red);
  analogWrite(LED_GREEN, green);
  analogWrite(LED_BLUE, blue);
}

// De knopled toont alleen een bekende nulpositie; bij beweging ademt de led.
void updateButtonLed(unsigned long now) {
  byte brightness = 0;
  if (diagnosticJog != DiagnosticJog::Stopped || (!magnetDiagnostic && isMovingState())) {
    unsigned long phase = now % PULSE_PERIOD;
    unsigned long half = PULSE_PERIOD / 2;
    unsigned long x = phase <= half ? phase * 255UL / half : (PULSE_PERIOD - phase) * 255UL / half;
    brightness = (byte)(x * x * (765UL - 2UL * x) / 65025UL);
  } else if (!magnetDiagnostic && state == READY && positionKnown) {
    brightness = 255;
  }
  analogWrite(BUTTON_LED, brightness);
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

// Alleen bekende opdrachten met de verwachte waarde bereiken de dispatcher.
bool supportedCommand(char command, bool hasValue) {
  if (hasValue) return command == 'm' || command == 'd' || command == 't';
  return command == 'q' || command == 'p' || command == 'h' || command == 'e' ||
         command == 'r' || command == 's' || command == 'c' || command == 'k' ||
         command == '1' || command == '2' || command == '3' ||
         command == 'a' || command == 'z' || command == '+' || command == '-';
}
void executeCommand(char c, uint16_t value, bool hasValue, bool valid) {
    bool accepted = false;
    const __FlashStringHelper* rejectReason = F("invalid_state");
    if (c == 'q') { publishState(F("query")); accepted = true; }
    else if (c == 'p') { diagnosticResponse = "BEAMER|1|DIAGNOSTIC|event=return_test\n"; Serial.print(diagnosticResponse); accepted = true; }
    else if (c == 'z' && magnetDiagnostic) {
      stopMotor(); diagnosticJog = DiagnosticJog::Stopped; magnetDiagnostic = false;
      if (!isErrorState()) transition(UNINITIALIZED);
      accepted = true;
    }
    else if (c == 'a' && valid && !isMovingState() && !magnetDiagnostic) {
      magnetDiagnostic = true; testColor = 0; confirming = false; accepted = true;
    }
    else if (magnetDiagnostic && (c == '+' || c == '-') && valid &&
             state != ERROR_LIMIT_WIRING && diagnosticJog == DiagnosticJog::Stopped) {
      bool pressed = digitalRead(LIMIT_NC) == HIGH && digitalRead(LIMIT_NO) == LOW;
      if (c == '-' && pressed) rejectReason = F("limit_pressed");
      else {
        diagnosticJog = c == '+' ? DiagnosticJog::Extend : DiagnosticJog::Retract;
        diagnosticJogStarted = 0; positionKnown = false; accepted = true;
      }
    }
    else if (magnetDiagnostic && c == 's') {
      diagnosticJog = DiagnosticJog::Stopped; magnetDiagnostic = false; fail(ERROR_MANUAL_STOP); accepted = true;
    }
    else if (magnetDiagnostic) { rejectReason = F("diagnostic_active"); }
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
    else if (c == 'k' && valid && !isErrorState() && (state == UNINITIALIZED || state == READY || state == PAUSED || state == EXTENDED)) {
      if (state == READY) beginMagnetCalibration();
      else { calibrateAfterHome = true; beginHome(false, state == EXTENDED); }
      accepted = true;
    }
    else if (valid && !isErrorState() && (state == UNINITIALIZED || state == READY || state == PAUSED || state == EXTENDED)) {
      if (c == 'h') { beginHome(false, false); accepted = true; }
      if (c == 'e') {
        if (positionKnown && (state == READY || state == PAUSED)) transition(EXTENDING);
        else beginHome(true, false);
        accepted = true;
      }
      if (c == 'r') { beginHome(false, true); accepted = true; }
    }
    if (accepted && (c == 'h' || c == 'e' || c == 'r' || c == 'k')) nextManualDirection = ManualDirection::Automatic;
    if (accepted) { publishAck(c); confirming = true; confirmationStarted = millis(); }
    else publishNack(c, rejectReason);
}

// Stop bij de eerste waarneming van een druk, ook tijdens diagnostiek en opstarten.
void interruptMotionWithButton() {
  bool diagnosticMoving = diagnosticJog != DiagnosticJog::Stopped;
  if (!diagnosticMoving && (magnetDiagnostic || !isMovingState())) return;
  bool wasRetracting = diagnosticMoving ? diagnosticJog == DiagnosticJog::Retract :
                       state == HOMING || state == RETRACTING;
  stopMotor();
  diagnosticJog = DiagnosticJog::Stopped;
  magnetDiagnostic = false;
  calibrateAfterHome = false;
  // Alleen gewone bewegingen vanuit een bekende positie behouden de pulstelling.
  bool keepPosition = positionKnown && !diagnosticMoving && (state == EXTENDING || state == RETRACTING);
  positionKnown = keepPosition;
  manualButtonClickEligible = false;
  manualButtonInterrupted = true;
  if (!isErrorState()) {
    nextManualDirection = wasRetracting ? ManualDirection::Extend : ManualDirection::Retract;
    transition(keepPosition ? PAUSED : UNINITIALIZED);
  }
}

void factoryResetFromButton() {
  stopMotor();
  diagnosticJog = DiagnosticJog::Stopped;
  magnetDiagnostic = false;
  positionKnown = false;
  if (!preferences.clear()) {
    Serial.println(F("Fabrieksreset mislukt: opslag niet gewist"));
    fail(ERROR_CALIBRATION_STORAGE);
    return;
  }
  Serial.println(F("Fabrieksreset voltooid; opnieuw opstarten"));
  Serial.flush();
  ESP.restart();
}

// Korte druk bij loslaten; een lange druk mag nooit ook een beweging starten.
void pollManualButton(unsigned long now, bool limitValid) {
  bool reading = digitalRead(MANUAL_BUTTON);
  if (reading == LOW) interruptMotionWithButton();
  if (reading != manualButtonRaw) {
    manualButtonRaw = reading;
    manualButtonChanged = now;
  }
  if (reading != manualButtonStable && now - manualButtonChanged >= MANUAL_BUTTON_DEBOUNCE) {
    manualButtonStable = reading;
    if (reading == LOW) {
      if (manualButtonArmed) {
        manualButtonPressedAt = now;
        manualButtonLongHandled = false;
        manualButtonFactoryResetHandled = false;
        // De druk die een beweging onderbrak is geen nieuwe opdracht.
        manualButtonClickEligible = !manualButtonInterrupted && !homeAfterWifiSetup && !magnetDiagnostic && !isErrorState() &&
          limitValid && (state == UNINITIALIZED || state == READY || state == PAUSED || state == EXTENDED);
      }
    } else {
      if (manualButtonArmed && manualButtonClickEligible && !manualButtonLongHandled && !homeAfterWifiSetup &&
          !magnetDiagnostic && !isErrorState() && limitValid) {
        if (nextManualDirection == ManualDirection::Retract) executeCommand('r', 0, false, limitValid);
        else if (nextManualDirection == ManualDirection::Extend) executeCommand('e', 0, false, limitValid);
        else if (state == UNINITIALIZED || state == READY) executeCommand('e', 0, false, limitValid);
        else if (state == EXTENDED) executeCommand('r', 0, false, limitValid);
      }
      manualButtonInterrupted = false;
      manualButtonArmed = true;
    }
  }
  if (manualButtonStable == HIGH && reading == HIGH &&
      now - manualButtonChanged >= MANUAL_BUTTON_DEBOUNCE) {
    manualButtonArmed = true;
    manualButtonInterrupted = false;
  }
  if (manualButtonArmed && manualButtonStable == LOW) {
    unsigned long held = now - manualButtonPressedAt;
    if (held >= MANUAL_BUTTON_FACTORY_RESET_HOLD && !manualButtonFactoryResetHandled) {
      manualButtonFactoryResetHandled = true;
      manualButtonLongHandled = true;
      factoryResetFromButton();
    } else if (held >= MANUAL_BUTTON_RESET_HOLD && !manualButtonLongHandled) {
      manualButtonLongHandled = true;
      if (isErrorState() && !magnetDiagnostic) executeCommand('c', 0, false, limitValid);
    }
  }
}

// Tijdslimieten en de mechanische toestandsmachine.
void updateMotion(unsigned long now, bool valid, bool pressed) {
  if (magnetDiagnostic) {
    if (!valid || state == ERROR_LIMIT_WIRING || diagnosticJog == DiagnosticJog::Stopped ||
        (diagnosticJog == DiagnosticJog::Retract && pressed)) {
      stopMotor(); diagnosticJog = DiagnosticJog::Stopped; return;
    }
    if (diagnosticJogStarted == 0) diagnosticJogStarted = now ? now : 1;
    if (now - diagnosticJogStarted >= DIAGNOSTIC_JOG_MS) {
      stopMotor(); diagnosticJog = DiagnosticJog::Stopped; return;
    }
    drive(diagnosticJog == DiagnosticJog::Retract, SPEED_DIAGNOSTIC);
    return;
  }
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
    case READY: case PAUSED: case EXTENDED:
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
  pollHall(now);
  pollManualButton(now, valid);
  updateStatusLed(now);
  updateButtonLed(now);
  // Tijdens een diagnosebeweging mogen netwerkacties de eindschakelaarcontrole
  // en de tijdslimiet niet vertragen.
  if (diagnosticJog != DiagnosticJog::Stopped) {
    updateMotion(millis(), valid, pressed);
    return;
  }
  // Een HTTP-opdracht kan tijd kosten; controleer de limieten direct erna opnieuw.
  wl_status_t wifiStatus = WiFi.status();
  if (wifiStatus == WL_CONNECTED) finishWifiConnection(now);
  else if (wifiSetupState == WifiSetupState::Ready) {
    wifiSetupState = WifiSetupState::Connecting;
    wifiOutageStartedAt = now;
  }
  if (!setupApActive && !isMovingState() &&
      ((wifiSetupState == WifiSetupState::Unconfigured && now - lastSetupApAttempt >= WIFI_RETRY_INITIAL) ||
       (wifiSetupState == WifiSetupState::Connecting && now - wifiOutageStartedAt >= WIFI_SETUP_FALLBACK))) {
    startSetupAccessPoint();
  }
  if (setupApActive) setupDns.processNextRequest();
  if (wifiStatus == WL_CONNECTED) {
    static IPAddress printedAddress;
    if (WiFi.localIP() != printedAddress) {
      printedAddress = WiFi.localIP();
      Serial.print(F("Wifi-adres: http://")); Serial.println(printedAddress);
    }
  }
  if (setupApActive || wifiStatus == WL_CONNECTED) server.handleClient();
  if (wifiStatus != WL_CONNECTED && otaStarted) {
    ArduinoOTA.end();
    otaStarted = false;
  }
  // ArduinoOTA kan tijdens de overdracht blokkeren: alleen bedienen bij stilstand.
  if (wifiStatus == WL_CONNECTED && !isMovingState() && diagnosticJog == DiagnosticJog::Stopped) {
    startOtaIfAvailable();
    if (otaStarted) ArduinoOTA.handle();
  }
  retryWifiConnection(millis(), wifiStatus);
  if (setupApActive && authentication.isConfigured() && wifiSetupState == WifiSetupState::Ready &&
      millis() - setupSucceededAt >= WIFI_SETUP_AP_LIFETIME) {
    setupDns.stop();
    WiFi.softAPdisconnect(true);
    setupApActive = false;
    setupToken = "";
  }
  // Herlees de eindschakelaar na een mogelijk trage netwerkhandeling.
  nc = digitalRead(LIMIT_NC); no = digitalRead(LIMIT_NO);
  valid = nc != no;
  pressed = nc == HIGH && no == LOW;
  if (!valid) stopMotor();
  pollManualButton(millis(), valid);
  updateMotion(millis(), valid, pressed);
  if (millis() - lastStateHeartbeat >= STATE_HEARTBEAT) {
    lastStateHeartbeat = millis();
    publishState(F("heartbeat"));
  }
}
