"""Native cFE + actual modem protocol over PTY: no NOS transport is claimed."""
import json
import os
from pathlib import Path
import pty
import shutil
import socket
import subprocess
import sys
import tempfile
import time
NOS=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(NOS/'components/sentinelbio_flatsat/tools'))
from fs_protocol import request, COMMANDS, decode, default_health

def main():
    harness=sys.argv[1]
    with tempfile.TemporaryDirectory(prefix='fs-comms-') as temp:
        work=Path(temp); shutil.copytree(NOS/'fsw/build-flatsat-native/exe/cpu1',work/'cpu1')
        master,slave=pty.openpty(); capture=work/'capture.txt'
        env=dict(os.environ,FS_COMMS_UART=os.ttyname(slave),FS_EPS_BACKEND='sim',FS_HEALTH_BACKEND='sim',FS_BIND='127.0.0.1',FS_GROUND_IP='127.0.0.1')
        procs=[]
        with open(work/'runtime.log','w+') as log, socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as tlm:
            tlm.bind(('127.0.0.1',5011)); tlm.settimeout(.1)
            def cmd(name): return request('127.0.0.1',0x19d0,COMMANDS[name],timeout=.5)
            def wait(fn,seconds=10):
                end=time.monotonic()+seconds
                while time.monotonic()<end:
                    try:
                        val=fn()
                        if val:return val
                    except (OSError,ValueError): pass
                    time.sleep(.02)
                raise AssertionError('timeout')
            def lines():return capture.read_text().splitlines() if capture.exists() else []
            try:
                procs.append(subprocess.Popen([harness,str(capture)],stdin=master,stdout=master,stderr=log))
                procs.append(subprocess.Popen(['./core-cpu1','-R','PO'],cwd=work/'cpu1',env=env,stdout=log,stderr=log))
                wait(lambda:json.loads(cmd('STATUS'))['mode']=='NOMINAL')
                time.sleep(1.2); assert not lines(), 'unexpected periodic beacon'
                assert cmd('SEND_BEACON').startswith('ACK:')
                assert cmd('SEND_BEACON').startswith('ACK:')
                def busy_reply():
                    p=decode(tlm.recvfrom(8192)[0]); return p if p['packet']=='COMMS_REPLY' and 'busy:' in p['data']['Text'] else None
                wait(busy_reply)
                wait(lambda:len(lines())==1)
                assert 'M=NOMINAL;' in lines()[0] and ';V5=5' in lines()[0]
                def outcome():
                    p=decode(tlm.recvfrom(8192)[0]); return p if p['packet']=='COMMS_REPLY' and p['data']['Success'] else None
                wait(outcome)
                cmd('MODE_SAFE'); wait(lambda:len(lines())==2)
                assert 'M=SAFE;' in lines()[1]
                cmd('MODE_SAFE'); time.sleep(1.2); assert len(lines())==2, 'duplicate SAFE beacon'
                cmd('MODE_NOMINAL'); health=default_health(); health.MemoryUsedPercent=95
                request('127.0.0.1',0x19d2,1,bytes(health)); wait(lambda:len(lines())==3)
                assert 'M=SAFE;' in lines()[2]
                print('PASS: explicit beacon, exact payload at modem, busy drop, completion reply, no periodic send, one beacon per commanded/autonomous SAFE entry')
            except Exception:
                log.flush(); print((work/'runtime.log').read_text()[-7000:]); raise
            finally:
                for proc in reversed(procs):
                    proc.terminate()
                    try:proc.wait(timeout=3)
                    except subprocess.TimeoutExpired:proc.kill(); proc.wait()
                os.close(master); os.close(slave)
if __name__=='__main__':main()
