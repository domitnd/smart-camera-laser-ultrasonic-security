# Laser and Ultrasonic Security System

Local HTTP Flask dashboard and microcontroller security monitoring project.

## Hardware Setup
- Ultrasonic sensor: TRIG on `D27`, ECHO on `D26` (threshold: `<= 30.0 cm`)
<!--
  This is for testing the range can be increased anytime later.
-->
- Laser / LDR sensor: `D34` (broken threshold: `< 1300`)
- Buzzer: `D25`
- Status LEDs: Green `D22`, Red `D23`
- Camera: AI-Thinker ESP32-CAM (flash LED on `GPIO 4`)

## Flask Endpoints (HTTP Port 5000)
<!--
  Again This port is my local pc port and it was used for testing ,make sure to change it aaccording to your settings.
-->

- `GET /` : Web dashboard
- `GET /api/state` : Dashboard state and recent events
- `GET /api/status` : Sensor and trigger status
- `POST /api/gate` : Sensor telemetry updates
- `POST /api/scan` : Receives JPEG frames from the camera
- `POST /api/toggle` : Arms or disarms the system