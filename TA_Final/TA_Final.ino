#include <WiFi.h>
#include <esp_random.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <StreamString.h>
#include <BluetoothSerial.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <Wire.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <BH1750.h>
#include <driver/gpio.h>
#include <esp_system.h>
#include <esp_bt.h>
#include <atomic>
#include <time.h>

#if !defined(CONFIG_BT_ENABLED) || !defined(CONFIG_BLUEDROID_ENABLED)
#error Pilih ESP32 Dev Module dengan Bluetooth Classic aktif.
#endif

// Board: ESP32 Dev Module, Huge APP (3MB No OTA/1MB SPIFFS).
// Library: ArduinoJson 7.x, OneWire, DallasTemperature, BH1750 by claws.
// ECHO 5 V wajib diturunkan ke 3,3 V sebelum terhubung ke ESP32.

constexpr char SUPABASE_URL[] = "https://visvnsijjuqnlpzravjl.supabase.co";
constexpr char SUPABASE_PUBLISHABLE_KEY[] = "sb_publishable_jx1injfAq07xyvdfx7bg0w_gpWnIocR";

constexpr uint8_t SENSOR_COUNT = 2;
constexpr uint8_t SOIL_PINS[SENSOR_COUNT] = {35, 34};
constexpr uint8_t PIN_RELAY = 23;
constexpr uint8_t PIN_RED = 25;
constexpr uint8_t PIN_BLUE = 26;
constexpr uint8_t PIN_WHITE = 27;
constexpr uint8_t PIN_FAR_RED = 32;
constexpr uint8_t PIN_ONE_WIRE = 13;

constexpr uint8_t LAMP_TRIG[SENSOR_COUNT] = {18, 4};
constexpr uint8_t LAMP_ECHO[SENSOR_COUNT] = {19, 36};
constexpr uint8_t LIGHT_ADDR = 0x23;
constexpr uint32_t LIGHT_I2C_HZ = 25000;
constexpr uint8_t LIGHT_SDA[SENSOR_COUNT] = {14, 22}; // Pot A, Pot B
constexpr uint8_t LIGHT_SCL[SENSOR_COUNT] = {33, 21}; // Pot A, Pot B
TwoWire *const LIGHT_BUSES[SENSOR_COUNT] = {&Wire, &Wire1};
constexpr const char *LIGHT_BUS_NAMES[SENSOR_COUNT] = {"Wire", "Wire1"};
constexpr const char *DS_KEYS[SENSOR_COUNT] = {"dsRom1", "dsRom2"};
// Versi baru memakai acuan sementara, kalibrasi lama tetap tersimpan di NVS.
constexpr const char *SOIL_CAL_KEYS[SENSOR_COUNT] = {"soilCal1v2", "soilCal2v2"};
constexpr const char *SOIL_ON_KEYS[SENSOR_COUNT] = {"soilOn1", "soilOn2"};

constexpr uint8_t RELAY_OFF = LOW;
// Acuan sementara dari perkiraan pengguna, perlu verifikasi kering/basah fisik.
constexpr int SOIL_DRY_DEFAULT[SENSOR_COUNT] = {2950, 4090};
constexpr int SOIL_WET_DEFAULT[SENSOR_COUNT] = {2910, 4000};
constexpr float ULTRASONIC_MIN_CM = 2.0f;
constexpr float ULTRASONIC_MAX_CM = 400.0f;

// Penyesuaian nilai sebelum dikirim ke database (indeks 0 = Pot A / sensor 1, indeks 1 = Pot B / sensor 2).
constexpr float SENSOR_TO_SOIL_CM = 55.0f;                               // Jarak ultrasonik ke permukaan tanah
// Tinggi tanaman = SENSOR_TO_SOIL_CM dikurangi jarak ultrasonik ke ujung tanaman.
// Kolom tinggi_tanaman_1 dan tinggi_tanaman_2 (cm) harus ada di tabel smartpot_logs. Jika database menolaknya,
// firmware berhenti mengirim tinggi sampai restart supaya data lain tetap masuk. Ubah ke false untuk mematikan.
constexpr bool SEND_PLANT_HEIGHT = true;

constexpr unsigned long ENV_INTERVAL_MS = 2000;
constexpr unsigned long ULTRASONIC_INTERVAL_MS = 70;
constexpr unsigned long LED_INTERVAL_MS = 2500;
constexpr unsigned long LOG_INTERVAL_MS = 2000;
constexpr unsigned long SERIAL_UPLOAD_INTERVAL_MS = 10000;
constexpr size_t SERIAL_BATCH_MAX_BYTES = 4096;
constexpr size_t SERIAL_QUEUE_MAX_BYTES = 8192;
constexpr unsigned long SENSOR_DIAGNOSTIC_INTERVAL_MS = 15000;
constexpr unsigned long WIFI_RETRY_MS = 10000;
constexpr unsigned long WIFI_CONNECT_TIMEOUT_MS = 25000;
constexpr unsigned long WIFI_DISCONNECT_TIMEOUT_MS = 1000;
constexpr unsigned long BLUETOOTH_CONFIG_MS = 60000;
constexpr unsigned long TEMP_CONVERSION_MS = 750;
constexpr uint16_t HTTP_TIMEOUT_MS = 10000;
constexpr size_t COMMAND_LIMIT = 220;

struct LedProfile {
  const char *phase;
  int red;
  int blue;
  int white;
  int farRed;
  uint8_t startHour;
  uint8_t endHour;
};

BluetoothSerial SerialBT;
// All Supabase requests are sequential and use the same host.
WiFiClientSecure supabaseTls;
HTTPClient supabaseHttp;
Preferences preferences;
OneWire oneWire(PIN_ONE_WIRE);
DallasTemperature ds18b20(&oneWire);
BH1750 lightMeters[SENSOR_COUNT];
DeviceAddress dsRom[SENSOR_COUNT] = {};
bool dsBound[SENSOR_COUNT] = {};
bool dsDetected[SENSOR_COUNT] = {};
uint16_t dsDetectedCount = 0;
bool potBTemperatureSampled = false;
bool lightBusReady[SENSOR_COUNT] = {};
bool lightReady[SENSOR_COUNT] = {};
bool soilEnabled[SENSOR_COUNT] = {true, true};
bool ultrasonicEnabled = true;
int soilDry[SENSOR_COUNT] = {SOIL_DRY_DEFAULT[0], SOIL_DRY_DEFAULT[1]};
int soilWet[SENSOR_COUNT] = {SOIL_WET_DEFAULT[0], SOIL_WET_DEFAULT[1]};

String wifiSsid, wifiPassword;
String usbLine, bluetoothLine;
String plantingDate, activePhase = "manual";
bool usbOverflow = false, bluetoothOverflow = false;
bool localLedOverride = false;
enum class WifiState { Idle, Connecting, Connected, Disconnecting, RetryWait };
WifiState wifiState = WifiState::Idle;
std::atomic<int> wifiDisconnectReason{-1};
unsigned long wifiStateSince = 0;
bool wifiSwitchRequested = false;
bool bluetoothActive = false;
bool runtimeStarted = false;
bool temperaturePending = false;
bool hstMode = false;
int soilPercent[SENSOR_COUNT] = {-1, -1};
int soilAdc[SENSOR_COUNT] = {-1, -1};
int activeHst = -1;
float lampDistance[SENSOR_COUNT] = {NAN, NAN};    // Jarak ultrasonik valid tanpa koreksi offset
float lampDistanceRaw[SENSOR_COUNT] = {NAN, NAN}; // Jarak ultrasonik mentah, dipakai untuk tinggi tanaman
float plantHeight[SENSOR_COUNT] = {NAN, NAN};
bool plantHeightRejected = false; // true jika database menolak kolom tinggi_tanaman
float soilTemperature[SENSOR_COUNT] = {NAN, NAN};
float lightLux[SENSOR_COUNT] = {NAN, NAN};
int pwmRed = 0, pwmBlue = 0, pwmWhite = 0, pwmFarRed = 0;
uint8_t ultrasonicIndex = 0;
unsigned long potBEchoUs = 0;
bool potBDistanceSampled = false;
float lastPostedTemperatureB = NAN;
float lastPostedDistanceB = NAN;
int lastTelemetryHttpStatus = 0;
unsigned long lastEnvironment = 0, lastUltrasonic = 0, lastLed = 0;
unsigned long lastLog = 0, bluetoothStartedAt = 0;
unsigned long temperatureRequestedAt = 0;
unsigned long lastSerialUpload = 0, lastSensorDiagnostic = 0;
String remoteSerialLog;
size_t serialBatchBytes = 0;
unsigned long serialDroppedMessages = 0;
char serialBatchId[33] = {};

void captureRemoteLog(const String &message) {
  const size_t length = remoteSerialLog.length() + message.length() + 1;
  if (serialDroppedMessages || length > SERIAL_QUEUE_MAX_BYTES || !remoteSerialLog.reserve(length)) {
    ++serialDroppedMessages;
    return;
  }
  remoteSerialLog += message;
  remoteSerialLog += '\n';
}

void report(const String &message) {
  Serial.println(message);
  if (bluetoothActive) SerialBT.println(message);
  captureRemoteLog(message);
}

void startBluetoothConfig() {
  bluetoothActive = SerialBT.begin("ESP32_PlantGrowth");
  bluetoothStartedAt = millis();
  report(bluetoothActive ? "[BT] Jendela konfigurasi aktif 60 detik." : "[BT] Gagal memulai konfigurasi.");
}

// ESP32 memanggil abort() bila hemat daya (modem sleep) Wi-Fi dimatikan saat Bluetooth aktif.
// Karena itu setSleep(false) hanya boleh dipanggil ketika Bluetooth tidak aktif.
void applyWifiSleepPolicy() {
  if (bluetoothActive || WiFi.getMode() == WIFI_OFF) return;
  if (!WiFi.setSleep(false)) report("[WIFI] Gagal menonaktifkan hemat daya Wi-Fi.");
}

void stopBluetooth() {
  if (!bluetoothActive) return;
  report("[BT] Bluetooth dimatikan agar RAM cukup untuk HTTPS.");
  SerialBT.flush();
  SerialBT.end();
  esp_bt_controller_mem_release(ESP_BT_MODE_BTDM); // Pengganti SerialBT.memrelease(), tersedia di semua versi core.
  bluetoothActive = false;
  applyWifiSleepPolicy();
  report("[BT] RAM dilepas. Bluetooth aktif lagi setelah restart.");
}

bool saveWifi(const String &ssid, const String &password) {
  if (!preferences.begin("smartpot", false)) return false;
  preferences.putString("pass", password.c_str());
  const bool passwordStored = preferences.isKey("pass") && preferences.getString("pass", "") == password;
  const bool saved = passwordStored && preferences.putString("ssid", ssid.c_str()) == ssid.length();
  preferences.end();
  return saved;
}

bool validDsRom(const uint8_t *rom) {
  return rom[0] == 0x28 && OneWire::crc8(rom, 7) == rom[7];
}

void loadConfig() {
  if (!preferences.begin("smartpot", true)) return;
  wifiSsid = preferences.getString("ssid", "");
  wifiPassword = preferences.getString("pass", "");
  for (uint8_t i = 0; i < SENSOR_COUNT; ++i) {
    if (preferences.getBytesLength(DS_KEYS[i]) == sizeof(DeviceAddress)) {
      dsBound[i] = preferences.getBytes(DS_KEYS[i], dsRom[i], sizeof(DeviceAddress)) == sizeof(DeviceAddress)
        && validDsRom(dsRom[i]);
    }
    const uint32_t calibration = preferences.getUInt(SOIL_CAL_KEYS[i], 0);
    const int dry = calibration >> 16;
    const int wet = calibration & 0xFFFF;
    if (wet > 0 && dry > wet && dry < 4095) { soilDry[i] = dry; soilWet[i] = wet; }
    soilEnabled[i] = preferences.getBool(SOIL_ON_KEYS[i], true);
  }
  if (dsBound[0] && dsBound[1] && memcmp(dsRom[0], dsRom[1], sizeof(DeviceAddress)) == 0) dsBound[1] = false;
  preferences.end();
}

void applyPwm(int red, int blue, int white, int farRed) {
  pwmRed = constrain(red, 0, 255);
  pwmBlue = constrain(blue, 0, 255);
  pwmWhite = constrain(white, 0, 255);
  pwmFarRed = constrain(farRed, 0, 255);
  analogWrite(PIN_RED, pwmRed);
  analogWrite(PIN_BLUE, pwmBlue);
  analogWrite(PIN_WHITE, pwmWhite);
  analogWrite(PIN_FAR_RED, pwmFarRed);
}

void applyPercent(int red, int blue, int white, int farRed) {
  applyPwm(map(red, 0, 100, 0, 255), map(blue, 0, 100, 0, 255),
           map(white, 0, 100, 0, 255), map(farRed, 0, 100, 0, 255));
}

void disconnectWifi() {
  wifiState = WifiState::Disconnecting;
  wifiStateSince = millis();
  WiFi.disconnect(); // Async. maintainWifi() confirms the old STA is stopped.
}

void beginWifi() {
  if (wifiSsid.isEmpty()) return;
  if (!WiFi.mode(WIFI_STA)) {
    report("[WIFI] Gagal mengaktifkan STA.");
    disconnectWifi();
    return;
  }
  WiFi.setAutoReconnect(false);
  if (runtimeStarted) applyWifiSleepPolicy(); // Sebelum runtime dimulai, Bluetooth belum berjalan: biarkan modem sleep.
  wifiState = WifiState::Connecting;
  wifiStateSince = millis();
  report("[WIFI] Menghubungkan ke " + wifiSsid + "; timeout 25 detik.");
  if (WiFi.begin(wifiSsid.c_str(), wifiPassword.c_str()) == WL_CONNECT_FAILED) {
    report("[WIFI] Gagal memulai koneksi.");
    disconnectWifi();
  }
}

void maintainWifi(unsigned long now) {
  const int reason = wifiDisconnectReason.exchange(-1);
  if (reason >= 0) report("[WIFI] Disconnect reason=" + String(reason));

  switch (wifiState) {
    case WifiState::Idle:
    case WifiState::RetryWait:
      if (wifiState == WifiState::Idle || wifiSwitchRequested || now - wifiStateSince >= WIFI_RETRY_MS) {
        wifiSwitchRequested = false;
        beginWifi();
      }
      break;

    case WifiState::Connecting:
    case WifiState::Connected:
      if (wifiSwitchRequested) {
        report("[WIFI] Memutus jaringan lama sebelum menyambung ulang.");
        disconnectWifi();
      } else if (wifiState == WifiState::Connecting && WiFi.status() == WL_CONNECTED) {
        wifiState = WifiState::Connected;
        configTzTime("WIB-7", "pool.ntp.org");
        report("[WIFI] Terhubung. IP: " + WiFi.localIP().toString());
      } else if (wifiState == WifiState::Connecting && now - wifiStateSince >= WIFI_CONNECT_TIMEOUT_MS) {
        report("[WIFI] Timeout koneksi.");
        disconnectWifi();
      } else if (wifiState == WifiState::Connected && WiFi.status() != WL_CONNECTED) {
        report("[WIFI] Terputus; akan mencoba ulang.");
        disconnectWifi();
      }
      break;

    case WifiState::Disconnecting:
      if (reason != WIFI_REASON_ASSOC_LEAVE && now - wifiStateSince < WIFI_DISCONNECT_TIMEOUT_MS) break;
      // Stop STA even if the disconnect event never arrives (for example, during association).
      supabaseTls.stop();
      if (!WiFi.mode(WIFI_OFF)) {
        wifiStateSince = millis();
        report("[WIFI] STA belum berhenti; koneksi baru ditunda.");
        break;
      }
      wifiState = wifiSwitchRequested ? WifiState::Idle : WifiState::RetryWait;
      wifiStateSince = millis();
      break;
  }
}

unsigned long readUltrasonicPulse(uint8_t trigPin, uint8_t echoPin) {
  digitalWrite(trigPin, LOW);
  delayMicroseconds(2);
  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);
  return pulseIn(echoPin, HIGH, 30000);
}

float echoDistanceCm(unsigned long duration) {
  return duration * 0.0343f / 2.0f;
}

void serviceUltrasonic(unsigned long now) {
  if (!ultrasonicEnabled || now - lastUltrasonic < ULTRASONIC_INTERVAL_MS) return;
  lastUltrasonic = now;
  const unsigned long duration = readUltrasonicPulse(LAMP_TRIG[ultrasonicIndex], LAMP_ECHO[ultrasonicIndex]);
  const float distance = echoDistanceCm(duration);
  const bool distanceValid = distance >= ULTRASONIC_MIN_CM && distance <= ULTRASONIC_MAX_CM;
  lampDistanceRaw[ultrasonicIndex] = distanceValid ? distance : NAN;
  lampDistance[ultrasonicIndex] = distanceValid
    ? distance : NAN;
  plantHeight[ultrasonicIndex] = distanceValid
    ? fmaxf(0.0f, SENSOR_TO_SOIL_CM - distance) : NAN;
  if (ultrasonicIndex == 1) {
    potBEchoUs = duration;
    potBDistanceSampled = true;
  }
  ultrasonicIndex = (ultrasonicIndex + 1) % SENSOR_COUNT;
}

uint8_t probeLight(TwoWire &bus) {
  bus.beginTransmission(LIGHT_ADDR);
  return bus.endTransmission();
}

void setupLightSensors() {
  for (uint8_t i = 0; i < SENSOR_COUNT; ++i) {
    TwoWire &bus = *LIGHT_BUSES[i];
    lightBusReady[i] = bus.begin(LIGHT_SDA[i], LIGHT_SCL[i], LIGHT_I2C_HZ);
    String label = "[BH1750] Sensor " + String(i + 1) + " " + LIGHT_BUS_NAMES[i] +
                   " SDA GPIO " + String(LIGHT_SDA[i]) + " SCL GPIO " + String(LIGHT_SCL[i]);
    if (!lightBusReady[i]) {
      report(label + " | I2C gagal mulai | probe 0x23 dan begin() dilewati");
      continue;
    }
    const uint8_t probe = probeLight(bus);
    lightReady[i] = lightMeters[i].begin(BH1750::CONTINUOUS_HIGH_RES_MODE, LIGHT_ADDR, &bus);
    report(label + " | probe 0x23 -> " + String(probe) +
           " | begin() " + (lightReady[i] ? "OK" : "GAGAL"));
  }
}

void sampleEnvironment() {
  for (uint8_t i = 0; i < SENSOR_COUNT; ++i) {
    if (soilEnabled[i]) {
      long total = 0;
      for (int sample = 0; sample < 10; ++sample) total += analogRead(SOIL_PINS[i]);
      soilAdc[i] = total / 10;
      soilPercent[i] = soilAdc[i] > 0 && soilAdc[i] < 4095
        ? map(constrain(soilAdc[i], soilWet[i], soilDry[i]), soilDry[i], soilWet[i], 0, 100) : -1;
    }
    if (!lightBusReady[i]) continue;
    if (!lightReady[i]) {
      TwoWire &bus = *LIGHT_BUSES[i];
      if (probeLight(bus) == 0) {
        lightReady[i] = lightMeters[i].begin(BH1750::CONTINUOUS_HIGH_RES_MODE, LIGHT_ADDR, &bus);
      }
      continue; // Read the first conversion on the next sample.
    }
    const float lux = lightMeters[i].readLightLevel();
    lightReady[i] = isfinite(lux) && lux >= 0.0f;
    lightLux[i] = lightReady[i] ? lux : NAN;
  }
}

void scanTemperatureProbes() {
  bool detected[SENSOR_COUNT] = {};
  DeviceAddress rom;
  dsDetectedCount = 0;
  oneWire.reset_search();
  while (oneWire.search(rom)) {
    if (!validDsRom(rom)) continue;
    ++dsDetectedCount;
    for (uint8_t i = 0; i < SENSOR_COUNT; ++i) {
      if (dsBound[i] && memcmp(rom, dsRom[i], sizeof(rom)) == 0) detected[i] = true;
    }
  }
  oneWire.reset_search();
  if (detected[1] != dsDetected[1]) potBTemperatureSampled = false;
  for (uint8_t i = 0; i < SENSOR_COUNT; ++i) dsDetected[i] = detected[i];
}

void startTemperatureConversion() {
  scanTemperatureProbes();
  temperatureRequestedAt = millis();
  if (!dsBound[0] && !dsBound[1]) {
    temperaturePending = false;
    return;
  }
  ds18b20.requestTemperatures();
  temperatureRequestedAt = millis();
  temperaturePending = true;
}

void serviceTemperature(unsigned long now) {
  if (temperaturePending) {
    if (now - temperatureRequestedAt < TEMP_CONVERSION_MS) return;
    for (uint8_t i = 0; i < SENSOR_COUNT; ++i) {
      float value = dsBound[i] ? ds18b20.getTempC(dsRom[i]) : NAN;
      soilTemperature[i] = value >= -55.0f && value <= 125.0f && value != 85.0f ? value : NAN;
    }
    potBTemperatureSampled = dsBound[1];
    temperaturePending = false;
  }
  if (now - temperatureRequestedAt >= ENV_INTERVAL_MS) startTemperatureConversion();
}

bool cloudReady() {
  return wifiState == WifiState::Connected && WiFi.status() == WL_CONNECTED && !bluetoothActive;
}

void addCommonHeaders(HTTPClient &http) {
  http.addHeader("apikey", SUPABASE_PUBLISHABLE_KEY);
  http.addHeader("Content-Type", "application/json");
}

void reportHttpError(const String &source, int status, WiFiClientSecure &client) {
  char tlsMessage[128] = {0};
  int tlsCode = client.lastError(tlsMessage, sizeof(tlsMessage));
  report("[" + source + "] HTTP " + String(status) + " (" +
         HTTPClient::errorToString(status) + ")");
  report("[TLS] " + String(tlsCode) + ": " + String(tlsMessage) +
         " | heap: " + String(ESP.getFreeHeap()) +
         " | blok: " + String(ESP.getMaxAllocHeap()));
}

bool readPercent(JsonVariantConst value, int &out) {
  if (!value.is<int>()) return false;
  int number = value.as<int>();
  if (number < 0 || number > 100) return false;
  out = number;
  return true;
}

bool calculateHst(const String &date, int &hst) {
  int year, month, day;
  if (sscanf(date.c_str(), "%d-%d-%d", &year, &month, &day) != 3) return false;
  struct tm nowInfo;
  if (!getLocalTime(&nowInfo, 20)) return false;
  struct tm planted = {};
  planted.tm_year = year - 1900;
  planted.tm_mon = month - 1;
  planted.tm_mday = day;
  planted.tm_hour = 12;
  planted.tm_isdst = -1;
  struct tm today = nowInfo;
  today.tm_hour = 12;
  today.tm_min = today.tm_sec = 0;
  today.tm_isdst = -1;
  time_t plantedTime = mktime(&planted);
  time_t todayTime = mktime(&today);
  if (plantedTime < 0 || todayTime < plantedTime) return false;
  hst = static_cast<int>(difftime(todayTime, plantedTime) / 86400.0) + 1;
  return hst >= 1;
}

LedProfile profileForHst(int hst) {
  if (hst <= 7) return {"bibit", 45, 45, 60, 0, 6, 18};
  if (hst <= 28) return {"vegetatif", 50, 30, 80, 0, 6, 20};
  if (hst <= 35) return {"transisi", 50, 30, 80, 25, 6, 20};
  return {"panen", 50, 30, 80, 0, 6, 18};
}

bool applyHstLighting() {
  if (!calculateHst(plantingDate, activeHst)) return false;
  LedProfile profile = profileForHst(activeHst);
  activePhase = profile.phase;
  struct tm timeInfo;
  if (!getLocalTime(&timeInfo, 20)) return false;
  bool lightsOn = timeInfo.tm_hour >= profile.startHour && timeInfo.tm_hour < profile.endHour;
  if (lightsOn) applyPercent(profile.red, profile.blue, profile.white, profile.farRed);
  else applyPwm(0, 0, 0, 0);
  return true;
}

void pollLed() {
  if (!cloudReady() || localLedOverride) return;
  auto &client = supabaseTls;
  auto &http = supabaseHttp;
  client.setHandshakeTimeout(15);
  String url = String(SUPABASE_URL) +
    "/rest/v1/led_settings?select=red,blue,white,far_red,mode,planting_date,updated_at&order=updated_at.desc&limit=1";
  if (!http.begin(client, url)) {
    report("[LED] HTTPS GET gagal dimulai.");
    return;
  }
  http.setConnectTimeout(HTTP_TIMEOUT_MS);
  http.setTimeout(HTTP_TIMEOUT_MS);
  addCommonHeaders(http);
  int status = http.GET();
  if (status != HTTP_CODE_OK) {
    reportHttpError("LED", status, client);
    client.stop();
    http.end();
    return;
  }
  StreamString payload;
  const int received = http.writeToStream(&payload); // Removes HTTP chunk framing.
  if (received <= 0) client.stop();
  http.end();
  if (received <= 0) {
    report("[LED] Body respons gagal dibaca: " + String(received));
    return;
  }
  JsonDocument json;
  DeserializationError error = deserializeJson(json, payload.c_str(), payload.length());
  if (error || !json.is<JsonArray>() || json.as<JsonArray>().size() == 0) {
    report("[LED] Respons kosong atau JSON tidak valid; PWM terakhir dipertahankan.");
    return;
  }

  JsonObjectConst row = json[0].as<JsonObjectConst>();
  String mode = String(row["mode"] | "manual");
  mode.toLowerCase();
  hstMode = mode == "hst";
  if (hstMode) {
    plantingDate = String(row["planting_date"] | "");
    if (!applyHstLighting()) {
      activeHst = -1;
      activePhase = "tanggal/NTP belum valid";
      report("[LED] Mode HST menunggu tanggal tanam dan sinkronisasi waktu.");
    }
    return;
  }

  int red, blue, white, farRed;
  if (!readPercent(row["red"], red) || !readPercent(row["blue"], blue) ||
      !readPercent(row["white"], white) || !readPercent(row["far_red"], farRed)) {
    report("[LED] Nilai kanal di luar 0-100; PWM terakhir dipertahankan.");
    return;
  }
  activeHst = -1;
  activePhase = "manual website";
  int oldRed = pwmRed, oldBlue = pwmBlue, oldWhite = pwmWhite, oldFarRed = pwmFarRed;
  applyPercent(red, blue, white, farRed);
  if (oldRed != pwmRed || oldBlue != pwmBlue || oldWhite != pwmWhite || oldFarRed != pwmFarRed) {
    report("[LED] PWM R:" + String(pwmRed) + " B:" + String(pwmBlue) +
           " W:" + String(pwmWhite) + " FR:" + String(pwmFarRed));
  }
}

void setNullable(JsonDocument &json, const char *key, float value) {
  if (isfinite(value)) json[key] = value;
  else json[key] = nullptr;
}

void postTelemetry() {
  if (!cloudReady()) return;
  JsonDocument json;
  if (soilPercent[0] >= 0) json["kelembapan_tanah"] = soilPercent[0];
  else json["kelembapan_tanah"] = nullptr;
  if (soilPercent[1] >= 0) json["kelembapan_tanah_2"] = soilPercent[1];
  else json["kelembapan_tanah_2"] = nullptr;
  json["jarak_air"] = nullptr;
  json["status_pompa"] = false;
  json["status_lampu"] = pwmRed > 0 || pwmBlue > 0 || pwmWhite > 0 || pwmFarRed > 0;
  json["pwm_red"] = pwmRed;
  json["pwm_blue"] = pwmBlue;
  json["pwm_white"] = pwmWhite;
  json["pwm_farred"] = pwmFarRed;
  setNullable(json, "suhu_tanah", soilTemperature[0]);
  setNullable(json, "suhu_tanah_2", soilTemperature[1]);
  setNullable(json, "intensitas_cahaya", lightLux[0]);
  setNullable(json, "intensitas_cahaya_2", lightLux[1]);
  setNullable(json, "jarak_lampu_1", lampDistance[0]);
  setNullable(json, "jarak_lampu_2", lampDistance[1]);
  const bool sendHeight = SEND_PLANT_HEIGHT && !plantHeightRejected;
  if (sendHeight) {
    setNullable(json, "tinggi_tanaman_1", plantHeight[0]);
    setNullable(json, "tinggi_tanaman_2", plantHeight[1]);
  }
  if (activeHst > 0) json["hst"] = activeHst;
  else json["hst"] = nullptr;
  json["fase_tanaman"] = activePhase;
  json["mode_led"] = localLedOverride ? "lokal" : (hstMode ? "hst" : "manual");
  String body;
  serializeJson(json, body);

  auto &client = supabaseTls;
  auto &http = supabaseHttp;
  client.setHandshakeTimeout(15);
  if (!http.begin(client, String(SUPABASE_URL) + "/rest/v1/smartpot_logs")) {
    report("[CLOUD] HTTPS POST gagal dimulai.");
    return;
  }
  http.setConnectTimeout(HTTP_TIMEOUT_MS);
  http.setTimeout(HTTP_TIMEOUT_MS);
  addCommonHeaders(http);
  http.addHeader("Prefer", "return=minimal");
  lastPostedTemperatureB = soilTemperature[1];
  lastPostedDistanceB = lampDistance[1];
  const int status = http.POST(body);
  lastTelemetryHttpStatus = status;
  if (status == HTTP_CODE_CREATED) report("[CLOUD] Log tersimpan (HTTP 201)");
  else {
    // Tabel tanpa kolom tinggi_tanaman menolak seluruh baris. Hentikan pengiriman tinggi agar data lain tetap masuk.
    if (sendHeight && status == HTTP_CODE_BAD_REQUEST && http.getString().indexOf("tinggi_tanaman") >= 0) {
      plantHeightRejected = true;
      report("[CLOUD] Kolom tinggi_tanaman_1/_2 tidak ada di smartpot_logs; tinggi tidak dikirim sampai restart.");
    }
    reportHttpError("CLOUD", status, client);
  }
  if (status != HTTP_CODE_CREATED || http.getSize() != 0) client.stop();
  http.end();
}

void uploadRemoteSerial() {
  if (!cloudReady() || remoteSerialLog.isEmpty()) return;
  if (!serialBatchBytes) {
    serialBatchBytes = min(static_cast<size_t>(remoteSerialLog.length()), SERIAL_BATCH_MAX_BYTES);
    if (serialBatchBytes < remoteSerialLog.length()) {
      const int newline = remoteSerialLog.lastIndexOf('\n', serialBatchBytes - 1);
      if (newline >= 0) serialBatchBytes = newline + 1;
    }
    uint32_t randomWords[4];
    esp_fill_random(randomWords, sizeof(randomWords));
    snprintf(serialBatchId, sizeof(serialBatchId), "%08lx%08lx%08lx%08lx",
             static_cast<unsigned long>(randomWords[0]), static_cast<unsigned long>(randomWords[1]),
             static_cast<unsigned long>(randomWords[2]), static_cast<unsigned long>(randomWords[3]));
  }

  auto &client = supabaseTls;
  auto &http = supabaseHttp;
  client.setHandshakeTimeout(3);
  if (!http.begin(client, String(SUPABASE_URL) + "/rest/v1/rpc/smartpot_append_serial_log")) return;
  http.setConnectTimeout(2000);
  http.setTimeout(2000);
  addCommonHeaders(http);
  http.addHeader("Prefer", "return=minimal");
  JsonDocument json;
  json["batch_id"] = serialBatchId;
  json["log_text"] = remoteSerialLog.substring(0, serialBatchBytes);
  String body;
  serializeJson(json, body);
  const int status = http.POST(body);
  if (status != HTTP_CODE_NO_CONTENT) client.stop();
  http.end();
  if (status < 200 || status >= 300) {
    report("[LOG WEB] Kirim gagal (HTTP " + String(status) + "); antrean akan dicoba lagi.");
    return;
  }
  remoteSerialLog.remove(0, serialBatchBytes);
  serialBatchBytes = 0;
  if (serialDroppedMessages) {
    const unsigned long dropped = serialDroppedMessages;
    serialDroppedMessages = 0;
    report("[LOG WEB] " + String(dropped) + " pesan terlewat saat antrean RAM penuh.");
  }
}

String sensorText(float value, const char *unit) {
  return isfinite(value) ? String(value, 1) + " " + unit : "Belum ada data";
}

String romText(const uint8_t *rom) {
  char text[17];
  for (uint8_t i = 0; i < 8; ++i) snprintf(text + i * 2, 3, "%02X", static_cast<unsigned>(rom[i]));
  return String(text);
}

String diagnosticValue(float value) {
  return isfinite(value) ? String(value, 4) : "null";
}

void reportSensorSample() {
  for (uint8_t i = 0; i < SENSOR_COUNT; ++i) {
    report("[SENSOR] " + String(millis() / 1000) + " s | Pot " + (i == 0 ? "A" : "B") +
           " | soil_adc=" + (soilAdc[i] < 0 ? String("null") : String(soilAdc[i])) +
           " | soil_pct=" + (soilPercent[i] < 0 ? String("null") : String(soilPercent[i])) +
           " | suhu_c=" + diagnosticValue(soilTemperature[i]) +
           " | lux=" + diagnosticValue(lightLux[i]) +
           " | jarak_lampu_cm=" + diagnosticValue(lampDistance[i]));
  }
}

void reportSensorDiagnostics(bool boot) {
  String message = boot ? "[DIAG BOOT]" : "[DIAG]";
  message += " Uptime " + String(millis() / 1000) + " s";
  message += "\nDS18B20 GPIO 13 | ROM terdeteksi: " + String(dsDetectedCount);
  message += " | A: " + (dsBound[0] ? romText(dsRom[0]) : String("kosong"));
  message += " | B: " + (dsBound[1] ? romText(dsRom[1]) : String("kosong"));
  message += "\nSuhu Pot B: ";
  if (!dsBound[1]) message += "slot belum dipetakan";
  else if (!dsDetected[1]) message += "ROM terpetakan, sensor tidak terdeteksi";
  else if (!potBTemperatureSampled) message += "konversi belum selesai";
  else if (!isfinite(soilTemperature[1])) message += "bacaan gagal";
  else message += diagnosticValue(soilTemperature[1]) + " C (valid)";

  message += "\nUltrasonik B TRIG 4 / ECHO 36: ";
  if (!ultrasonicEnabled) message += "nonaktif";
  else if (!potBDistanceSampled) message += "aktif | menunggu pengukuran";
  else if (!potBEchoUs) message += "aktif | ECHO timeout / tidak ada pulsa";
  else {
    message += "aktif | pulsa " + String(potBEchoUs) + " us | " +
               String(echoDistanceCm(potBEchoUs), 2) + " cm";
    message += isfinite(lampDistance[1]) ? " (valid)" : " (jarak di luar batas)";
  }

  message += "\nPOST terakhir: ";
  if (lastTelemetryHttpStatus == 0) message += "belum ada percobaan";
  else {
    message += "HTTP " + String(lastTelemetryHttpStatus);
    message += " | suhu_tanah_2=" + diagnosticValue(lastPostedTemperatureB);
    message += " | jarak_lampu_2=" + diagnosticValue(lastPostedDistanceB);
  }
  report(message);
}

bool saveDsRom(uint8_t slot, const uint8_t *rom) {
  if (!preferences.begin("smartpot", false)) return false;
  const bool saved = preferences.putBytes(DS_KEYS[slot], rom, sizeof(DeviceAddress)) == sizeof(DeviceAddress);
  preferences.end();
  return saved;
}

void autoBindDsProbes() {
  for (uint8_t slot = 0; slot < SENSOR_COUNT; ++slot) {
    if (dsBound[slot]) continue;
    const uint8_t other = 1 - slot;
    DeviceAddress rom, candidate;
    bool found = false;
    oneWire.reset_search();
    while (oneWire.search(rom)) {
      if (!validDsRom(rom) || (dsBound[other] && memcmp(rom, dsRom[other], sizeof(rom)) == 0)) continue;
      if (!found || memcmp(rom, candidate, sizeof(rom)) < 0) {
        memcpy(candidate, rom, sizeof(candidate));
        found = true;
      }
    }
    oneWire.reset_search();
    if (!found) continue;

    const bool saved = saveDsRom(slot, candidate);
    memcpy(dsRom[slot], candidate, sizeof(candidate));
    dsBound[slot] = true;
    report("[DS18B20] Slot " + String(slot + 1) + " = " + romText(candidate) +
           (saved ? " | otomatis, tersimpan" : " | otomatis, gagal simpan ke NVS"));
  }
}

void listDsProbes() {
  DeviceAddress rom;
  bool found = false;
  oneWire.reset_search();
  while (oneWire.search(rom)) {
    if (!validDsRom(rom)) continue;
    found = true;
    report("DS18B20 ROM: " + romText(rom));
  }
  oneWire.reset_search();
  if (!found) report("Tidak ada DS18B20 yang terdeteksi.");
}

void bindDsProbe(const String &command) {
  int slot;
  char hex[17], extra;
  if (sscanf(command.c_str(), "DS BIND %d %16[0-9A-F] %c", &slot, hex, &extra) != 2 ||
      slot < 1 || slot > SENSOR_COUNT || strlen(hex) != 16) {
    report("[ERR] Gunakan DS BIND <1|2> <ROM 16 digit hex>.");
    return;
  }
  DeviceAddress rom;
  for (uint8_t i = 0; i < 8; ++i) {
    char pair[3] = {hex[i * 2], hex[i * 2 + 1], '\0'};
    rom[i] = strtoul(pair, nullptr, 16);
  }
  const uint8_t index = slot - 1, other = 1 - index;
  if (!validDsRom(rom) || (dsBound[other] && memcmp(rom, dsRom[other], sizeof(rom)) == 0)) {
    report("[ERR] ROM tidak valid atau sudah terikat ke slot lain.");
    return;
  }
  if (!saveDsRom(index, rom)) { report("[ERR] ROM gagal disimpan."); return; }
  memcpy(dsRom[index], rom, sizeof(rom));
  dsBound[index] = true;
  soilTemperature[index] = NAN;
  if (index == 1) potBTemperatureSampled = false;
  startTemperatureConversion();
  report("[OK] DS18B20 " + String(slot) + " = " + romText(rom));
}

void configureSoil(const String &command) {
  int slot, dry, wet;
  char extra, mode[4];
  const bool calibrate = command.startsWith("SOIL CAL ");
  if (calibrate) {
    if (sscanf(command.c_str(), "SOIL CAL %d %d %d %c", &slot, &dry, &wet, &extra) != 3 ||
        slot < 1 || slot > SENSOR_COUNT || wet <= 0 || dry <= wet || dry >= 4095) {
      report("[ERR] SOIL CAL <1|2> <kering> <basah>; 0 < basah < kering < 4095.");
      return;
    }
  } else if (sscanf(command.c_str(), "SOIL %d %3s %c", &slot, mode, &extra) != 2 ||
             slot < 1 || slot > SENSOR_COUNT || (strcmp(mode, "ON") && strcmp(mode, "OFF"))) {
    report("[ERR] Gunakan SOIL <1|2> ON atau OFF.");
    return;
  }
  if (!preferences.begin("smartpot", false)) { report("[ERR] NVS tidak dapat dibuka."); return; }
  const int i = slot - 1;
  const bool on = !calibrate && strcmp(mode, "ON") == 0;
  const size_t saved = calibrate
    ? preferences.putUInt(SOIL_CAL_KEYS[i], (static_cast<uint32_t>(dry) << 16) | wet)
    : preferences.putBool(SOIL_ON_KEYS[i], on);
  preferences.end();
  if (!saved) { report("[ERR] Konfigurasi soil gagal disimpan."); return; }
  if (calibrate) { soilDry[i] = dry; soilWet[i] = wet; }
  else soilEnabled[i] = on;
  soilAdc[i] = soilPercent[i] = -1;
  report("[OK] Konfigurasi soil " + String(slot) + " tersimpan.");
}

void printStatus() {
  struct tm timeInfo;
  bool clockReady = getLocalTime(&timeInfo, 10);
  report("--- STATUS SMART POT ---");
  report("Wi-Fi: " + String(WiFi.status() == WL_CONNECTED
    ? "terhubung " + WiFi.localIP().toString() : "terputus"));
  report("Supabase: " + String(cloudReady() ? "siap" : "belum siap") +
         " | NTP: " + String(clockReady ? "sinkron" : "belum sinkron"));
  for (uint8_t i = 0; i < SENSOR_COUNT; ++i) {
    const String slot(i + 1);
    report("Pot " + String(i == 0 ? "A (tanpa far-red)" : "B (dengan far-red)"));
    report("Tanah " + slot + ": " + (soilPercent[i] >= 0 ? String(soilPercent[i]) + "%" : "Belum ada data") +
           " | ADC " + (soilAdc[i] >= 0 ? String(soilAdc[i]) : "-") +
           " | kering/basah " + String(soilDry[i]) + "/" + String(soilWet[i]));
    report("Suhu " + slot + ": " + sensorText(soilTemperature[i], "C") +
           " | ROM " + (dsBound[i] ? romText(dsRom[i]) : "belum dipetakan"));
    report("Lux " + slot + ": " + sensorText(lightLux[i], "lux"));
    report("Jarak lampu " + slot + ": " + sensorText(lampDistance[i], "cm") +
           " | mentah " + sensorText(lampDistanceRaw[i], "cm"));
    report("Tinggi tanaman " + slot + ": " + sensorText(plantHeight[i], "cm"));
  }
  report(ultrasonicEnabled ? "Ultrasonik: ON" : "Ultrasonik: OFF sampai diaktifkan atau restart.");
  report("Pompa: OFF (terkunci; prasyarat penyiraman belum ditentukan).");
  report("LED: " + String(localLedOverride ? "LOKAL" : (hstMode ? "HST" : "WEBSITE")) +
         " | fase: " + activePhase + " | HST: " + String(activeHst));
  report("PWM R:" + String(pwmRed) + " B:" + String(pwmBlue) +
         " W:" + String(pwmWhite) + " FR:" + String(pwmFarRed));
}

void printHelp() {
  report("WIFI <SSID>|<PASSWORD>  - timpa Wi-Fi tersimpan");
  report("DS LIST / DS BIND <1|2> <ROM 16 digit> / DS CLEAR <1|2>");
  report("SOIL CAL <1|2> <kering> <basah> / SOIL <1|2> ON|OFF");
  report("ULTRA ON|OFF  - kontrol sementara; aktif setiap boot");
  report("BT OFF  - mulai HTTPS sekarang; BT aktif lagi setelah restart");
  report("LED <R> <B> <W> <FR>  - tes PWM lokal 0-255");
  report("LED AUTO  - kembali mengikuti mode website/HST Supabase");
  report("PUMP OFF  - pompa terkunci OFF pada konfigurasi ini");
  report("STATUS / HELP");
}

void processCommand(String command) {
  String upper = command;
  upper.trim();
  if (upper.isEmpty()) return;
  upper.toUpperCase();
  if (upper.startsWith("WIFI ")) {
    const int separator = command.indexOf('|');
    if (separator < 0) { report("[ERR] Gunakan WIFI <SSID>|<PASSWORD>"); return; }
    String ssid = command.substring(0, separator);
    ssid.trim();
    ssid.remove(0, 5);
    ssid.trim();
    const String password = command.substring(separator + 1);
    if (ssid.isEmpty() || ssid.length() > 32 || password.length() > 64) {
      report("[ERR] SSID harus 1-32 byte dan password maksimal 64 byte.");
      return;
    }
    if (!saveWifi(ssid, password)) {
      report("[ERR] Kredensial Wi-Fi gagal disimpan.");
      return;
    }
    wifiSsid = ssid;
    wifiPassword = password;
    wifiSwitchRequested = true;
    report("[OK] Wi-Fi tersimpan; pergantian jaringan dijadwalkan.");
  } else if (upper == "DS LIST") {
    listDsProbes();
  } else if (upper.startsWith("DS BIND ")) {
    bindDsProbe(upper);
  } else if (upper == "DS CLEAR 1" || upper == "DS CLEAR 2") {
    const int i = upper.endsWith("1") ? 0 : 1;
    if (!preferences.begin("smartpot", false)) { report("[ERR] NVS tidak dapat dibuka."); return; }
    const bool removed = !preferences.isKey(DS_KEYS[i]) || preferences.remove(DS_KEYS[i]);
    preferences.end();
    if (!removed) { report("[ERR] ROM gagal dihapus."); return; }
    dsBound[i] = false;
    dsDetected[i] = false;
    if (i == 1) potBTemperatureSampled = false;
    soilTemperature[i] = NAN;
    report("[OK] Slot DS18B20 " + String(i + 1) + " dikosongkan.");
  } else if (upper.startsWith("SOIL ")) {
    configureSoil(upper);
  } else if (upper == "ULTRA ON" || upper == "ULTRA OFF") {
    ultrasonicEnabled = upper == "ULTRA ON";
    if (!ultrasonicEnabled) {
      for (float &distance : lampDistance) distance = NAN;
      for (float &distance : lampDistanceRaw) distance = NAN;
      for (float &height : plantHeight) height = NAN;
      potBDistanceSampled = false;
    }
    report(ultrasonicEnabled ? "[OK] Ultrasonik ON." : "[OK] Ultrasonik OFF sampai restart atau ULTRA ON.");
  } else if (upper == "BT OFF") {
    stopBluetooth();
  } else if (upper == "LED AUTO" || upper == "LED WEBSITE") {
    localLedOverride = false;
    lastLed = millis() - LED_INTERVAL_MS;
    report("[OK] LED mengikuti Supabase.");
  } else if (upper.startsWith("LED ")) {
    int red, blue, white, farRed;
    if (sscanf(upper.c_str(), "LED %d %d %d %d", &red, &blue, &white, &farRed) != 4 ||
        red < 0 || red > 255 || blue < 0 || blue > 255 ||
        white < 0 || white > 255 || farRed < 0 || farRed > 255) {
      report("[ERR] LED butuh empat angka 0-255."); return;
    }
    localLedOverride = true;
    hstMode = false;
    activeHst = -1;
    activePhase = "tes lokal";
    applyPwm(red, blue, white, farRed);
    report("[OK] LED manual lokal aktif.");
  } else if (upper == "PUMP ON" || upper == "PUMP AUTO") {
    report("[ERR] Pompa terkunci OFF; level air dan aturan penyiraman belum tersedia.");
  } else if (upper == "PUMP OFF") {
    digitalWrite(PIN_RELAY, RELAY_OFF);
    report("[OK] Pompa tetap OFF.");
  } else if (upper == "STATUS") printStatus();
  else if (upper == "HELP") printHelp();
  else report("[ERR] Perintah tidak dikenal. Ketik HELP.");
}

void readCommands(Stream &port, String &line, bool &overflow) {
  while (port.available()) {
    char character = static_cast<char>(port.read());
    if (character == '\n' || character == '\r') {
      if (!overflow && !line.isEmpty()) processCommand(line);
      line = "";
      overflow = false;
    } else if (overflow) continue;
    else if (line.length() < COMMAND_LIMIT) line += character;
    else { line = ""; overflow = true; report("[ERR] Perintah terlalu panjang."); }
  }
}

void setupOutput(uint8_t pin, uint8_t initialLevel) {
  gpio_set_level(static_cast<gpio_num_t>(pin), initialLevel);
  pinMode(pin, OUTPUT);
}

void setupPins() {
  setupOutput(PIN_RELAY, RELAY_OFF);
  setupOutput(PIN_RED, LOW);
  setupOutput(PIN_BLUE, LOW);
  setupOutput(PIN_WHITE, LOW);
  setupOutput(PIN_FAR_RED, LOW);
  for (uint8_t i = 0; i < SENSOR_COUNT; ++i) {
    pinMode(SOIL_PINS[i], INPUT);
    pinMode(LAMP_ECHO[i], INPUT);
    setupOutput(LAMP_TRIG[i], LOW);
  }
}

const char *resetReasonLabel(esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON: return "POWERON";
    case ESP_RST_EXT: return "EXTERNAL";
    case ESP_RST_SW: return "SOFTWARE";
    case ESP_RST_PANIC: return "PANIC";
    case ESP_RST_INT_WDT: return "INTERRUPT_WATCHDOG";
    case ESP_RST_TASK_WDT: return "TASK_WATCHDOG";
    case ESP_RST_WDT: return "WATCHDOG";
    case ESP_RST_BROWNOUT: return "BROWNOUT";
    default: return "OTHER";
  }
}

void startRuntime() {
  runtimeStarted = true;
  startBluetoothConfig();
  analogReadResolution(12);
  setupLightSensors();
  ds18b20.begin();
  ds18b20.setWaitForConversion(false);
  autoBindDsProbes();
  startTemperatureConversion();
  lastUltrasonic = millis() - ULTRASONIC_INTERVAL_MS;
  serviceUltrasonic(millis());
  reportSensorDiagnostics(true);
  // Give both BH1750 sensors their first conversion before reading.
  lastEnvironment = millis();
  lastLed = millis() - LED_INTERVAL_MS;
  lastLog = millis();
  lastSerialUpload = millis();
  lastSensorDiagnostic = millis();
  report("IoT Smart Pot lengkap siap. Ketik HELP.");
}

void setup() {
  setupPins();
  Serial.begin(115200);
  supabaseTls.setInsecure();
  supabaseHttp.setReuse(true);
  const esp_reset_reason_t resetReason = esp_reset_reason();
  report("[BOOT] reset=" + String(resetReasonLabel(resetReason)) + " (" + String(static_cast<int>(resetReason)) + ")");
  applyPwm(0, 0, 0, 0);
  report("[BOOT] output commands: relay GPIO" + String(PIN_RELAY) + "=" +
         (RELAY_OFF == LOW ? "LOW" : "HIGH") + " | PWM R/B/W/FR=0/0/0/0 | TRIG GPIO" +
         String(LAMP_TRIG[0]) + "/GPIO" + String(LAMP_TRIG[1]) + "=LOW");
  loadConfig();
  WiFi.persistent(false); // Kredensial disimpan oleh Preferences, namespace smartpot.
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) {
    // Wi-Fi events run on a separate task. Log the reason in loop().
    wifiDisconnectReason.store(info.wifi_sta_disconnected.reason);
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  if (wifiSsid.isEmpty()) {
    report("[WIFI] Belum dikonfigurasi. Kirim WIFI <SSID>|<PASSWORD> sekali lewat USB Serial atau Bluetooth.");
    startRuntime();
  } else {
    report("[WIFI] Uji koneksi pertama sebelum memulai Bluetooth dan sensor.");
  }
}

void loop() {
  readCommands(Serial, usbLine, usbOverflow);
  if (bluetoothActive) readCommands(SerialBT, bluetoothLine, bluetoothOverflow);
  unsigned long now = millis();
  maintainWifi(now);
  if (!runtimeStarted) {
    if (wifiState == WifiState::Connected || wifiState == WifiState::RetryWait) startRuntime();
    else {
      delay(2); // Yield to the Wi-Fi task without blocking the connection state machine.
      return;
    }
    now = millis();
  }
  if (bluetoothActive && now - bluetoothStartedAt >= BLUETOOTH_CONFIG_MS) stopBluetooth();
  serviceUltrasonic(now);
  serviceTemperature(now);
  if (now - lastEnvironment >= ENV_INTERVAL_MS) {
    lastEnvironment = now;
    sampleEnvironment();
    reportSensorSample();
  }
  if (now - lastLog >= LOG_INTERVAL_MS) {
    lastLog = now;
    postTelemetry();
  }
  now = millis();
  if (now - lastLed >= LED_INTERVAL_MS) {
    lastLed = now;
    pollLed();
  }
  if (millis() - lastSensorDiagnostic >= SENSOR_DIAGNOSTIC_INTERVAL_MS) {
    lastSensorDiagnostic = millis();
    reportSensorDiagnostics(false);
  }
  if (millis() - lastSerialUpload >= SERIAL_UPLOAD_INTERVAL_MS) {
    lastSerialUpload = millis();
    uploadRemoteSerial();
  }
}
