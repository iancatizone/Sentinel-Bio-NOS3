#!/usr/bin/env python3
"""Set the ADCS bench environment, send C&DH commands, or watch raw TCP telemetry."""
import argparse
from datetime import datetime
import json
import socket
import sys
from pathlib import Path


def admin(host, message):
    with socket.create_connection((host,9202), timeout=3) as sock:
        sock.sendall((message+"\n").encode("ascii"))
        with sock.makefile("r", encoding="ascii") as stream:
            line = stream.readline(4096).strip()
        if not line or line.startswith("ERR"):
            raise ValueError(line or "device simulator closed the connection")
        return json.loads(line)


def iso_utc(text):
    stamp = datetime.fromisoformat(text.replace("Z", "+00:00"))
    if stamp.utcoffset() is None:
        raise ValueError("supply an explicit timezone such as Z")
    return stamp.timestamp()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="127.0.0.1")
    commands = parser.add_subparsers(dest="action", required=True)
    commands.add_parser("status", help="inspect simulator truth and current")
    position = commands.add_parser("position", help="set WGS84 geodetic latitude, longitude and height")
    for field in ("lat_deg","lon_deg","height_m"):
        position.add_argument(field, type=float)
    position.add_argument("--utc", help="ISO date/time with Z, or 'now' to use the host clock")
    attitude = commands.add_parser("pose", help="set body-to-NED yaw, pitch and roll in degrees")
    attitude.add_argument("angles", nargs=3, type=float)
    attitude.add_argument("--rate", nargs=3, type=float, metavar=("WX","WY","WZ"))
    eclipse = commands.add_parser("sunlight")
    eclipse.add_argument("value", choices=("on","off"))
    patch = commands.add_parser("scenario", help="apply a JSON scenario update")
    patch.add_argument("json_file", type=Path)
    watch = commands.add_parser("watch", help="consume the same TCP stream as C&DH")
    watch.add_argument("--count", type=int, default=0)
    mode = commands.add_parser("mode", help="send a mode request through C&DH")
    mode.add_argument("value", choices=("safe","detumble","sun","nadir"))
    commands.add_parser("packet", help="get the latest ADCS packet cached by C&DH")
    args = parser.parse_args()
    try:
        action=args.action
        if action=="watch":
            with socket.create_connection((args.host,9200),timeout=4) as sock:
                with sock.makefile("r",encoding="ascii") as stream:
                    for i,line in enumerate(stream,start=1):
                        print(json.dumps(json.loads(line)),flush=True)
                        if args.count and i>=args.count:
                            return
            if args.count:
                raise ValueError("telemetry stream ended before the requested packet count")
            return
        if action in ("mode","packet"):
            sys.path.insert(0,str(Path(__file__).resolve().parent.parent/"tools"))
            from fs_protocol import COMMANDS, request
            key="ADCS_"+args.value.upper() if action=="mode" else "ADCS"
            reply=request(args.host,0x19d0,COMMANDS[key])
            print(reply)
            if reply.startswith(("ERR","REJ")):
                sys.exit(1)
            return
        if action=="status":
            update="STATUS"
        else:
            if action=="position":
                data={"position":[args.lat_deg,args.lon_deg,args.height_m]}
                if args.utc:
                    data["utc"]=None if args.utc=="now" else iso_utc(args.utc)
            elif action=="pose":
                data={"yaw_pitch_roll_deg":args.angles}
                if args.rate is not None:
                    data["rates_rad_s"]=args.rate
            elif action=="sunlight":
                data={"sunlight":args.value=="on"}
            else:
                data=json.loads(args.json_file.read_text())
            update=json.dumps(data,allow_nan=False)
        print(json.dumps(admin(args.host,update),indent=2))
    except (OSError, ValueError) as error:
        parser.exit(1,f"{error}\n")


if __name__=="__main__":
    main()
