#!/usr/bin/env python3
"""
flatsat CDH (Command & Data Handling) v0.2
- subscribes to subsystem telemetry (health, payload, eps)
- maintains mission mode (BOOT, NOMINAL, SAFE)
- accepts commands from ground on port 9100
- emits aggregated telemetry stream on port 9090
- formats compact beacon for low-bandwidth comms

CHANGES from v0.1:
- subscribes to EPS telemetry on port 9002
- new autonomy rule: low rail voltage triggers SAFE mode
- BEACON includes battery/total power
- STATUS includes EPS rail summary
"""
import json
import os
import socket
import threading
import time
from collections import deque

# ----- subsystem locations -----
# When running in Docker with --network host, all subsystems are reachable on 127.0.0.1
HEALTH_HOST = os.environ.get("HEALTH_HOST", "127.0.0.1")
HEALTH_PORT = int(os.environ.get("HEALTH_PORT", "9000"))
PAYLOAD_HOST = os.environ.get("PAYLOAD_HOST", "127.0.0.1")
PAYLOAD_TLM_PORT = int(os.environ.get("PAYLOAD_TLM_PORT", "9001"))
PAYLOAD_CMD_PORT = int(os.environ.get("PAYLOAD_CMD_PORT", "9011"))
EPS_HOST = os.environ.get("EPS_HOST", "127.0.0.1")
EPS_PORT = int(os.environ.get("EPS_PORT", "9002"))

# ----- our ports -----
COMMAND_PORT = 9100
TELEMETRY_PORT = 9090

LOG_PATH = "/data/cdh.log"

# ----- autonomy thresholds -----
# Rails are considered "unhealthy" if voltage drops below these values.
# Allows for ~10% sag from nominal, accounts for buck regulator droop under load.
RAIL_MIN_VOLTAGE = {
    "3V3": 3.0,
    "5V":  4.5,
    "12V": 10.8,
}

# ====== mission state ======

class MissionState:
    def __init__(self):
        self.lock = threading.Lock()
        self.mode = "BOOT"
        self.boot_time = time.time()
        self.mode_changes = 0
        self.last_health = None
        self.last_payload = None
        self.last_eps = None
        self.recent_telemetry = deque(maxlen=120)
        self.command_count = 0

    def set_mode(self, new_mode, reason=""):
        with self.lock:
            if new_mode != self.mode:
                old = self.mode
                self.mode = new_mode
                self.mode_changes += 1
                print(f"[mode] {old} -> {new_mode} ({reason})", flush=True)

    def get_mode(self):
        with self.lock:
            return self.mode

    def update_health(self, packet):
        with self.lock:
            self.last_health = packet
            self.recent_telemetry.append(("health", packet))

    def update_payload(self, packet):
        with self.lock:
            self.last_payload = packet
            self.recent_telemetry.append(("payload", packet))

    def update_eps(self, packet):
        with self.lock:
            self.last_eps = packet
            self.recent_telemetry.append(("eps", packet))

    def snapshot(self):
        with self.lock:
            eps_summary = None
            if self.last_eps:
                rails = self.last_eps.get("rails", {})
                eps_summary = {
                    "total_power_w": self.last_eps.get("total_power_w"),
                    "rails": {label: {"v": r.get("voltage_v"), "i": r.get("current_a")}
                              for label, r in rails.items()},
                }
            return {
                "mode": self.mode,
                "mode_changes": self.mode_changes,
                "uptime_seconds": time.time() - self.boot_time,
                "command_count": self.command_count,
                "last_health_age_s": (time.time() - self.last_health["timestamp_unix"]) if self.last_health else None,
                "last_payload_age_s": (time.time() - self.last_payload["timestamp_unix"]) if self.last_payload else None,
                "last_eps_present": self.last_eps is not None,
                "eps": eps_summary,
            }

state = MissionState()

# ====== outbound telemetry stream ======

subscribers = []
subscribers_lock = threading.Lock()

def telemetry_server():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", TELEMETRY_PORT))
    s.listen(5)
    print(f"[cdh] telemetry server on port {TELEMETRY_PORT}", flush=True)
    while True:
        conn, addr = s.accept()
        print(f"[cdh] subscriber connected from {addr}", flush=True)
        with subscribers_lock:
            subscribers.append(conn)

def broadcast(packet_bytes):
    with subscribers_lock:
        dead = []
        for conn in subscribers:
            try:
                conn.sendall(packet_bytes)
            except Exception:
                dead.append(conn)
        for d in dead:
            subscribers.remove(d)
            try: d.close()
            except: pass

def emit(packet):
    line = json.dumps(packet) + "\n"
    broadcast(line.encode("utf-8"))
    with open(LOG_PATH, "a") as f:
        f.write(line)

# ====== inbound subsystem subscriptions ======

def stream_subscribe(host, port, label, on_packet):
    while True:
        try:
            print(f"[sub:{label}] connecting to {host}:{port}", flush=True)
            s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            s.connect((host, port))
            f = s.makefile("rb")
            for raw in f:
                try:
                    pkt = json.loads(raw.decode("utf-8"))
                    on_packet(pkt)
                except Exception as e:
                    print(f"[sub:{label}] bad packet: {e}", flush=True)
            print(f"[sub:{label}] stream ended; reconnecting", flush=True)
        except Exception as e:
            print(f"[sub:{label}] connect failed: {e}; retry in 3s", flush=True)
        time.sleep(3)

def on_health(pkt):
    state.update_health(pkt)
    autonomy_check_health(pkt)
    emit({
        "timestamp_unix": time.time(),
        "subsystem": "cdh",
        "mode": state.get_mode(),
        "source": "health",
        "data": pkt,
    })

def on_payload(pkt):
    state.update_payload(pkt)
    emit({
        "timestamp_unix": time.time(),
        "subsystem": "cdh",
        "mode": state.get_mode(),
        "source": "payload",
        "data": pkt,
    })

def on_eps(pkt):
    state.update_eps(pkt)
    autonomy_check_eps(pkt)
    emit({
        "timestamp_unix": time.time(),
        "subsystem": "cdh",
        "mode": state.get_mode(),
        "source": "eps",
        "data": pkt,
    })

# ====== autonomy ======

def autonomy_check_health(health_packet):
    mem = health_packet.get("memory", {}) or {}
    load = health_packet.get("load_average", {}) or {}
    used_pct = mem.get("used_percent", 0)
    one_min = load.get("1min", 0.0)

    if state.get_mode() == "BOOT":
        state.set_mode("NOMINAL", reason="first health packet received")

    if used_pct > 90 and state.get_mode() != "SAFE":
        state.set_mode("SAFE", reason=f"memory {used_pct}% > 90%")
        send_command_to_payload("OFF")
    elif one_min > 4.0 and state.get_mode() != "SAFE":
        state.set_mode("SAFE", reason=f"1min load {one_min} > 4.0")
        send_command_to_payload("OFF")

def autonomy_check_eps(eps_packet):
    """Check rail voltages; force SAFE mode if any rail droops too low."""
    rails = eps_packet.get("rails", {}) or {}
    for label, threshold in RAIL_MIN_VOLTAGE.items():
        rail_data = rails.get(label, {})
        if not rail_data.get("ok"):
            continue
        voltage = rail_data.get("voltage_v")
        if voltage is not None and voltage < threshold:
            if state.get_mode() != "SAFE":
                state.set_mode("SAFE", reason=f"rail {label} {voltage:.2f}V < {threshold}V")
                send_command_to_payload("OFF")
            return

# ====== outbound command to payload ======

def send_command_to_payload(cmd):
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.settimeout(2.0)
        s.connect((PAYLOAD_HOST, PAYLOAD_CMD_PORT))
        s.sendall((cmd + "\n").encode("utf-8"))
        resp = s.recv(256).decode("utf-8", errors="replace").strip()
        s.close()
        print(f"[cmd->payload] {cmd} -> {resp}", flush=True)
        return resp
    except Exception as e:
        print(f"[cmd->payload] failed: {e}", flush=True)
        return f"ERR: {e}"

# ====== beacon (compact summary for Iridium) ======

def format_beacon():
    """Tiny ASCII beacon, intended to model what we'd send via Iridium SBD."""
    h = state.last_health or {}
    p = state.last_payload or {}
    e = state.last_eps or {}
    mem = (h.get("memory") or {}).get("used_percent", -1)
    load = (h.get("load_average") or {}).get("1min", -1)
    pl_pwr = p.get("power", "?")
    rails = e.get("rails", {}) or {}
    v3 = rails.get("3V3", {}).get("voltage_v", -1)
    v5 = rails.get("5V", {}).get("voltage_v", -1)
    v12 = rails.get("12V", {}).get("voltage_v", -1)
    total_w = e.get("total_power_w", -1)
    return (f"M={state.get_mode()};MEM={mem};LOAD={load};PL={pl_pwr};"
            f"V3={v3};V5={v5};V12={v12};W={total_w};T={int(time.time())}")

# ====== ground command interface ======

def handle_command(line):
    state.command_count += 1
    cmd = line.strip().upper()
    if cmd == "STATUS":
        snap = state.snapshot()
        return json.dumps(snap) + "\n"
    if cmd == "BEACON":
        return format_beacon() + "\n"
    if cmd == "MODE_SAFE":
        state.set_mode("SAFE", reason="ground command")
        send_command_to_payload("OFF")
        return "ACK: mode SAFE\n"
    if cmd == "MODE_NOMINAL":
        state.set_mode("NOMINAL", reason="ground command")
        return "ACK: mode NOMINAL\n"
    if cmd == "PAYLOAD_ON":
        if state.get_mode() == "SAFE":
            return "REJ: cannot turn payload ON in SAFE mode\n"
        resp = send_command_to_payload("ON")
        return f"ACK: payload ON ({resp})\n"
    if cmd == "PAYLOAD_OFF":
        resp = send_command_to_payload("OFF")
        return f"ACK: payload OFF ({resp})\n"
    if cmd == "EPS":
        # quick rail summary command
        e = state.last_eps
        if not e:
            return "ERR: no EPS data\n"
        rails = e.get("rails", {})
        lines = [f"total_power={e.get('total_power_w', '?')}W"]
        for label, r in rails.items():
            lines.append(f"{label}: {r.get('voltage_v', '?')}V {r.get('current_a', '?')}A")
        return " | ".join(lines) + "\n"
    if cmd == "HELP":
        return "CMDS: STATUS BEACON EPS MODE_SAFE MODE_NOMINAL PAYLOAD_ON PAYLOAD_OFF HELP\n"
    return f"ERR: unknown '{cmd}'. try HELP\n"

def command_server():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", COMMAND_PORT))
    s.listen(5)
    print(f"[cdh] command server on port {COMMAND_PORT}", flush=True)
    while True:
        conn, addr = s.accept()
        print(f"[cdh] command client from {addr}", flush=True)
        try:
            f = conn.makefile("rwb", buffering=0)
            for raw in f:
                line = raw.decode("utf-8", errors="replace")
                if not line:
                    break
                resp = handle_command(line)
                conn.sendall(resp.encode("utf-8"))
        except Exception as e:
            print(f"[cdh] command client error: {e}", flush=True)
        finally:
            try: conn.close()
            except: pass

# ====== main ======

def main():
    os.makedirs(os.path.dirname(LOG_PATH), exist_ok=True)
    print(f"[cdh] booting v0.2, mode={state.get_mode()}", flush=True)

    threading.Thread(target=telemetry_server, daemon=True).start()
    threading.Thread(target=command_server, daemon=True).start()
    threading.Thread(target=stream_subscribe,
                     args=(HEALTH_HOST, HEALTH_PORT, "health", on_health),
                     daemon=True).start()
    threading.Thread(target=stream_subscribe,
                     args=(PAYLOAD_HOST, PAYLOAD_TLM_PORT, "payload", on_payload),
                     daemon=True).start()
    threading.Thread(target=stream_subscribe,
                     args=(EPS_HOST, EPS_PORT, "eps", on_eps),
                     daemon=True).start()

    # main thread just keeps process alive
    while True:
        time.sleep(60)

if __name__ == "__main__":
    main()