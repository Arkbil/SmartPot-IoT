#include <Preferences.h>
#include <WiFi.h>

constexpr unsigned long CONNECT_TIMEOUT_MS = 30000;
String targetSsid, storedPassword;

bool connectOnce(const String &password) {
  Serial.println("[WIFI] Mulai satu percobaan koneksi.");
  if (WiFi.begin(targetSsid.c_str(), password.c_str()) == WL_CONNECT_FAILED) {
    Serial.println("[RESULT] Gagal memulai koneksi.");
    return false;
  }
  const unsigned long started = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - started < CONNECT_TIMEOUT_MS) delay(50);
  if (WiFi.status() != WL_CONNECTED) {
    Serial.printf("[RESULT] Timeout | WiFi.status=%d\n", static_cast<int>(WiFi.status()));
    WiFi.disconnect();
    return false;
  }
  Serial.printf("[RESULT] Terhubung | IP=%s | RSSI=%ld dBm\n",
                WiFi.localIP().toString().c_str(), static_cast<long>(WiFi.RSSI()));
  return true;
}

void setup() {
  Serial.begin(115200);
  Serial.println("\n[PROBE] Diagnosis Wi-Fi Smart Pot");

  Preferences settings;
  if (!settings.begin("smartpot", true)) {
    Serial.println("[RESULT] Tidak bisa membaca penyimpanan Smart Pot.");
    return;
  }
  targetSsid = settings.getString("ssid", "");
  storedPassword = settings.getString("pass", "");
  settings.end();
  if (targetSsid.isEmpty()) {
    Serial.println("[RESULT] SSID belum tersimpan.");
    return;
  }

  WiFi.persistent(false);
  if (!WiFi.mode(WIFI_STA)) {
    Serial.println("[RESULT] Gagal menyalakan radio STA.");
    return;
  }
  WiFi.setAutoReconnect(false);
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) {
    Serial.printf("[WIFI] Disconnect reason=%u\n", static_cast<unsigned>(info.wifi_sta_disconnected.reason));
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);

  Serial.printf("[SCAN] Target tersimpan: %s\n", targetSsid.c_str());
  const int16_t count = WiFi.scanNetworks();
  if (count < 0) {
    Serial.printf("[SCAN] Gagal, kode=%d\n", static_cast<int>(count));
  } else {
    Serial.printf("[SCAN] Total AP: %d\n", static_cast<int>(count));
    bool found = false;
    for (int16_t i = 0; i < count; ++i) {
      if (WiFi.SSID(i) != targetSsid) continue;
      found = true;
      Serial.printf("[SCAN] Target terlihat | RSSI=%ld dBm | kanal=%ld | auth=%u\n",
                    static_cast<long>(WiFi.RSSI(i)), static_cast<long>(WiFi.channel(i)),
                    static_cast<unsigned>(WiFi.encryptionType(i)));
    }
    if (!found) Serial.println("[SCAN] Target tidak terlihat.");
  }
  WiFi.scanDelete();

  if (!connectOnce(storedPassword)) {
    Serial.println("[TEST] Kirim TEST <password hotspot> dengan New Line. Password tidak dicetak.");
  }
}

void loop() {
  if (!Serial.available()) { delay(20); return; }
  String command = Serial.readStringUntil('\n');
  if (command.endsWith("\r")) command.remove(command.length() - 1);
  if (targetSsid.isEmpty() || !command.startsWith("TEST ")) {
    Serial.println("[TEST] Butuh SSID tersimpan dan perintah TEST <password hotspot>.");
    return;
  }

  const String candidate = command.substring(5);
  if (candidate.length() < 8 || candidate.length() > 64) {
    Serial.println("[TEST] Password WPA harus 8 sampai 64 byte.");
    return;
  }
  Serial.println(candidate == storedPassword ? "[TEST] Password sama dengan yang tersimpan."
                                             : "[TEST] Password berbeda dari yang tersimpan.");
  if (!WiFi.mode(WIFI_OFF) || !WiFi.mode(WIFI_STA)) {
    Serial.println("[RESULT] Gagal memulai ulang radio STA.");
    return;
  }
  WiFi.setAutoReconnect(false);
  if (!connectOnce(candidate)) {
    Serial.println("[TEST] Kredensial tersimpan tetap dipakai.");
    return;
  }
  if (candidate == storedPassword) return;

  Preferences settings;
  if (!settings.begin("smartpot", false)) {
    Serial.println("[TEST] Koneksi berhasil, tetapi penyimpanan tidak dapat dibuka.");
    return;
  }
  const size_t written = settings.putString("pass", candidate.c_str());
  settings.end();
  if (written == candidate.length()) {
    storedPassword = candidate;
    Serial.println("[TEST] Password baru berhasil diuji dan disimpan untuk TA_Final.");
  } else {
    Serial.println("[TEST] Koneksi berhasil, tetapi penyimpanan password gagal.");
  }
}
