#!/usr/bin/env python3
"""Generate COSMOS dictionaries and a machine-readable wire layout from ctypes."""
import ctypes as C
import json
from pathlib import Path
from fs_protocol import TLM,COMMANDS,encode
ROOT=Path(__file__).resolve().parents[1]
def fields(kind,prefix='',base=0):
    for name,field in kind._fields_:
        offset=base+getattr(kind,name).offset
        label=prefix+name.upper()
        if issubclass(field,C.Structure): yield from fields(field,label+'_',offset)
        elif issubclass(field,C.Array) and field._type_!=C.c_char:
            for i in range(field._length_):
                item=field._type_; start=offset+i*C.sizeof(item)
                if issubclass(item,C.Structure): yield from fields(item,f'{label}_{i}_',start)
                else: yield f'{label}_{i}',start,C.sizeof(item),('FLOAT' if item==C.c_double else 'UINT')
        else: yield label,offset,C.sizeof(field),('STRING' if issubclass(field,C.Array) else 'FLOAT' if field==C.c_double else 'UINT')
def main():
    folder=ROOT/'gsw'/'FS_FLATSAT'/'cmd_tlm'; folder.mkdir(parents=True,exist_ok=True)
    telemetry=[]; layout={}
    for mid,(name,kind) in TLM.items():
        telemetry.extend([f'TELEMETRY FS_FLATSAT {name} LITTLE_ENDIAN "FlatSat ABI v1 {name}"',
          f'  ID_ITEM CCSDS_STREAMID 0 16 UINT 0x{mid:04X} "Stream ID" BIG_ENDIAN',
          '  ITEM CCSDS_SEQUENCE 16 16 UINT "Sequence" BIG_ENDIAN',
          '  ITEM CCSDS_LENGTH 32 16 UINT "CCSDS length" BIG_ENDIAN'])
        members=[]
        for field,offset,size,type_ in fields(kind):
            telemetry.append(f'  ITEM {field} {(16+offset)*8} {size*8} {type_} "{field}"')
            members.append({'name':field,'byte_offset':16+offset,'bytes':size,'type':type_})
        layout[name]={'mid':mid,'packet_bytes':16+C.sizeof(kind),'fields':members}
    (folder/'fs_tlm.txt').write_text('\n'.join(telemetry)+'\n')
    commands=[]
    def command(name,mid,code):
        checksum=encode(mid,code)[7]
        commands.extend([f'COMMAND FS_FLATSAT {name} LITTLE_ENDIAN "{name}"',
            f'  APPEND_PARAMETER CCSDS_STREAMID 16 UINT 0x{mid:04X} 0x{mid:04X} 0x{mid:04X} "Stream ID" BIG_ENDIAN',
            '  APPEND_PARAMETER CCSDS_SEQUENCE 16 UINT 49152 49152 49152 "Sequence" BIG_ENDIAN',
            '  APPEND_PARAMETER CCSDS_LENGTH 16 UINT 1 1 1 "Length" BIG_ENDIAN',
            f'  APPEND_PARAMETER CCSDS_FC 8 UINT {code} {code} {code} "Function code"',
            f'  APPEND_PARAMETER CCSDS_CHECKSUM 8 UINT {checksum} {checksum} {checksum} "Fixed no-argument packet checksum"'])
    for name,code in COMMANDS.items(): command(name,0x19d0,code)
    for name,mid in (('EPS',0x19d1),('HEALTH',0x19d2)):
        command(name+'_NOOP',mid,0); command(name+'_RESET_INPUT',mid,2)
    for name,code in (('ON',1),('OFF',2),('STATUS',3)): command('PAYLOAD_'+name+'_DIRECT',0x19d3,code)
    (folder/'fs_cmd.txt').write_text('\n'.join(commands)+'\n')
    (ROOT/'gsw'/'wire_layout.json').write_text(json.dumps(layout,indent=2)+'\n')
if __name__=='__main__': main()
