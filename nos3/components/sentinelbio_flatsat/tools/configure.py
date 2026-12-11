#!/usr/bin/env python3
"""Generate an isolated FlatSat mission; does not overwrite stock cfg/build."""
import argparse
import json
import re
from pathlib import Path
import shutil
import xml.etree.ElementTree as ET

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--target',choices=('nos3','native','portenta'),default='nos3')
    args=parser.parse_args()
    nos=Path(__file__).resolve().parents[3]
    src=nos/'cfg/nos3_defs'; out=nos/'cfg/flatsat/generated'/args.target
    defs=out/'nos3_defs'; shutil.copytree(src,defs,dirs_exist_ok=True)
    # cFE mission directory is named by MISSION_DEFS, with a nos3_defs subdirectory.
    support='hwlib' if args.target=='nos3' else ''
    system={'nos3':'amd64-nos3','native':'amd64-posix','portenta':'aarch64-portenta'}[args.target]
    (defs/'targets.cmake').write_text(f'''set(MISSION_NAME "SentinelBioFlatSat")
set(SPACECRAFT_ID 42)
set(MISSION_GLOBAL_APPLIST {support} sentinelbio_flatsat/fsw/cfs)
set(MISSION_CPUNAMES cpu1)
set(cpu1_PROCESSORID 1)
set(cpu1_SYSTEM {system})
set(cpu1_FILELIST cfe_es_startup.scr)
set(FS_EPS_BACKEND_DEFAULT {'sim' if args.target=='native' else 'linux'})
set(FS_HEALTH_BACKEND_DEFAULT {'linux' if args.target=='portenta' else 'sim'})
''')
    # Sentinel Bio ADCS
    adcs_apps=['fs_adcs'] if args.target in ('nos3','native') else []
    startup=[]
    if support: startup.append('CFE_LIB, hwlib, hwlib_Init, HW_LIB, 0, 0, 0x0, 0;')
    for i,app in enumerate(('cdh','eps','health','payload','comms')):
        startup.append(f'CFE_APP, fs_{app}, FS_{app.upper()}_AppMain, FS_{app.upper()}, {60+i}, 65536, 0x0, 0;')
    if adcs_apps:
        startup.append('CFE_APP, fs_adcs, FS_ADCS_AppMain, FS_ADCS, 65, 65536, 0x0, 0;')
    startup.append('!')
    (defs/'cpu1_cfe_es_startup.scr').write_text('\n'.join(startup)+'\n')
    # pc-linux wall-clock timers supply housekeeping cadence; SCH and other mission
    # apps are absent. nos-linux retains NOS time underneath the same application loops.
    # Feature-test version belongs to the custom app targets, not stock HWLIB:
    # hwlib/sim/src/libsocket.c selects its own POSIX version.
    (defs/'arch_build_custom.cmake').write_text('''add_compile_options(-std=c99 -Wall -Wno-address-of-packed-member -D_DEFAULT_SOURCE)
if(CFE_SYSTEM_PSPNAME STREQUAL "nos-linux")
  include("${CMAKE_CURRENT_LIST_DIR}/arch_nos3_dependencies.cmake")
endif()
''')
    shutil.copyfile(src/'arch_build_custom.cmake',defs/'arch_nos3_dependencies.cmake')
    shutil.copyfile(nos/'cfg/flatsat/toolchain-aarch64-portenta.cmake',defs/'toolchain-aarch64-portenta.cmake')
    # The upstream all-subsystem XML contains malformed tags in disabled models.
    # Parse only the common block and the exact two retained simulator blocks.
    source=(nos/'cfg/sims/nos3-simulator.xml').read_text()
    common=re.search(r'<common>.*?</common>',source,re.S).group()
    allowed={'time','sentinelbio_flatsat_eps_sim','sentinelbio_rockblock_sim'}
    blocks=[block for block in re.findall(r'<simulator>.*?</simulator>',source,re.S)
            if re.search(r'<name>(.*?)</name>',block).group(1) in allowed]
    blocks=[b for b in blocks if '<name>time</name>' in b]+[(nos/'cfg/flatsat/eps-simulator.xml').read_text().split('?>',1)[-1].strip()]
    blocks.append((nos/'cfg/flatsat/rockblock-simulator.xml').read_text())
    if len(blocks)!=3:
        raise RuntimeError('Expected time, EPS, and RockBLOCK simulators')
    tree=ET.ElementTree(ET.fromstring('<nos3-configuration>'+common+'<simulators>'+''.join(blocks)+'</simulators></nos3-configuration>'))
    for conn in tree.getroot().iter('nos-connection-string-override'):
        conn.text='tcp://nos-engine-server:12001'
    ET.indent(tree,space='  ')
    (out/'sims').mkdir(exist_ok=True)
    tree.write(out/'sims/nos3-simulator.xml',encoding='unicode',xml_declaration=True)
    for name in ('nos_engine_server_config.json','sim_log_config.xml'):
        shutil.copyfile(nos/'cfg/sims'/name,out/'sims'/name)
    manifest={'target':args.target,'apps':['fs_cdh','fs_eps','fs_health','fs_payload','fs_comms']+adcs_apps,'libraries':[support] if support else [],
              'simulators':sorted(allowed) if args.target=='nos3' else [],'system':system}
    (out/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
    if args.target == 'nos3':
        manifest['bench_services'] = ['adcs-sim']
        (out/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
    print(out)
if __name__=='__main__': main()
