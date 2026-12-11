import json
from pathlib import Path
import re
import subprocess
import sys
import unittest
import xml.etree.ElementTree as ET
ROOT=Path(__file__).resolve().parents[1]
NOS=ROOT.parents[1]
class ProfileTests(unittest.TestCase):
    def test_allowlist_for_every_target(self):
        for target in ('native','nos3','portenta'):
            subprocess.run([sys.executable,str(ROOT/'tools/configure.py'),'--target',target],check=True,capture_output=True)
            out=NOS/'cfg/flatsat/generated'/target
            manifest=json.loads((out/'manifest.json').read_text())
            # Sentinel Bio ADCS
            self.assertEqual(manifest['apps'],['fs_cdh','fs_eps','fs_health','fs_payload','fs_comms']+(['fs_adcs'] if target!='portenta' else []))
            script=(out/'nos3_defs/cpu1_cfe_es_startup.scr').read_text()
            apps=re.findall(r'^CFE_APP,\s*(\w+),',script,re.M)
            self.assertEqual(apps,manifest['apps']);self.assertTrue(script.endswith('!\n'))
            self.assertEqual('hwlib' in script,target=='nos3')
            sim=ET.parse(out/'sims/nos3-simulator.xml')
            self.assertEqual({s.findtext('name') for s in sim.getroot().find('simulators')},{'time','sentinelbio_flatsat_eps_sim','sentinelbio_rockblock_sim'})
    def test_message_ids_unique_and_no_existing_collision(self):
        header=(ROOT/'fsw/shared/fs_interface.h').read_text()
        values=re.findall(r'^#define FS_\w+MID\s+(0x[0-9A-Fa-f]+)',header,re.M)
        self.assertEqual(len(values),len(set(values)))
        # Existing mission sources use many headers; exclude new component itself,
        # generated build artifacts and temporary user source copies.
        for folder in (NOS/'cfg/nos3_defs',NOS/'components/sentinelbio_flatsat_eps'):
            for path in folder.rglob('*.h'):
                content=path.read_text(errors='replace')
                for value in values:self.assertNotRegex(content,r'\b'+value+r'\b')
    def test_ground_layout_matches_protocol(self):
        sys.path.insert(0,str(ROOT/'tools'))
        from fs_protocol import TLM
        import ctypes as C
        layout=json.loads((ROOT/'gsw/wire_layout.json').read_text())
        for mid,(name,kind) in TLM.items():
            self.assertEqual(layout[name]['mid'],mid)
            self.assertEqual(layout[name]['packet_bytes'],16+C.sizeof(kind))
if __name__=='__main__':unittest.main()
