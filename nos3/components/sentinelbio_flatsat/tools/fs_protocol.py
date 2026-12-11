"""FlatSat ABI v1: repository cFE command header 8 B, telemetry header 16 B."""
import ctypes as C
import json
import socket
import struct
from functools import reduce
from operator import xor
class Packed(C.LittleEndianStructure):
    _pack_=1
class Rail(Packed):
    _fields_=[('VoltageV',C.c_double),('CurrentA',C.c_double),('PowerW',C.c_double),('Ok',C.c_uint8),('Error',C.c_char*80)]
class Eps(Packed):
    _fields_=[('Timestamp',C.c_double),('Rails',Rail*3),('TotalPowerW',C.c_double),('SampleCount',C.c_uint32),('ErrorCount',C.c_uint32)]
class Health(Packed):
    _fields_=[('Timestamp',C.c_double),('UptimeSeconds',C.c_double),('Hostname',C.c_char*64),('Load',C.c_double*3),
              ('MemoryTotalKb',C.c_uint64),('MemoryAvailableKb',C.c_uint64),('MemoryUsedPercent',C.c_double),
              ('DiskTotalBytes',C.c_uint64),('DiskFreeBytes',C.c_uint64),('DiskUsedPercent',C.c_double),
              ('CpuMaxC',C.c_double),('CpuAverageC',C.c_double),('CpuZoneCount',C.c_uint32),('CpuTemperatureValid',C.c_uint8)]
class Payload(Packed):
    _fields_=[('Timestamp',C.c_double),('SampleIndex',C.c_uint32),('WavelengthNm',C.c_double),('IntensityCounts',C.c_double),('PowerOn',C.c_uint8),('HasData',C.c_uint8)]
class Status(Packed):
    _fields_=[('Timestamp',C.c_double),('UptimeSeconds',C.c_double),('HealthAgeSeconds',C.c_double),('PayloadAgeSeconds',C.c_double),
              ('CommandCount',C.c_uint32),('CommandErrorCount',C.c_uint32),('ModeChanges',C.c_uint32),
              ('Mode',C.c_uint8),('HealthPresent',C.c_uint8),('PayloadPresent',C.c_uint8),('EpsPresent',C.c_uint8),('Eps',Eps)]
class Reply(Packed):
    _fields_=[('CommandCount',C.c_uint32),('Code',C.c_uint16),('Success',C.c_uint8),('Text',C.c_char*2048)]
COMMANDS={'NOOP':0,'STATUS':1,'BEACON':2,'MODE_SAFE':3,'MODE_NOMINAL':4,'PAYLOAD_ON':5,'PAYLOAD_OFF':6,'EPS':7,'HELP':8,'SEND_BEACON':9}
# Sentinel Bio ADCS
COMMANDS.update(ADCS=20, ADCS_SAFE=21, ADCS_DETUMBLE=22, ADCS_SUN=23, ADCS_NADIR=24)
TLM={0x09d0:('CDH',Status),0x09d1:('EPS',Eps),0x09d2:('HEALTH',Health),0x09d3:('PAYLOAD',Payload),0x09d4:('REPLY',Reply),0x09d5:('PAYLOAD_REPLY',Reply),0x09d6:('COMMS_REPLY',Reply)}
def encode(mid,code,payload=b''):
    if not 0<=code<128: raise ValueError('function code must be 0..127')
    raw=bytearray(struct.pack('>HHHBB',mid,0xc000,len(payload)+1,code,0)+payload)
    raw[7]=reduce(xor,raw,0)^0xff
    return bytes(raw)
def request(host,mid,code,payload=b'',timeout=3):
    with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as s:
        s.settimeout(timeout); s.connect((host,5010)); s.send(encode(mid,code,payload))
        return s.recv(4096).decode().strip()
def value(v):
    if isinstance(v,bytes): return v.decode(errors='replace')
    if isinstance(v,C.Array): return [value(x) for x in v]
    if isinstance(v,C.Structure): return {key:value(getattr(v,key)) for key,_ in v._fields_}
    return v
def decode(raw):
    if len(raw)<16: raise ValueError('short telemetry')
    mid,_,length=struct.unpack('>HHH',raw[:6])
    if length+7!=len(raw) or mid not in TLM: raise ValueError('unknown MID or inconsistent length')
    name,kind=TLM[mid]
    if len(raw)!=16+C.sizeof(kind): raise ValueError('telemetry payload ABI mismatch')
    return {'packet':name,'data':value(kind.from_buffer_copy(raw[16:]))}
def default_health():
    p=Health(); p.Hostname=b'portenta-x8-sim'; p.MemoryTotalKb=2001548; p.MemoryAvailableKb=1600312
    p.MemoryUsedPercent=20; p.DiskTotalBytes=14586617856; p.DiskFreeBytes=10685046784; p.DiskUsedPercent=26.7
    p.Load[:]=[0.00341796875,0.00830078125,0]; p.CpuMaxC=p.CpuAverageC=62; p.CpuZoneCount=1; p.CpuTemperatureValid=1
    return p
def default_eps():
    p=Eps()
    for r,v in zip(p.Rails,(3.3,5.,12.)): r.VoltageV=v; r.Ok=1
    p.Rails[1].CurrentA=0.4
    return p
