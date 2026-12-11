# RockBLOCK 9603 and fs_comms — first beacon implementation

This component adds a NOS Engine UART hardware model and a fifth cFS app,
`fs_comms`. The simulator has a bounded ASCII AT parser. It is a selected subset,
not a complete 9603 emulator. It does not connect to Iridium or incur airtime.

## Installation and use

Replace files with matching paths in the local nos3 folder, adding the new
`components/sentinelbio_rockblock` folder. Preserve any additional local Compose
customizations. The supplied Compose includes the engine input/TTY fix, hostname
health check, time-driver TERM/TTY fix, and FSW message queue sysctl.

Run from nos3:

```sh
make flatsat-stop
make flatsat-build
make flatsat-sim
make flatsat-start
python3 components/sentinelbio_flatsat/tools/ground.py cmd SEND_BEACON
```

The immediate ACK confirms Software Bus routing. It does not confirm a modem
session. Watch `COMMS_REPLY` in the UDP monitor for the eventual result:

```sh
python3 components/sentinelbio_flatsat/tools/ground.py tlm --bind 0.0.0.0
```

After the default five-second session, inspect simulated received messages:

```sh
tail -f cfg/flatsat/generated/nos3/sims/rockblock-mo.jsonl
```

Each JSON line contains timestamp, MOMSN, ASCII, length and exact payload hex.
The adjacent `rockblock-mo.jsonl.uart.jsonl` records AT input/output bytes in hex
and escaped ASCII. Captures append across restarts; compare timestamps.
Capture numeric fields use Boost property_tree JSON string representation.

`BEACON` still only returns the formatted text. `SEND_BEACON` sends one snapshot.
Entering SAFE through a ground mode command, EPS undervoltage, or health autonomy
sends one snapshot. Reissuing MODE_SAFE while already SAFE sends no additional
beacon. Returning to NOMINAL then entering SAFE sends another. The SAFE beacon
contains the trigger-time cache; payload OFF is routed asynchronously, so the
cached payload field may briefly still report ON. It is a snapshot, not an
acknowledgment that all subsystems have completed the SAFE transition.

There is no periodic beacon, durable outbox, retransmission, or priority queue.
One request may be in flight. A second request while busy produces a failure
reply and is dropped. This includes a SAFE request arriving during a session.
The app publishes minimal per-attempt outcomes for debugging; a persistent
transmission-status service is deferred.

## Physical representation

| Connection | Representation |
| --- | --- |
| OBC UART2 TX -> RockBLOCK TXD pin 6 (input) | HWLIB UART handle 2 / NOS bus usart_2 |
| RockBLOCK RXD pin 1 (output) -> OBC UART2 RX | Return direction on the same NOS UART bus |
| GND pin 10 | Common OBC/EPS/modem reference; not a separate simulated wire |
| EPS 5 V -> pin 8 | Additive 5 V EPS load, not power supplied through UART |
| Patch antenna through SMA | antenna-connected Boolean gates session success |

Physical serial backend uses /dev/ttymxc2, 19200 baud, 8N1, raw mode and AT&K0
for three-wire operation. There is no RTS/CTS, RI, NetAv or OnOff GPIO connection.
The Linux serial backend is compiled/tested using a PTY, not on Portenta hardware.
No real UART is opened in NOS3 mode: HWLIB provides the simulated UART transport.

## Protocol and endpoint

Supported: AT, ATE0/ATE1, AT&K0, AT+CSQ, AT+SBDD0, inline and READY-mode
AT+SBDWT, AT+SBDIX. Inline text is limited to 120 bytes; READY mode supports
340 bytes. fs_comms uses READY mode so beacon strings exceeding 120 bytes are
accepted. Success uses SBDIX MO status, not just the trailing OK. Binary SBDWB,
incoming MT messages, ring alerts, subscription/account state and RF framing are
not implemented. Unknown commands return ERROR. The modem retains a single MO
buffer until overwritten/cleared, as distinct from an application outbox.

Edit cfg/flatsat/rockblock-simulator.xml then stop/start to change session-seconds,
network-available, antenna-connected or supply-voltage. No service returns MO=32;
an antenna fault returns MO=33. These are deterministic controls, not orbital
visibility calculations. An invalid configured supply suppresses UART responses.

This is an application/serial/SBD-session simulation. The capture is the exact
application payload accepted by the simulated gateway, not the antenna waveform
or proprietary Iridium over-the-air frames. A future visibility model can drive
availability, latency, loss, gateway delivery and uplink sessions. Reproducing RF
modulation/coding, antenna radiation patterns, Doppler or a link budget requires
additional models and validation; NOS3 does not infer those from an SMA connection.

## EPS coupling

The modem writes its own atomic rockblock-state.txt (separate from payload state)
through FS_ROCKBLOCK_STATE_FILE. EPS reads it during acquisition and adds the
selected RockBLOCK 5 V current. Powered default is idle: 0.05 A. During the
configured session it is transmit: 0.45 A, returning to idle at completion.
The increase is 0.40 A / 2.0 W at 5 V. These are coarse estimates, not a measured
supercapacitor recharge/transmit waveform. A five-second session permits the
one-second EPS sampling to observe it.

The old 1.5 A board-input placeholder was replaced with 0.45 A: the RockBLOCK
9603 board input is current-limited and its supercapacitors supply modem bursts.
The separate supply-voltage setting is an injected modem-power condition. Live
EPS voltage is not yet propagated back to turn the modem off; coupling is currently
one-way current demand. Ground impedance, noise, brownout and startup charging
are not modeled. OBC/payload load estimates from the previous update remain
provisional; payload load modules remain disabled.

## Validation

The protocol test compiles without NOS SDK. Native tests connect real cFE apps
to this exact protocol core through a PTY. Neither test establishes NOS Engine
UART transport ABI/link behavior in the VM. Build and run with the NOS3 image
to verify the complete NOS3 path. No physical Iridium session has been performed.

Primary protocol/wiring references:
- https://docs.groundcontrol.com/iot/rockblock/user-manual/at-commands
- https://docs.groundcontrol.com/iot/rockblock/specification/connectors-wiring
- https://docs.groundcontrol.com/iot/rockblock/user-manual/9603-power-consumption
