#!/usr/bin/env python3
"""Package cross-built files; never connects to or modifies hardware."""
import argparse
from pathlib import Path
import tarfile

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('output',type=Path);a=p.parse_args()
    nos=Path(__file__).resolve().parents[3];root=nos/'fsw/build-flatsat-portenta/exe'
    if not (root/'cpu1/core-cpu1').is_file():p.error('Build the portenta target first')
    with tarfile.open(a.output,'w:gz') as tar:
        tar.add(root/'cpu1',arcname='cpu1')
        tar.add(nos/'cfg/flatsat/sentinelbio-flatsat.service',arcname='sentinelbio-flatsat.service')
    print(a.output.resolve())
if __name__=='__main__':main()
