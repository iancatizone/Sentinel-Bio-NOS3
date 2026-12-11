# FlatSat ground definitions

UDP commands: port 5010. Raw CCSDS telemetry: port 5011. Legacy CDH JSON mirror:
port 5012. Payloads are little-endian, packed; CCSDS headers are network-order.
The repository's command header is 8 bytes and telemetry header is 16 bytes.
A compile-time guard prevents silently building against a different header option.
Python/C structure sizes are compared in regression tests.

| App | Command MID | Telemetry MID |
|---|---|---|
| CDH | 0x19D0 | 0x09D0 |
| EPS | 0x19D1 | 0x09D1 |
| Health | 0x19D2 | 0x09D2 |
| Payload | 0x19D3 | 0x09D3 |
| CDH reply | — | 0x09D4 |
| Payload status reply | — | 0x09D5 |
| Comms (internal beacon request) | 0x19D4 | — |
| Comms session reply | — | 0x09D6 |

SEND_BEACON is CDH function code 9. COMMS_REPLY uses the same reply structure as
CDH and payload replies. Its Success field describes the completed attempt.
The immediate CDH ACK only confirms routing. Internal beacon requests carry a
341-byte NUL-terminated text array and are created by CDH, not by ground ingress.

EPS/health codes are NOOP=0, SET_INPUT=1, RESET_INPUT=2. SET_INPUT has the complete
packed FS_Eps or FS_Health record as its body; acquisition timestamps are set by
the receiving app. SET_INPUT is enabled only for the selected simulated backend.
The CLI supplies named injection options and validates through the app. Payload
codes are NOOP=0, ON=1, OFF=2, STATUS=3. The typed status reply shows the current
sample counter without advancing it. CDH command codes are in BEHAVIOR.md.

`tools/ground.py` is the tested ground client; `tlm` decodes all typed packets to
JSON. Only one listener can own a given UDP telemetry port. The optional bridge
listens on 5012, so it can run beside the typed telemetry monitor on 5011.

`FS_FLATSAT/cmd_tlm` contains generated COSMOS definitions and `config` a separate
minimal server configuration. To prepare a standalone config without altering the
stock targets, run from `nos3`:

```sh
python3 components/sentinelbio_flatsat/tools/install_ground.py gsw/cosmos/config-flatsat
```

Use that configuration directory with your installed COSMOS command/telemetry
server. Its single interface sends to localhost 5010 and reads 5011, with no radio,
CryptoLib, debug-interface or stock mission target. `wire_layout.json` lists the
exact offsets/sizes. Regenerate after a deliberate ABI change using
`tools/generate_ground.py`. No-argument command definitions include fixed checksums
for their fixed header values; changing the sequence/header requires recalculating
the checksum. Injection records are sent by the CLI, not partially editable COSMOS
records with potentially inconsistent defaults.

The COSMOS definitions are generated and checked for size/offset consistency, but
have not been loaded in a COSMOS server here. The real cFE command/telemetry path
and original web dashboard have been exercised by the integration test.
