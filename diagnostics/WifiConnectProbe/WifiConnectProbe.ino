#include <Preferences.h>
#include <WiFi.h>

constexpr unsigned long CONNECT_TIMEOUT_MS = 30000;

void setup() {
  Serial.begin(115200);
  Serial.println("\n[PROBE] Diagnosis Wi-Fi Smart Pot");

  Preferences settings;
  if (!settings.begin("smartpot", true)) {
    Serial.println("[RESULT] Tidak bisa membaca penyimpanan Smart Pot.");
    return;
  }
  const String ssid = settings.getString("ssid", "");
  const String password = settings.getString("pass", "");
  settings.end();
  if (ssid.isEmpty()) {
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

  Serial.printf("[SCAN] Target tersimpan: %s\n", ssid.c_str());
  const int16_t count = WiFi.scanNetworks();
  if (count < 0) {
    Serial.printf("[SCAN] Gagal, kode=%d\n", static_cast<int>(count));
  } else {
    Serial.printf("[SCAN] Total AP: %d\n", static_cast<int>(count));
    bool found = false;
    for (int16_t i = 0; i < count; ++i) {
      if (WiFi.SSID(i) != ssid) continue;
      found = true;
      Serial.printf("[SCAN] Target terlihat | RSSI=%ld dBm | kanal=%ld | auth=%u\n",
                    static_cast<long>(WiFi.RSSI(i)), static_cast<long>(WiFi.channel(i)),
                    static_cast<unsigned>(WiFi.encryptionType(i)));
    }
    if (!found) Serial.println("[SCAN] Target tidak terlihat.");
  }
  WiFi.scanDelete();

  Serial.println("[WIFI] Mulai satu percobaan koneksi.");
  if (WiFi.begin(ssid.c_str(), password.c_str()) == WL_CONNECT_FAILED) {
    Serial.println("[RESULT] Gagal memulai koneksi.");
    return;
  }
  const unsigned long started = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - started < CONNECT_TIMEOUT_MS) delay(50);
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[RESULT] Terhubung | IP=%s | RSSI=%ld dBm\n",
                  WiFi.localIP().toString().c_str(), static_cast<long>(WiFi.RSSI()));
  } else {
    Serial.printf("[RESULT] Timeout | WiFi.status=%d\n", static_cast<int>(WiFi.status()));
    WiFi.disconnect();
  }
}

void loop() {
  delay(1000);
}
