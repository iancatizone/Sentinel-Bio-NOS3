#!/usr/bin/env python3
"""Write a separate minimal COSMOS configuration directory."""
import argparse
from pathlib import Path
import shutil

def main():
    p=argparse.ArgumentParser(description=__doc__); p.add_argument('destination',type=Path)
    a=p.parse_args(); src=Path(__file__).resolve().parents[1]/'gsw'; out=a.destination.resolve()
    if out.exists() and any(out.iterdir()): p.error('destination must be empty or absent')
    shutil.copytree(src/'config',out,dirs_exist_ok=True)
    shutil.copytree(src/'FS_FLATSAT',out/'targets/FS_FLATSAT')
    print(out)
if __name__=='__main__': main()
