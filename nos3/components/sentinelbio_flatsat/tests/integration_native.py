#!/usr/bin/env python3
"""Run the actual five cFS modules, command routing, TCP and legacy dashboard."""
import argparse
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
from fs_protocol import COMMANDS,request,decode,default_health,default_eps,encode

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe',type=Path,default=ROOT.parents[1]/'fsw/build-flatsat-native/exe/cpu1')
    parser.add_argument('--report',type=Path)
    args=parser.parse_args(); checks=[]; processes=[]
    def checked(label): checks.append(label); print('PASS:',label,flush=True)
    with tempfile.TemporaryDirectory(prefix='flatsat-integration-') as tmp:
        work=Path(tmp); shutil.copytree(args.exe,work/'cpu1'); cwd=work/'cpu1'
        env=dict(os.environ,FS_BIND='127.0.0.1',FS_GROUND_IP='127.0.0.1',FS_EPS_BACKEND='sim',FS_HEALTH_BACKEND='sim')
        with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as telemetry,open(work/'runtime.log','w+') as log:
            telemetry.bind(('127.0.0.1',5011));telemetry.settimeout(0.1)
            def start(command,where=cwd):
                process=subprocess.Popen(command,cwd=where,env=env,stdout=log,stderr=subprocess.STDOUT)
                processes.append(process);return process
            def status(): return json.loads(request('127.0.0.1',0x19d0,1,timeout=0.2))
            def eventually(fn,timeout=8):
                end=time.monotonic()+timeout
                while time.monotonic()<end:
                    try:
                        value=fn()
                        if value:return value
                    except (OSError,ValueError):pass
                    time.sleep(0.04)
                raise AssertionError('Timed out waiting for condition')
            def packet(name,predicate=lambda p:True,timeout=8):
                def get():
                    raw,_=telemetry.recvfrom(8192);p=decode(raw)
                    return p['data'] if p['packet']==name and predicate(p['data']) else None
                return eventually(get,timeout)
            def mode(name): return eventually(lambda:status()['mode']==name)
            def cmd(name):return request('127.0.0.1',0x19d0,COMMANDS[name])
            try:
                cfs=start(['./core-cpu1','-R','PO'])
                eventually(lambda:status()['last_eps_present'] and status()['mode']=='NOMINAL')
                checked('real cFE OPERATIONAL; cached EPS; BOOT to NOMINAL')
                packet('HEALTH'); packet('PAYLOAD');packet('EPS')
                checked('all typed subsystem telemetry decodes using the shared ABI')
                with socket.create_connection(('127.0.0.1',9002),timeout=2) as tcp:
                    with tcp.makefile('rb') as stream:
                        p=json.loads(stream.readline(4096)); assert p['rails']['5V']['voltage_v']==5
                checked('fs_eps TCP 9002 exports legacy JSON')
                assert cmd('PAYLOAD_ON').startswith('ACK:')
                packet('PAYLOAD',lambda p:p['PowerOn']==1 and p['HasData']==1)
                assert cmd('MODE_SAFE')=='ACK: mode SAFE'; mode('SAFE')
                packet('PAYLOAD',lambda p:p['PowerOn']==0 and p['HasData']==0)
                assert cmd('PAYLOAD_ON').startswith('REJ:')
                checked('ground SAFE turns payload OFF and rejects PAYLOAD_ON')
                request('127.0.0.1',0x19d3,3)
                reply=packet('PAYLOAD_REPLY',lambda p:p['Success']==1)
                assert 'STATUS: power=OFF samples=' in reply['Text']
                assert 'SEND_BEACON' in cmd('HELP')
                assert 'total_power=' in cmd('EPS')
                checked('direct cFS payload STATUS and cached CDH HELP/EPS replies')
                cmd('MODE_NOMINAL');mode('NOMINAL')
                eps=default_eps();eps.Rails[1].VoltageV=4.4
                request('127.0.0.1',0x19d1,1,bytes(eps));mode('SAFE')
                request('127.0.0.1',0x19d1,2)
                packet('EPS',lambda p:p['Rails'][1]['VoltageV']==5)
                assert status()['mode']=='SAFE'
                checked('EPS undervoltage enters SAFE; healthy readings do not auto-recover')
                cmd('MODE_NOMINAL')
                eps=default_eps();eps.Rails[0].Ok=0;eps.Rails[0].VoltageV=0;eps.Rails[0].Error=b'injected failure'
                request('127.0.0.1',0x19d1,1,bytes(eps))
                packet('EPS',lambda p:p['Rails'][0]['Ok']==0)
                assert status()['mode']=='NOMINAL'
                request('127.0.0.1',0x19d1,2)
                checked('failed rail remains invalid and does not masquerade as low voltage')
                health=default_health();health.MemoryUsedPercent=95;health.MemoryAvailableKb=int(health.MemoryTotalKb*0.05)
                request('127.0.0.1',0x19d2,1,bytes(health));mode('SAFE')
                packet('HEALTH',lambda p:p['MemoryUsedPercent']==95)
                request('127.0.0.1',0x19d2,2)
                packet('HEALTH',lambda p:p['MemoryUsedPercent']==20,timeout=8)
                assert status()['mode']=='SAFE';cmd('MODE_NOMINAL');mode('NOMINAL')
                checked('controllable health backend triggers SAFE at >90%; reset and explicit recovery work')
                before=status()['command_count']
                raw=bytearray(encode(0x19d0,3));raw[7]^=1
                with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as udp:udp.sendto(raw,('127.0.0.1',5010))
                time.sleep(0.1)
                after=status();assert after['command_count']==before+1 and after['mode']=='NOMINAL'
                checked('malformed UDP checksum rejected without executing command')
                start([sys.executable,str(ROOT/'tools/legacy_gateway.py')])
                start([sys.executable,str(ROOT/'reference/groundstation.py')])
                def dashboard():
                    with urllib.request.urlopen('http://127.0.0.1:8080/api/state',timeout=0.3) as reply:return json.load(reply)
                eventually(lambda:dashboard().get('last_eps') is not None,timeout=8)
                with urllib.request.urlopen(urllib.request.Request('http://127.0.0.1:8080/api/command',data=b'{"cmd":"BEACON"}',headers={'Content-Type':'application/json'}),timeout=2) as reply:
                    assert 'M=NOMINAL' in json.load(reply)['response']
                checked('original web dashboard receives all-subsystem stream and BEACON command reply')
                assert cfs.poll() is None
                log.flush(); log.seek(0); text=log.read()
                loaded=[line for line in text.splitlines() if 'CFE_ES_ParseFileEntry: Loading file:' in line]
                assert len(loaded)==5,loaded
                checked('startup loads exactly five mission apps and no unrelated FlatSat programs')
            finally:
                for process in reversed(processes):
                    process.terminate()
                    try:process.wait(timeout=2)
                    except subprocess.TimeoutExpired:process.kill();process.wait()
                log.flush();log.seek(0);runtime=log.read()
                if args.report:
                    args.report.parent.mkdir(parents=True,exist_ok=True)
                    args.report.write_text(json.dumps({'passed':len(checks),'checks':checks},indent=2)+'\n')
                    args.report.with_suffix('.log').write_text(runtime)
    print(f'{len(checks)} end-to-end checks passed',flush=True)
if __name__=='__main__':main()
