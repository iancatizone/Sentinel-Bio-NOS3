#!/usr/bin/env python3
"""
flatsat health monitor v0.2
collects system telemetry every N seconds
prints to stdout, logs to file, streams over TCP
"""
import json
import os
import time
import socket
import threading
import glob

INTERVAL_SECONDS = 5
LOG_PATH = "/data/health.log"
TCP_PORT = 9000

# ---- telemetry collection ----

def get_uptime_seconds():
    with open("/proc/uptime") as f:
        return float(f.read().split()[0])

def get_memory_info():
    info = {}
    with open("/proc/meminfo") as f:
        for line in f:
            parts = line.split()
            key = parts[0].rstrip(":")
            info[key] = int(parts[1])
    total = info["MemTotal"]
    available = info["MemAvailable"]
    return {
        "total_kb": total,
        "available_kb": available,
        "used_percent": round(100 * (total - available) / total, 1),
    }

def get_disk_info():
    s = os.statvfs("/")
    total = s.f_blocks * s.f_frsize
    free = s.f_bavail * s.f_frsize
    return {
        "total_bytes": total,
        "free_bytes": free,
        "used_percent": round(100 * (total - free) / total, 1),
    }

def get_load_avg():
    one, five, fifteen = os.getloadavg()
    return {"1min": one, "5min": five, "15min": fifteen}

def get_cpu_temp_celsius():
    candidates = sorted(glob.glob("/sys/class/thermal/thermal_zone*/temp"))
    temps = []
    for path in candidates:
        try:
            with open(path) as f:
                temps.append(int(f.read().strip()) / 1000.0)
        except Exception:
            pass
    if not temps:
        return None
    return {
        "max_c": round(max(temps), 1),
        "avg_c": round(sum(temps) / len(temps), 1),
        "zone_count": len(temps),
    }

def collect_health():
    return {
        "timestamp_unix": time.time(),
        "hostname": socket.gethostname(),
        "uptime_seconds": get_uptime_seconds(),
        "load_average": get_load_avg(),
        "memory": get_memory_info(),
        "disk": get_disk_info(),
        "cpu_temperature": get_cpu_temp_celsius(),
    }

# ---- TCP streaming ----

subscribers = []
subscribers_lock = threading.Lock()

def tcp_server():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", TCP_PORT))
    s.listen(5)
    print(f"[tcp] listening on port {TCP_PORT}", flush=True)
    while True:
        conn, addr = s.accept()
        print(f"[tcp] client connected from {addr}", flush=True)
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
            try:
                d.close()
            except Exception:
                pass

# ---- main loop ----

def main():
    os.makedirs(os.path.dirname(LOG_PATH), exist_ok=True)

    t = threading.Thread(target=tcp_server, daemon=True)
    t.start()

    with open(LOG_PATH, "a") as logf:
        while True:
            packet = collect_health()
            line = json.dumps(packet) + "\n"

            print(line, end="", flush=True)
            logf.write(line)
            logf.flush()
            broadcast(line.encode("utf-8"))

            time.sleep(INTERVAL_SECONDS)

if __name__ == "__main__":
    main()