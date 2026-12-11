import ctypes as C
import importlib.util
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
from fs_protocol import Rail,Eps,Health,Payload,Status,Reply,default_health,default_eps,encode

def reference(name):
    spec=importlib.util.spec_from_file_location('reference_'+name,ROOT/'reference'/(name+'.py'))
    mod=importlib.util.module_from_spec(spec); spec.loader.exec_module(mod); return mod
cdh=reference('cdh')
class CoreTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp=tempfile.TemporaryDirectory(); cls.addClassCleanup(cls.temp.cleanup)
        output=Path(cls.temp.name)/'core.so'
        subprocess.run(['cc','-std=c99','-D_POSIX_C_SOURCE=200809L','-Wall','-Wextra','-Werror','-Wno-address-of-packed-member','-shared','-fPIC','-I'+str(ROOT/'fsw/shared'),str(ROOT/'fsw/shared/fs_core.c'),str(ROOT/'tests/shim.c'),'-lm','-o',str(output)],check=True)
        cls.lib=C.CDLL(str(output))
        definitions={'Test_Reset':([C.c_double],None),'Test_Eps':([C.POINTER(Eps)],C.c_int),
          'Test_Health':([C.POINTER(Health)],C.c_int),'Test_Payload':([C.POINTER(Payload)],None),
          'Test_Mode':([C.c_int],C.c_int),'Test_Status':([C.c_double],C.c_char_p),'Test_Beacon':([C.c_double],C.c_char_p),
          'Test_FormatEps':([C.POINTER(Eps)],C.c_char_p),'Test_Size':([C.c_uint],C.c_size_t),
          'Test_RecentCount':([],C.c_uint),'Test_RecentNext':([],C.c_uint),
          'FS_MakeEps':([C.POINTER(Eps)],None),'FS_MakePayload':([C.POINTER(Payload),C.POINTER(C.c_uint32),C.c_int,C.c_double,C.POINTER(C.c_uint32)],None)}
        for name,(args,result) in definitions.items():
            fn=getattr(cls.lib,name);fn.argtypes=args;fn.restype=result
    def setUp(self):
        self.lib.Test_Reset(100); cdh.state=cdh.MissionState(); cdh.state.boot_time=100
    def status(self): return json.loads(self.lib.Test_Status(120))
    def eps_pair(self,p):
        self.lib.FS_MakeEps(C.byref(p)); data=json.loads(self.lib.Test_FormatEps(C.byref(p)))
        a=self.lib.Test_Eps(C.byref(p))
        with patch.object(cdh,'send_command_to_payload') as send:
            cdh.autonomy_check_eps(data); cdh.state.update_eps(data)
        self.assertEqual(bool(a),bool(send.call_count));self.assertEqual(self.status()['mode'],cdh.state.mode)
    def test_wire_layout_and_checksum(self):
        for i,kind in enumerate((Rail,Eps,Health,Payload,Status,Reply)): self.assertEqual(self.lib.Test_Size(i),C.sizeof(kind))
        from functools import reduce
        from operator import xor
        self.assertEqual(reduce(xor,encode(0x19d0,1)),255)
    def test_each_rail_threshold_and_failed_sensor(self):
        for i,threshold in enumerate((3,4.5,10.8)):
            for value in (threshold,threshold-0.004):
                self.setUp(); p=default_eps();p.Rails[i].VoltageV=value; self.eps_pair(p)
                self.assertEqual(self.status()['mode'],'SAFE' if value<threshold else 'BOOT')
        self.setUp();p=default_eps();p.Rails[0].Ok=0;p.Rails[0].VoltageV=0;self.eps_pair(p)
        self.assertEqual(self.status()['mode'],'BOOT')
    def test_health_thresholds_and_startup_order(self):
        for memory,load in ((90,4),(90.1,0),(20,4.001)):
            self.setUp();p=default_health();p.MemoryUsedPercent=memory;p.Load[0]=load
            result=self.lib.Test_Health(C.byref(p))
            h={'timestamp_unix':0,'memory':{'used_percent':memory},'load_average':{'1min':load}}
            with patch.object(cdh,'send_command_to_payload') as send: cdh.autonomy_check_health(h);cdh.state.update_health(h)
            self.assertEqual(bool(result),bool(send.call_count));self.assertEqual(self.status()['mode'],cdh.state.mode)
            self.assertEqual(self.status()['mode_changes'],cdh.state.mode_changes)
        self.setUp();p=default_eps();p.Rails[0].VoltageV=2.9;self.eps_pair(p)
        self.lib.Test_Health(C.byref(default_health())); self.assertEqual(self.status()['mode'],'SAFE')
    def test_safe_latching_and_ground_override(self):
        p=default_eps();p.Rails[1].VoltageV=4.4;self.eps_pair(p)
        self.eps_pair(default_eps());self.assertEqual(self.status()['mode'],'SAFE')
        self.lib.Test_Mode(1);cdh.state.set_mode('NOMINAL')
        self.assertEqual(self.status()['mode'],'NOMINAL')
        p.Rails[1].VoltageV=4.4;self.eps_pair(p);self.assertEqual(self.status()['mode'],'SAFE')
    def test_cached_status_no_data_and_beacon(self):
        self.assertEqual(self.status()['eps'],None)
        p=default_eps();p.Timestamp=100;self.eps_pair(p)
        with patch.object(cdh.time,'time',return_value=120): original=cdh.state.snapshot()
        self.assertEqual(self.status(),original)
        beacon=self.lib.Test_Beacon(120).decode()
        with patch.object(cdh.time,'time',return_value=120): expected=cdh.format_beacon()
        a=dict(item.split('=') for item in beacon.split(';'));b=dict(item.split('=') for item in expected.split(';'))
        for key in a:
            if key in ('M','PL'): self.assertEqual(a[key],b[key])
            else:self.assertEqual(float(a[key]),float(b[key]))
    def test_recent_buffer_bounded(self):
        for _ in range(125): self.lib.Test_Eps(C.byref(default_eps()))
        self.assertEqual(self.lib.Test_RecentCount(),120);self.assertEqual(self.lib.Test_RecentNext(),5)
    def test_payload_off_on_index_and_spectrum(self):
        p=Payload();idx=C.c_uint32(0);rng=C.c_uint32(1)
        self.lib.FS_MakePayload(C.byref(p),C.byref(idx),0,100,C.byref(rng))
        self.assertEqual((p.PowerOn,p.HasData,p.SampleIndex,idx.value),(0,0,0,0))
        self.lib.FS_MakePayload(C.byref(p),C.byref(idx),1,101,C.byref(rng))
        self.assertEqual((p.PowerOn,p.HasData,p.SampleIndex,idx.value),(1,1,0,1));self.assertEqual(p.WavelengthNm,550)
        self.assertGreater(p.IntensityCounts,1000);self.assertLess(p.IntensityCounts,1100)
        self.lib.FS_MakePayload(C.byref(p),C.byref(idx),0,102,C.byref(rng));self.assertEqual(idx.value,1)
    def test_recorded_eps_numeric_quantities(self):
        from datetime import datetime
        fixture=ROOT/'tests/fixtures/eps.jsonl';count=0
        for line in fixture.read_text().splitlines():
            original=json.loads(line);p=Eps();p.Timestamp=datetime.fromisoformat(original['timestamp']).timestamp()
            for rail,name in zip(p.Rails,('3V3','5V','12V')):
                r=original['rails'][name];rail.Ok=r['ok'];rail.VoltageV=r.get('voltage_v') or 0;rail.CurrentA=r.get('current_a') or 0
                if not rail.Ok:rail.Error=r.get('error','').encode()[:79]
            self.lib.FS_MakeEps(C.byref(p));result=json.loads(self.lib.Test_FormatEps(C.byref(p)))
            self.assertEqual(result['rails'],original['rails']);self.assertEqual(result['total_power_w'],original['total_power_w']);count+=1
        self.assertEqual(count,5544)
if __name__=='__main__':unittest.main()
