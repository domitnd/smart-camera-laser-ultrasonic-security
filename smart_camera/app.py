import os
import threading
from datetime import datetime
from flask import Flask, jsonify, render_template, request

app = Flask(__name__)

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
CAPTURES_DIR = os.path.join(BASE_DIR, "static", "captures")
os.makedirs(CAPTURES_DIR, exist_ok=True)

DETECT_DISTANCE_CM = 30.0
LASER_BROKEN_THRESHOLD = 1300

state_lock = threading.Lock()
system_armed = True
latest_image = None
last_trigger_time = "Never"
last_reason = "None"
latest_distance = None
latest_ldr = None
laser_broken = False
ultrasonic_near = False
alert_active = False
history = []


def record_event(reason, distance=None, ldr=None, jpeg_bytes=None):
    global latest_image, last_trigger_time, last_reason
    global latest_distance, latest_ldr, laser_broken, ultrasonic_near, alert_active

    now_str = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    stamp = datetime.now().strftime("%Y%m%d_%H%M%S_%f")

    with state_lock:
        last_trigger_time = now_str
        last_reason = reason
        if distance is not None:
            latest_distance = distance
        if ldr is not None:
            latest_ldr = ldr

        laser_broken = ("laser" in reason) or (ldr is not None and ldr < LASER_BROKEN_THRESHOLD)
        ultrasonic_near = ("ultrasonic" in reason) or (
            distance is not None and 0 < distance <= DETECT_DISTANCE_CM
        )
        alert_active = system_armed and (laser_broken or ultrasonic_near or reason == "server_status")

        rel_img = latest_image
        if jpeg_bytes:
            filename = f"capture_{stamp}.jpg"
            filepath = os.path.join(CAPTURES_DIR, filename)
            with open(filepath, "wb") as f:
                f.write(jpeg_bytes)
            rel_img = f"captures/{filename}"
            latest_image = rel_img

        history.insert(
            0,
            {
                "time": now_str,
                "reason": reason,
                "distance": latest_distance,
                "ldr": latest_ldr,
                "image": rel_img,
            }
        )
        del history[20:]


@app.route("/")
def index():
    with state_lock:
        return render_template(
            "index.html",
            armed=system_armed,
            image=latest_image,
            last_trigger=last_trigger_time,
            reason=last_reason,
            distance=latest_distance,
            ldr=latest_ldr,
            laser_broken=laser_broken,
            ultrasonic_near=ultrasonic_near,
            alert=alert_active,
            history=history,
            laser_threshold=LASER_BROKEN_THRESHOLD,
            max_distance_cm=DETECT_DISTANCE_CM,
        )


@app.route("/api/state", methods=["GET"])
def api_state():
    with state_lock:
        return jsonify(
            {
                "armed": system_armed,
                "image": latest_image,
                "last_trigger": last_trigger_time,
                "reason": last_reason,
                "distance": latest_distance,
                "ldr": latest_ldr,
                "laser_broken": laser_broken,
                "ultrasonic_near": ultrasonic_near,
                "alert": alert_active,
                "history": history,
            }
        )


@app.route("/api/status", methods=["GET"])
def api_status():
    with state_lock:
        triggered = system_armed and (laser_broken or ultrasonic_near)
        return jsonify(
            {
                "armed": system_armed,
                "triggered": triggered,
                "car": triggered,
                "laser_broken": laser_broken,
                "ultrasonic_near": ultrasonic_near,
                "distance": latest_distance,
                "ldr": latest_ldr,
            }
        )


@app.route("/api/toggle", methods=["POST"])
def api_toggle():
    global system_armed, alert_active
    with state_lock:
        system_armed = not system_armed
        if not system_armed:
            alert_active = False
        return jsonify({"armed": system_armed, "alert": alert_active})


@app.route("/api/gate", methods=["POST"])
def api_gate():
    data = request.get_json(silent=True) or {}
    dist = data.get("distance", None)
    ldr = data.get("ldr", None)
    u_near = bool(data.get("ultrasonic_near", False))
    l_broken = bool(data.get("laser_broken", False))
    triggered = bool(data.get("triggered", u_near or l_broken))

    try:
        dist_val = float(dist) if dist is not None else None
    except (TypeError, ValueError):
        dist_val = None

    try:
        ldr_val = int(ldr) if ldr is not None else None
    except (TypeError, ValueError):
        ldr_val = None

    with state_lock:
        global latest_distance, latest_ldr, laser_broken, ultrasonic_near, alert_active, last_trigger_time, last_reason
        if dist_val is not None:
            latest_distance = dist_val
        if ldr_val is not None:
            latest_ldr = ldr_val
        laser_broken = l_broken or (ldr_val is not None and ldr_val < LASER_BROKEN_THRESHOLD)
        ultrasonic_near = u_near or (dist_val is not None and 0 < dist_val <= DETECT_DISTANCE_CM)

        if system_armed and (triggered or laser_broken or ultrasonic_near):
            alert_active = True
            last_trigger_time = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
            if laser_broken and ultrasonic_near:
                last_reason = "laser+ultrasonic_30cm"
            elif laser_broken:
                last_reason = "laser_trespassed"
            elif ultrasonic_near:
                last_reason = "ultrasonic_within_30cm"
            else:
                last_reason = "sensor_gate"
        else:
            alert_active = False

        return jsonify(
            {
                "ok": True,
                "armed": system_armed,
                "alert": alert_active,
                "active": alert_active,
                "laser_broken": laser_broken,
                "ultrasonic_near": ultrasonic_near,
            }
        )


@app.route("/api/scan", methods=["POST"])
def api_scan():
    reason = request.headers.get("X-Trigger-Reason", "esp32_cam")
    dist_hdr = request.headers.get("X-Distance-Cm")
    ldr_hdr = request.headers.get("X-LDR-Value")

    try:
        dist_val = float(dist_hdr) if dist_hdr is not None else None
    except ValueError:
        dist_val = None

    try:
        ldr_val = int(ldr_hdr) if ldr_hdr is not None else None
    except ValueError:
        ldr_val = None

    raw_body = request.get_data()
    jpeg_bytes = raw_body if raw_body and len(raw_body) > 100 else None

    if not system_armed:
        return jsonify({"ok": True, "status": "disarmed"}), 200

    record_event(reason, distance=dist_val, ldr=ldr_val, jpeg_bytes=jpeg_bytes)
    with state_lock:
        return jsonify(
            {
                "ok": True,
                "status": "recorded",
                "image": latest_image,
                "time": last_trigger_time,
                "reason": last_reason,
            }
        ), 200


if __name__ == "__main__":
    app.run(host="0.0.0.0", port=5000, debug=False)