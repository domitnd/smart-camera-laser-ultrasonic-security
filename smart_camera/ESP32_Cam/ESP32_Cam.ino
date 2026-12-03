#include "esp_camera.h"
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

// ===== NETWORK & SERVER SETTINGS =====
const char* ssid      = "ALHN-C498";
const char* password  = "4tUDMETSYE";
const char* statusUrl = "http://192.168.1.66:5000/api/status";
const char* scanUrl   = "http://192.168.1.66:5000/api/scan";
// =====================================

// AI-Thinker ESP32-CAM Pinout (Do not reuse 26, 27, 25, or 34 for external sensors/buzzers)
#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22
#define FLASH_GPIO_NUM     4

// Timing (in ms)
const unsigned long CAPTURE_COOLDOWN_MS = 3000;
const unsigned long STATUS_POLL_MS    = 1200;
const bool USE_FLASH_LED              = true;

bool cameraReady = false;
bool eventActive = false;
unsigned long lastCaptureMs = 0;
unsigned long lastStatusPollMs = 0;

bool initCamera() {
  pinMode(PWDN_GPIO_NUM, OUTPUT);
  digitalWrite(PWDN_GPIO_NUM, LOW);
  delay(100);

  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sscb_sda = SIOD_GPIO_NUM;
  config.pin_sscb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;

  // Proven stable settings for this board
  config.xclk_freq_hz = 10000000;
  config.pixel_format = PIXFORMAT_JPEG;
  config.frame_size   = FRAMESIZE_QVGA;
  config.jpeg_quality = 14;
  config.fb_location  = CAMERA_FB_IN_DRAM;
  config.fb_count     = 1;
  config.grab_mode    = CAMERA_GRAB_WHEN_EMPTY;

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("[FAIL] Camera init failed: 0x%x\n", err);
    return false;
  }
  Serial.println("[OK] Camera initialized");
  return true;
}

bool pollServerTrigger(String &reasonOut, float &distOut, int &ldrOut) {
  if (WiFi.status() != WL_CONNECTED) return false;

  HTTPClient http;
  http.setTimeout(2500);
  http.begin(statusUrl);
  int httpCode = http.GET();
  bool triggered = false;

  if (httpCode == 200) {
    String body = http.getString();
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, body);
    if (!err) {
      bool laserBroken = doc["laser_broken"] | false;
      bool ultraNear   = doc["ultrasonic_near"] | false;
      bool carFlag     = doc["car"] | false;
      bool trigFlag    = doc["triggered"] | false;

      distOut = doc["distance"] | -1.0f;
      ldrOut  = doc["ldr"] | -1;

      triggered = carFlag || trigFlag || laserBroken || ultraNear;
      if (laserBroken && ultraNear) {
        reasonOut = "laser+ultrasonic_30cm";
      } else if (laserBroken) {
        reasonOut = "laser_trespassed";
      } else if (ultraNear) {
        reasonOut = "ultrasonic_within_30cm";
      } else if (triggered) {
        reasonOut = "server_status";
      }
    } else {
      Serial.printf("[WARN] JSON parse error: %s\n", err.c_str());
    }
  } else if (httpCode < 0) {
    Serial.printf("[WARN] GET /api/status error: %s\n", http.errorToString(httpCode).c_str());
  }

  http.end();
  return triggered;
}

bool captureAndSend(const char* reason, float distanceCm, int ldrVal) {
  if (!cameraReady) {
    Serial.println("[FAIL] Cannot capture: cameraReady is false");
    return false;
  }

  if (USE_FLASH_LED) {
    digitalWrite(FLASH_GPIO_NUM, HIGH);
    delay(120);
  }

  camera_fb_t * fb = esp_camera_fb_get();

  if (USE_FLASH_LED) {
    digitalWrite(FLASH_GPIO_NUM, LOW);
  }

  if (!fb) {
    Serial.println("[FAIL] esp_camera_fb_get() returned NULL");
    return false;
  }

  bool uploaded = false;
  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient http;
    http.setTimeout(6000);
    http.begin(scanUrl);
    http.addHeader("Content-Type", "image/jpeg");
    http.addHeader("X-Trigger-Reason", reason);
    http.addHeader("X-Distance-Cm", String(distanceCm, 1));
    http.addHeader("X-LDR-Value", String(ldrVal));

    int httpCode = http.POST(fb->buf, fb->len);
    String resp = (httpCode > 0) ? http.getString() : "";
    if (httpCode == 200) {
      Serial.printf("[OK] Uploaded %u bytes -> HTTP 200 | %s\n", fb->len, resp.c_str());
      uploaded = true;
    } else if (httpCode > 0) {
      Serial.printf("[WARN] POST /api/scan HTTP %d | %s\n", httpCode, resp.c_str());
    } else {
      Serial.printf("[FAIL] POST /api/scan error: %s\n", http.errorToString(httpCode).c_str());
    }
    http.end();
  } else {
    Serial.println("[WARN] Wi-Fi not connected; skipped upload");
  }

  esp_camera_fb_return(fb);
  return uploaded;
}

void setup() {
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0);
  Serial.begin(115200);
  delay(300);
  Serial.println("\n--- ESP32-CAM Dashboard Scanner ---");

  pinMode(FLASH_GPIO_NUM, OUTPUT);
  digitalWrite(FLASH_GPIO_NUM, LOW);

  cameraReady = initCamera();

  WiFi.setSleep(false);
  WiFi.begin(ssid, password);
  Serial.print("Connecting to Wi-Fi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\n[OK] CAM Wi-Fi IP: " + WiFi.localIP().toString());
}

void loop() {
  unsigned long now = millis();

  if (now - lastStatusPollMs >= STATUS_POLL_MS) {
    lastStatusPollMs = now;

    String reason = "server_status";
    float distCm = -1.0f;
    int ldrVal = -1;
    bool triggered = pollServerTrigger(reason, distCm, ldrVal);

    if (triggered) {
      if (!eventActive && (now - lastCaptureMs >= CAPTURE_COOLDOWN_MS)) {
        eventActive = true;
        lastCaptureMs = now;
        Serial.printf("[TRIGGER] %s | Dist: %.1f cm | LDR: %d\n", reason.c_str(), distCm, ldrVal);
        captureAndSend(reason.c_str(), distCm, ldrVal);
      }
    } else {
      eventActive = false;
    }
  }

  delay(100);
}