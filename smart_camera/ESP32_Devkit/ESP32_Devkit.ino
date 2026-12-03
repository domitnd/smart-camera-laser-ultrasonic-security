#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

// ===== WI-FI & SERVER SETTINGS =====
const char* ssid      = "ALHN-C498";
const char* password  = "4tUDMETSYE";
const char* serverUrl = "http://192.168.1.66:5000/api/gate";
// ===================================

// Tuned Sensor, Buzzer & LED Pins
const int TRIG_PIN   = 27; // D27 (Ultrasonic TRIG)
const int ECHO_PIN   = 26; // D26 (Ultrasonic ECHO)
const int LDR_PIN    = 34; // D34 (LDR / Laser sensor, ADC1)
const int BUZZER_PIN = 25; // D25 (Buzzer)
const int GREEN_LED  = 22;
const int RED_LED    = 23;

// Detection Thresholds
const float DETECT_DISTANCE_CM     = 30.0f;
const int   LASER_BROKEN_THRESHOLD = 1300; // Lower value when laser beam is blocked

void setup() {
  Serial.begin(115200);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(LDR_PIN, INPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(GREEN_LED, OUTPUT);
  pinMode(RED_LED, OUTPUT);

  digitalWrite(TRIG_PIN, LOW);
  digitalWrite(BUZZER_PIN, LOW);
  digitalWrite(GREEN_LED, LOW);
  digitalWrite(RED_LED, HIGH);

  WiFi.setSleep(false);
  WiFi.begin(ssid, password);
  Serial.print("Connecting to WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nConnected! IP: " + WiFi.localIP().toString());
}

float getDistance() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  long duration = pulseIn(ECHO_PIN, HIGH, 30000);
  if (duration == 0) return -1.0f;
  return round((duration * 0.0343f / 2.0f) * 10.0f) / 10.0f;
}

void pulseBuzzer(int durationMs) {
  digitalWrite(BUZZER_PIN, HIGH);
  delay(durationMs);
  digitalWrite(BUZZER_PIN, LOW);
}

void loop() {
  float distance = getDistance();
  int ldrValue = analogRead(LDR_PIN);

  bool ultrasonicNear = (distance > 0.0f && distance <= DETECT_DISTANCE_CM);
  bool laserBroken    = (ldrValue < LASER_BROKEN_THRESHOLD);

  Serial.printf("Dist: %.1f cm (near=%d) | LDR: %d (broken=%d)\n",
                distance, ultrasonicNear ? 1 : 0, ldrValue, laserBroken ? 1 : 0);

  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient http;
    http.setTimeout(3000);
    http.begin(serverUrl);
    http.addHeader("Content-Type", "application/json");

    JsonDocument outDoc;
    outDoc["distance"] = distance;
    outDoc["ultrasonic_near"] = ultrasonicNear;
    outDoc["ldr"] = ldrValue;
    outDoc["laser_broken"] = laserBroken;
    outDoc["triggered"] = (ultrasonicNear || laserBroken);

    String payload;
    serializeJson(outDoc, payload);

    int httpCode = http.POST(payload);

    if (httpCode == 200) {
      String response = http.getString();
      JsonDocument doc;
      DeserializationError err = deserializeJson(doc, response);

      if (!err) {
        bool alert = doc["alert"] | false;
        bool activeState = doc["active"] | (ultrasonicNear || laserBroken);

        if (activeState) {
          digitalWrite(GREEN_LED, HIGH);
          digitalWrite(RED_LED, LOW);
        } else {
          digitalWrite(GREEN_LED, LOW);
          digitalWrite(RED_LED, HIGH);
        }

        if (alert || ultrasonicNear || laserBroken) {
          pulseBuzzer(400);
        }
      }
    } else if (httpCode < 0) {
      Serial.printf("HTTP error: %s\n", http.errorToString(httpCode).c_str());
    }
    http.end();
  }

  delay(500);
}