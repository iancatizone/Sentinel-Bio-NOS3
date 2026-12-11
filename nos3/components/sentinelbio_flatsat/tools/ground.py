#!/usr/bin/env python3
"""Send cFS commands or decode FlatSat UDP telemetry without COSMOS."""
import argparse
import json
import socket
from fs_protocol import COMMANDS,request,decode,default_health,default_eps

def main():
    p=argparse.ArgumentParser(description=__doc__); p.add_argument('--host',default='127.0.0.1')
    sub=p.add_subparsers(dest='action',required=True)
    cmd=sub.add_parser('cmd'); cmd.add_argument('command',choices=list(COMMANDS))
    health=sub.add_parser('health'); health.add_argument('--memory',type=float,default=20); health.add_argument('--load',type=float,default=0.1); health.add_argument('--temperature',type=float,default=62)
    eps=sub.add_parser('eps'); eps.add_argument('--v3',type=float,default=3.3); eps.add_argument('--v5',type=float,default=5); eps.add_argument('--v12',type=float,default=12); eps.add_argument('--failed-rail',type=int,choices=(0,1,2))
    reset=sub.add_parser('reset'); reset.add_argument('subsystem',choices=('health','eps'))
    tlm=sub.add_parser('tlm'); tlm.add_argument('--bind',default='127.0.0.1'); tlm.add_argument('--count',type=int,default=0)
    a=p.parse_args()
    if a.action=='cmd': print(request(a.host,0x19d0,COMMANDS[a.command]))
    elif a.action=='health':
        data=default_health(); data.MemoryUsedPercent=a.memory; data.MemoryAvailableKb=int(data.MemoryTotalKb*(1-a.memory/100))
        data.Load[0]=a.load; data.CpuMaxC=data.CpuAverageC=a.temperature
        print(request(a.host,0x19d2,1,bytes(data)))
    elif a.action=='eps':
        data=default_eps()
        for r,v in zip(data.Rails,(a.v3,a.v5,a.v12)): r.VoltageV=v
        if a.failed_rail is not None: data.Rails[a.failed_rail].Ok=0; data.Rails[a.failed_rail].Error=b'injected acquisition failure'
        print(request(a.host,0x19d1,1,bytes(data)))
    elif a.action=='reset': print(request(a.host,0x19d2 if a.subsystem=='health' else 0x19d1,2))
    else:
        with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as s:
            s.bind((a.bind,5011)); count=0
            while not a.count or count<a.count:
                raw,_=s.recvfrom(8192)
                try: print(json.dumps(decode(raw)),flush=True); count+=1
                except ValueError as exc: print(str(exc),flush=True)
if __name__=='__main__': main()
