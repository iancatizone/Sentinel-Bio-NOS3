#!/usr/bin/env python3
"""Optional transport bridge. Mission state and autonomy remain in fs_cdh."""
import argparse
import json
import queue
import socket
import socketserver
import threading
from fs_protocol import COMMANDS,request
class Stream(socketserver.BaseRequestHandler):
    def handle(self):
        q=queue.Queue(maxsize=16)
        with self.server.lock: self.server.subscribers.add(q)
        self.request.settimeout(2)
        try:
            while not self.server.stop_event.is_set():
                try: line=q.get(timeout=0.5)
                except queue.Empty: continue
                self.request.sendall(line)
        except OSError: pass
        finally:
            with self.server.lock: self.server.subscribers.discard(q)
class Command(socketserver.StreamRequestHandler):
    def handle(self):
        self.request.settimeout(5)
        try:
            for _ in range(100):
                line=self.rfile.readline(4097)
                if not line or len(line)>4096: break
                cmd=line.decode(errors='replace').strip().upper()
                if self.server.payload:
                    code={'ON':1,'OFF':2,'STATUS':3}.get(cmd,127); mid=0x19d3
                else: code=COMMANDS.get(cmd,127); mid=0x19d0
                try: reply=request(self.server.cdh,mid,code)
                except OSError as exc: reply=f'ERR: {exc}'
                self.wfile.write((reply+'\n').encode())
        except OSError: pass
class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address=True; daemon_threads=True
    def __init__(self,addr,handler,cdh,payload=False):
        super().__init__(addr,handler); self.cdh=cdh; self.payload=payload
        self.lock=threading.Lock(); self.subscribers=set(); self.stop_event=threading.Event()

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--bind',default='127.0.0.1'); p.add_argument('--cdh',default='127.0.0.1')
    a=p.parse_args(); servers=[]
    try:
        streams={}
        for port,label in ((9090,'all'),(9000,'health'),(9001,'payload')):
            server=Server((a.bind,port),Stream,a.cdh); servers.append(server); streams[label]=server
        for port,payload in ((9100,False),):
            servers.append(Server((a.bind,port),Command,a.cdh,payload))
        for server in servers: threading.Thread(target=server.serve_forever,daemon=True).start()
        with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as udp:
            udp.bind((a.bind,5012)); udp.settimeout(1)
            print('Legacy gateway ready: telemetry 9090/9000/9001; commands 9100',flush=True)
            while True:
                try: raw,_=udp.recvfrom(8192)
                except socket.timeout: continue
                try: packet=json.loads(raw)
                except (ValueError,UnicodeDecodeError): continue
                if not isinstance(packet,dict): continue
                for label,server in streams.items():
                    if label!='all' and packet.get('source')!=label: continue
                    line=raw+b'\n' if label=='all' else (json.dumps(packet.get('data',{}))+'\n').encode()
                    with server.lock:
                        for q in tuple(server.subscribers):
                            try: q.put_nowait(line)
                            except queue.Full:
                                try: q.get_nowait()
                                except queue.Empty: pass
                                try: q.put_nowait(line)
                                except queue.Full: pass
    except KeyboardInterrupt: pass
    finally:
        for server in servers: server.stop_event.set(); server.server_close()
if __name__=='__main__': main()
