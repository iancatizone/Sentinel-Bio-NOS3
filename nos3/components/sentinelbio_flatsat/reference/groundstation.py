#!/usr/bin/env python3
"""
flatsat ground station web UI v0.2
- subscribes to CDH unified telemetry
- serves a web dashboard on port 8080
- relays commands back to CDH

CHANGES from v0.1:
- ingests EPS telemetry from CDH stream (source = "eps")
- new EPS card showing all 3 rails (3V3, 5V, 12V) with V/I/P
- total power readout prominently displayed
- rail values turn yellow if voltage drops below safe threshold
- updated command interface help to show new EPS command
"""
import json
import os
import socket
import threading
import time
from collections import deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

CDH_HOST = os.environ.get("CDH_HOST", "127.0.0.1")
CDH_TLM_PORT = int(os.environ.get("CDH_TLM_PORT", "9090"))
CDH_CMD_PORT = int(os.environ.get("CDH_CMD_PORT", "9100"))
WEB_PORT = int(os.environ.get("WEB_PORT", "8080"))

# Rail thresholds (matches CDH autonomy thresholds — UI turns yellow below these)
RAIL_MIN_VOLTAGE = {
    "3V3": 3.0,
    "5V":  4.5,
    "12V": 10.8,
}

# ----- shared state -----
class GroundState:
    def __init__(self):
        self.lock = threading.Lock()
        self.last_health = None
        self.last_payload = None
        self.last_eps = None
        self.last_adcs = None
        self.last_adcs_received = None
        self.mode = "UNKNOWN"
        self.event_log = deque(maxlen=50)
        self.connected_to_cdh = False

    def ingest(self, packet):
        with self.lock:
            self.mode = packet.get("mode", self.mode)
            source = packet.get("source")
            data = packet.get("data", {})
            if source == "health":
                self.last_health = data
            elif source == "payload":
                self.last_payload = data
            elif source == "eps":
                self.last_eps = data
            elif source == "adcs" and isinstance(data, dict) and data.get("schema") == "sentinelbio.adcs.v1":
                self.last_adcs = data
                self.last_adcs_received = time.monotonic()

    def add_event(self, text):
        with self.lock:
            self.event_log.append({
                "t": time.time(),
                "text": text,
            })

    def snapshot(self):
        with self.lock:
            return {
                "mode": self.mode,
                "connected_to_cdh": self.connected_to_cdh,
                "last_health": self.last_health,
                "last_payload": self.last_payload,
                "last_eps": self.last_eps,
                "last_adcs": self.last_adcs,
                "adcs_age_s": (None if self.last_adcs_received is None
                               else time.monotonic() - self.last_adcs_received),
                "rail_thresholds": RAIL_MIN_VOLTAGE,
                "events": list(self.event_log),
                "now": time.time(),
            }

state = GroundState()

# ----- subscribe to CDH telemetry -----
def cdh_subscriber():
    while True:
        try:
            print(f"[gs] connecting to CDH telemetry {CDH_HOST}:{CDH_TLM_PORT}", flush=True)
            s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            s.connect((CDH_HOST, CDH_TLM_PORT))
            with state.lock:
                state.connected_to_cdh = True
            state.add_event("Connected to CDH")
            f = s.makefile("rb")
            for raw in f:
                try:
                    pkt = json.loads(raw.decode("utf-8"))
                    state.ingest(pkt)
                except Exception:
                    pass
        except Exception as e:
            with state.lock:
                state.connected_to_cdh = False
            state.add_event(f"CDH disconnected: {e}")
            print(f"[gs] CDH connect failed: {e}; retry 3s", flush=True)
        time.sleep(3)

# ----- relay commands to CDH -----
def send_command_to_cdh(cmd):
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.settimeout(3.0)
        s.connect((CDH_HOST, CDH_CMD_PORT))
        s.sendall((cmd + "\n").encode("utf-8"))
        resp = s.recv(2048).decode("utf-8", errors="replace").strip()
        s.close()
        state.add_event(f"CMD {cmd} -> {resp[:80]}")
        return resp
    except Exception as e:
        state.add_event(f"CMD {cmd} FAILED: {e}")
        return f"ERR: {e}"

# ----- HTTP handler -----
class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args, **kwargs):
        return  # suppress noisy access log

    def _send_json(self, code, payload):
        body = json.dumps(payload).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _send_html(self, html):
        body = html.encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path == "/" or self.path == "/index.html":
            self._send_html(INDEX_HTML)
        elif self.path == "/api/state":
            self._send_json(200, state.snapshot())
        else:
            self.send_response(404)
            self.end_headers()

    def do_POST(self):
        if self.path == "/api/command":
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length).decode("utf-8")
            try:
                obj = json.loads(raw)
                cmd = obj.get("cmd", "")
            except Exception:
                cmd = ""
            if not cmd:
                self._send_json(400, {"error": "missing cmd"})
                return
            resp = send_command_to_cdh(cmd)
            self._send_json(200, {"response": resp})
        else:
            self.send_response(404)
            self.end_headers()

# ----- HTML/CSS/JS dashboard (single file) -----
INDEX_HTML = r"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8" />
<title>FlatSat Ground Station</title>
<meta name="viewport" content="width=device-width, initial-scale=1" />
<style>
  :root {
    --bg: #0a0e1a;
    --panel: #131826;
    --border: #1f2740;
    --text: #d6dde8;
    --muted: #6b7793;
    --accent: #4cc9f0;
    --good: #4ade80;
    --warn: #fbbf24;
    --bad: #f87171;
  }
  * { box-sizing: border-box; }
  body {
    margin: 0; padding: 24px;
    background: var(--bg); color: var(--text);
    font-family: ui-monospace, "SF Mono", Menlo, Consolas, monospace;
    font-size: 14px;
  }
  h1 { margin: 0 0 4px 0; font-size: 20px; letter-spacing: 1px; }
  .sub { color: var(--muted); font-size: 12px; margin-bottom: 24px; }
  .grid {
    display: grid;
    grid-template-columns: 1fr 1fr;
    gap: 16px;
  }
  .panel {
    background: var(--panel);
    border: 1px solid var(--border);
    border-radius: 8px;
    padding: 16px;
  }
  .panel h2 {
    margin: 0 0 12px 0;
    font-size: 12px;
    letter-spacing: 1.5px;
    color: var(--muted);
    text-transform: uppercase;
  }
  .row { display: flex; justify-content: space-between; padding: 6px 0; }
  .label { color: var(--muted); }
  .value { font-weight: bold; }
  .mode-banner {
    grid-column: 1 / -1;
    text-align: center;
    padding: 24px;
    border-radius: 8px;
    border: 2px solid var(--border);
    background: var(--panel);
  }
  .mode-label {
    font-size: 11px; letter-spacing: 2px; color: var(--muted);
  }
  .mode-value {
    font-size: 42px; font-weight: bold; letter-spacing: 4px;
    margin-top: 6px;
  }
  .mode-NOMINAL  { border-color: var(--good); }
  .mode-NOMINAL .mode-value { color: var(--good); }
  .mode-SAFE     { border-color: var(--warn); }
  .mode-SAFE .mode-value { color: var(--warn); }
  .mode-BOOT     { border-color: var(--accent); }
  .mode-BOOT .mode-value { color: var(--accent); }
  .mode-UNKNOWN  { border-color: var(--bad); }
  .mode-UNKNOWN .mode-value { color: var(--bad); }
  .conn-pill {
    display: inline-block;
    padding: 2px 10px;
    border-radius: 999px;
    font-size: 11px; letter-spacing: 1px;
    background: var(--bad); color: #000;
  }
  .conn-pill.ok { background: var(--good); }
  .events {
    grid-column: 1 / -1;
    max-height: 220px; overflow-y: auto;
  }
  .event {
    padding: 4px 0; color: var(--muted); font-size: 12px;
    border-bottom: 1px solid var(--border);
  }
  .event:last-child { border-bottom: none; }
  .event .t { color: var(--accent); margin-right: 12px; }
  .pulse {
    display: inline-block; width: 8px; height: 8px;
    background: var(--good); border-radius: 50%;
    margin-right: 6px; animation: pulse 1.5s ease-in-out infinite;
  }
  @keyframes pulse {
    0%, 100% { opacity: 1; }
    50% { opacity: 0.3; }
  }

  /* --- EPS card styling --- */
  .eps-card { grid-column: 1 / -1; }
  .total-power {
    text-align: center;
    padding: 12px 0 16px 0;
    border-bottom: 1px solid var(--border);
    margin-bottom: 12px;
  }
  .total-power .tp-label {
    font-size: 11px; letter-spacing: 2px; color: var(--muted);
  }
  .total-power .tp-value {
    font-size: 32px; font-weight: bold; color: var(--accent);
    margin-top: 4px;
  }
  .rail-table {
    width: 100%;
    border-collapse: collapse;
    font-size: 13px;
  }
  .rail-table th {
    text-align: left;
    padding: 8px 12px;
    color: var(--muted);
    font-weight: normal;
    text-transform: uppercase;
    letter-spacing: 1px;
    font-size: 11px;
    border-bottom: 1px solid var(--border);
  }
  .rail-table td {
    padding: 10px 12px;
    border-bottom: 1px solid var(--border);
  }
  .rail-table tr:last-child td { border-bottom: none; }
  .rail-name {
    font-weight: bold;
    color: var(--accent);
    letter-spacing: 1px;
  }
  .rail-warn { color: var(--warn); }
  .rail-bad { color: var(--bad); }

  .adcs-card { grid-column: 1 / -1; min-width: 0; }
  .adcs-summary {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    justify-content: space-between;
    gap: 10px;
    margin-bottom: 14px;
  }
  .adcs-mode { font-size: 24px; color: var(--accent); }
  .adcs-status { font-size: 12px; }
  .adcs-status[data-state="live"] { color: var(--good); }
  .adcs-status[data-state="stale"] { color: var(--warn); }
  .adcs-status[data-state="offline"] { color: var(--bad); }
  .adcs-columns {
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(min(100%, 270px), 1fr));
    gap: 16px;
  }
  .adcs-group { min-width: 0; padding-top: 12px; border-top: 1px solid var(--border); }
  .adcs-group h3 { font-size: 13px; margin: 0 0 12px; }
  .adcs-fields { margin: 0; }
  .adcs-fields > div { margin-bottom: 10px; }
  .adcs-fields dt { color: #9aa6bd; font-size: 12px; margin-bottom: 3px; }
  .adcs-fields dd { font-size: 13px; margin: 0; overflow-wrap: anywhere; }
  .adcs-diagnostics { padding-top: 10px; border-top: 1px solid var(--border); }
  .adcs-diagnostics summary { cursor: pointer; font-size: 13px; }
  .adcs-diagnostics .adcs-columns { margin-top: 12px; gap: 0 16px; }
  @media (max-width: 600px) {
    .grid { grid-template-columns: minmax(0, 1fr); }
    .eps-card { overflow-x: auto; }
  }
</style>
</head>
<body>
  <h1>🛰  FLATSAT GROUND STATION</h1>
  <div class="sub">Live telemetry from OBC | <span id="conn" class="conn-pill">disconnected</span></div>

  <div class="grid">
    <div id="modeBanner" class="mode-banner mode-UNKNOWN">
      <div class="mode-label"><span class="pulse"></span>MISSION MODE</div>
      <div id="modeValue" class="mode-value">---</div>
    </div>

    <div class="panel eps-card">
      <h2>EPS — Power Subsystem</h2>
      <div class="total-power">
        <div class="tp-label">TOTAL POWER</div>
        <div class="tp-value"><span id="eps_total">---</span> W</div>
      </div>
      <table class="rail-table">
        <thead>
          <tr>
            <th>Rail</th>
            <th>Voltage</th>
            <th>Current</th>
            <th>Power</th>
            <th>Status</th>
          </tr>
        </thead>
        <tbody id="rail_rows">
          <tr><td colspan="5" style="color: var(--muted); text-align: center;">no telemetry yet</td></tr>
        </tbody>
      </table>
    </div>

    <div class="panel">
      <h2>System Health</h2>
      <div class="row"><span class="label">Hostname</span><span class="value" id="h_host">---</span></div>
      <div class="row"><span class="label">Uptime (s)</span><span class="value" id="h_uptime">---</span></div>
      <div class="row"><span class="label">CPU load (1m)</span><span class="value" id="h_load">---</span></div>
      <div class="row"><span class="label">Memory used</span><span class="value" id="h_mem">---</span></div>
      <div class="row"><span class="label">Disk used</span><span class="value" id="h_disk">---</span></div>
      <div class="row"><span class="label">CPU temp</span><span class="value" id="h_temp">---</span></div>
    </div>

    <div class="panel">
      <h2>Payload</h2>
      <div class="row"><span class="label">Power</span><span class="value" id="p_power">---</span></div>
      <div class="row"><span class="label">Samples taken</span><span class="value" id="p_samples">---</span></div>
      <div class="row"><span class="label">Last wavelength</span><span class="value" id="p_wl">---</span></div>
      <div class="row"><span class="label">Last intensity</span><span class="value" id="p_int">---</span></div>
    </div>

    <section class="panel adcs-card" aria-labelledby="adcs-title">
      <h2 id="adcs-title">ADCS — Attitude Determination and Control</h2>
      <div class="adcs-summary">
        <div>
          <div class="mode-label">ADCS MODE</div>
          <strong id="adcs_mode" class="adcs-mode">---</strong>
        </div>
        <span id="adcs_status" class="adcs-status" role="status">Waiting for ADCS telemetry</span>
      </div>
      <div class="adcs-columns">
        <div class="adcs-group">
          <h3>Sensors</h3>
          <dl class="adcs-fields">
            <div><dt>Magnetic field X, Y, Z (µT)</dt><dd id="adcs_mag">---</dd></div>
            <div><dt>Gyro X, Y, Z (rad/s)</dt><dd id="adcs_gyro">---</dd></div>
            <div><dt>Sun vector X, Y, Z</dt><dd id="adcs_sun">---</dd></div>
            <div><dt>GNSS lat, lon, height (WGS84)</dt><dd id="adcs_position">---</dd></div>
          </dl>
        </div>
        <div class="adcs-group">
          <h3>Attitude estimate</h3>
          <dl class="adcs-fields">
            <div><dt>Estimator status</dt><dd id="adcs_estimate">---</dd></div>
            <div><dt>Body → ECEF quaternion (w, x, y, z)</dt><dd id="adcs_quaternion">---</dd></div>
            <div><dt>Estimated body rate X, Y, Z (rad/s)</dt><dd id="adcs_rate">---</dd></div>
            <div><dt>Gyro bias X, Y, Z (rad/s)</dt><dd id="adcs_bias">---</dd></div>
          </dl>
        </div>
        <div class="adcs-group">
          <h3>Magnetorquers</h3>
          <dl class="adcs-fields">
            <div><dt>Actuation</dt><dd id="adcs_actuation">---</dd></div>
            <div><dt>Commanded dipole X, Y, Z (A·m²)</dt><dd id="adcs_dipole">---</dd></div>
            <div><dt>Signed PWM X, Y, Z (%)</dt><dd id="adcs_pwm">---</dd></div>
            <div><dt>Torquer current X, Y, Z (mA)</dt><dd id="adcs_current">---</dd></div>
          </dl>
        </div>
      </div>
      <details class="adcs-diagnostics">
        <summary>Packet diagnostics</summary>
        <dl class="adcs-fields adcs-columns">
          <div><dt>Sequence</dt><dd id="adcs_seq">---</dd></div>
          <div><dt>Sensor packet</dt><dd id="adcs_sensor_packet">---</dd></div>
          <div><dt>Sample time (UTC)</dt><dd id="adcs_sample_time">---</dd></div>
          <div><dt>Cycle interval (s)</dt><dd id="adcs_interval">---</dd></div>
          <div><dt>Missed ticks</dt><dd id="adcs_missed">---</dd></div>
          <div><dt>Blanking acknowledged</dt><dd id="adcs_blank">---</dd></div>
          <div><dt>Flight off-to-read (ms)</dt><dd id="adcs_flight_quiet">---</dd></div>
          <div><dt>Simulator quiet interval (ms)</dt><dd id="adcs_sim_quiet">---</dd></div>
        </dl>
      </details>
    </section>

   <div class="panel" style="grid-column: 1 / -1;">
      <h2>Command Interface</h2>
      <div style="color: var(--muted); font-size: 13px; line-height: 1.6;">
        Commands are issued via the OBC command port (TCP 9100).<br>
        From any host on the network: <code style="color: var(--accent);">nc &lt;OBC_IP&gt; 9100</code><br>
        Available commands: <code style="color: var(--text);">STATUS</code>, <code style="color: var(--text);">BEACON</code>, <code style="color: var(--text);">EPS</code>, <code style="color: var(--text);">PAYLOAD_ON</code>, <code style="color: var(--text);">PAYLOAD_OFF</code>, <code style="color: var(--text);">MODE_NOMINAL</code>, <code style="color: var(--text);">MODE_SAFE</code>, <code style="color: var(--text);">HELP</code>
      </div>
    </div>
    <div class="panel events">
      <h2>Events</h2>
      <div id="events"></div>
    </div>
  </div>

<script>
async function poll() {
  try {
    const r = await fetch('/api/state', { cache: 'no-store' });
    if (!r.ok) throw new Error('State request failed');
    const s = await r.json();
    render(s);
  } catch (e) {
    const conn = document.getElementById('conn');
    conn.textContent = 'API error';
    conn.classList.remove('ok');
    renderAdcs(null);
  }
}

function fmtNum(v, decimals) {
  if (v === null || v === undefined) return '---';
  return Number(v).toFixed(decimals);
}

function adcsNumber(value, decimals) {
  return Number.isFinite(value) ? value.toFixed(decimals) : '---';
}

function adcsVector(values, length, decimals, scale = 1) {
  if (!Array.isArray(values) || values.length !== length || !values.every(Number.isFinite)) return '---';
  return values.map(value => (value * scale).toFixed(decimals)).join(', ');
}

function renderAdcs(state) {
  let status = 'waiting';
  if (state === null) {
    status = 'offline';
  } else if (state.last_adcs) {
    // Match the C&DH ADCS command freshness window using ground receipt time.
    status = Number.isFinite(state.adcs_age_s) && state.adcs_age_s <= 2.5 ? 'live' : 'stale';
  }
  const statusText = {
    waiting: 'Waiting for ADCS telemetry',
    live: 'Live ADCS telemetry',
    stale: 'ADCS telemetry stale',
    offline: 'Dashboard data unavailable',
  }[status];
  const statusNode = document.getElementById('adcs_status');
  statusNode.dataset.state = status;
  if (statusNode.textContent !== statusText) statusNode.textContent = statusText;

  const live = status === 'live';
  const adcs = live ? state.last_adcs : {};
  const sensorPacket = adcs.sensor_packet_ok === true;
  // Bits 0–3 indicate magnetometer, gyro, Sun sensor, and GNSS validity.
  const flags = sensorPacket && Number.isInteger(adcs.sensor_flags) ? adcs.sensor_flags : 0;
  const estimate = adcs.estimate_valid === true;
  const current = adcs.torquer_current_valid === true;
  const unavailable = live ? 'Unavailable' : '---';
  const positionValid = (flags & 8) && [adcs.lat_deg, adcs.lon_deg, adcs.height_m].every(Number.isFinite);
  const sampleTime = new Date(Number.isFinite(adcs.sample_unix) ? adcs.sample_unix * 1000 : NaN);
  const values = {
    mode: adcs.mode || '---',
    mag: (flags & 1) ? adcsVector(adcs.magnetic_T, 3, 2, 1e6) : unavailable,
    gyro: (flags & 2) ? adcsVector(adcs.gyro_rad_s, 3, 5) : unavailable,
    sun: (flags & 4) ? adcsVector(adcs.sun_body, 3, 3) : unavailable,
    position: positionValid
      ? `${adcs.lat_deg.toFixed(5)}°, ${adcs.lon_deg.toFixed(5)}°, ${adcs.height_m.toFixed(1)} m`
      : unavailable,
    estimate: live ? (estimate ? 'Valid' : 'Invalid') : '---',
    quaternion: estimate ? adcsVector(adcs.q_body_to_ecef_wxyz, 4, 5) : unavailable,
    rate: estimate ? adcsVector(adcs.estimated_rate_body_rad_s, 3, 5) : unavailable,
    bias: estimate ? adcsVector(adcs.gyro_bias_rad_s, 3, 5) : unavailable,
    actuation: live ? (adcs.actuation_applied === true ? 'Applied' : current ? 'Idle' : 'Unconfirmed') : '---',
    dipole: adcsVector(adcs.dipole_Am2, 3, 5),
    pwm: adcsVector(adcs.signed_pwm, 3, 2, 100),
    current: current ? adcsVector(adcs.torquer_current_A, 3, 2, 1000) : unavailable,
    seq: adcsNumber(adcs.seq, 0),
    sensor_packet: sensorPacket ? 'Valid' : unavailable,
    sample_time: sensorPacket && Number.isFinite(sampleTime.getTime()) ? sampleTime.toISOString() : unavailable,
    interval: adcsNumber(adcs.dt_s, 3),
    missed: adcsNumber(adcs.missed_ticks, 0),
    blank: live ? (adcs.blank_ack === true ? 'Yes' : 'No') : '---',
    flight_quiet: adcs.blank_ack === true ? adcsNumber(adcs.flight_off_to_read_ms, 2) : unavailable,
    sim_quiet: sensorPacket ? adcsNumber(adcs.sim_quiet_ms, 2) : unavailable,
  };
  for (const [field, value] of Object.entries(values)) {
    document.getElementById('adcs_' + field).textContent = value;
  }
}

function render(s) {
  // mode
  const banner = document.getElementById('modeBanner');
  banner.className = 'mode-banner mode-' + (s.mode || 'UNKNOWN');
  document.getElementById('modeValue').textContent = s.mode || '---';

  // connection pill
  const conn = document.getElementById('conn');
  if (s.connected_to_cdh) {
    conn.textContent = 'connected to CDH';
    conn.classList.add('ok');
  } else {
    conn.textContent = 'CDH offline';
    conn.classList.remove('ok');
  }

  // EPS card
  const eps = s.last_eps || {};
  const totalPower = eps.total_power_w;
  document.getElementById('eps_total').textContent = totalPower !== undefined ? Number(totalPower).toFixed(2) : '---';

  const rails = eps.rails || {};
  const thresholds = s.rail_thresholds || {};
  const tbody = document.getElementById('rail_rows');
  if (Object.keys(rails).length === 0) {
    tbody.innerHTML = '<tr><td colspan="5" style="color: var(--muted); text-align: center;">no telemetry yet</td></tr>';
  } else {
    tbody.innerHTML = '';
    for (const [name, r] of Object.entries(rails)) {
      const tr = document.createElement('tr');
      const v = r.voltage_v;
      const i = r.current_a;
      const p = r.power_w;
      const ok = r.ok;
      const minV = thresholds[name];
      const lowVoltage = (ok && v !== null && minV !== undefined && v < minV);
      const cellClass = lowVoltage ? ' class="rail-warn"' : '';
      const status = !ok ? '<span class="rail-bad">ERR</span>'
                  : lowVoltage ? '<span class="rail-warn">LOW</span>'
                  : '<span style="color: var(--good)">OK</span>';
      tr.innerHTML =
        '<td class="rail-name">' + name + '</td>' +
        '<td' + cellClass + '>' + fmtNum(v, 3) + ' V</td>' +
        '<td>' + fmtNum(i, 4) + ' A</td>' +
        '<td>' + fmtNum(p, 3) + ' W</td>' +
        '<td>' + status + '</td>';
      tbody.appendChild(tr);
    }
  }

  // health
  const h = s.last_health || {};
  document.getElementById('h_host').textContent = h.hostname || '---';
  document.getElementById('h_uptime').textContent = h.uptime_seconds ? Math.round(h.uptime_seconds) : '---';
  const la = h.load_average || {};
  document.getElementById('h_load').textContent = la['1min'] !== undefined ? la['1min'].toFixed(2) : '---';
  const mem = h.memory || {};
  document.getElementById('h_mem').textContent = mem.used_percent !== undefined ? mem.used_percent + '%' : '---';
  const disk = h.disk || {};
  document.getElementById('h_disk').textContent = disk.used_percent !== undefined ? disk.used_percent + '%' : '---';
  const temp = h.cpu_temperature;
  document.getElementById('h_temp').textContent = temp ? temp.max_c + '°C' : 'n/a';

  // payload
  const p = s.last_payload || {};
  document.getElementById('p_power').textContent = p.power || '---';
  document.getElementById('p_samples').textContent = p.sample_index !== undefined ? p.sample_index : '---';
  const d = p.data || {};
  document.getElementById('p_wl').textContent = d.wavelength_nm !== undefined ? d.wavelength_nm + ' nm' : '---';
  document.getElementById('p_int').textContent = d.intensity_counts !== undefined ? d.intensity_counts : '---';

  renderAdcs(s);

  // events
  const eDiv = document.getElementById('events');
  eDiv.innerHTML = '';
  (s.events || []).slice().reverse().forEach(ev => {
    const dt = new Date(ev.t * 1000);
    const tStr = dt.toLocaleTimeString();
    const row = document.createElement('div');
    row.className = 'event';
    row.innerHTML = '<span class="t">' + tStr + '</span>' + ev.text;
    eDiv.appendChild(row);
  });
}

setInterval(poll, 1000);
poll();
</script>
</body>
</html>
"""

def main():
    print(f"[gs] starting groundstation v0.2 on port {WEB_PORT}", flush=True)
    threading.Thread(target=cdh_subscriber, daemon=True).start()
    server = ThreadingHTTPServer(("0.0.0.0", WEB_PORT), Handler)
    server.serve_forever()

if __name__ == "__main__":
    main()