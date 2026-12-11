#!/usr/bin/env python3
"""Add live ADCS telemetry to the existing Sentinel Bio FlatSat dashboard."""

import argparse
import ast
from pathlib import Path
import shutil
import subprocess
import tempfile


DASHBOARD = Path("components/sentinelbio_flatsat/reference/groundstation.py")
PATCH = Path(__file__).with_name("groundstation.patch").resolve()


def apply_patch(path, *options):
    return subprocess.run(
        ["patch", "--force", "--fuzz=0", "--no-backup-if-mismatch",
         "--reject-file=-", "--input", str(PATCH), *options, str(path)],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
    )


def install(dashboard, check):
    original = dashboard.read_bytes()
    normalized = original.replace(b"\r\n", b"\n")
    with tempfile.TemporaryDirectory(dir=None if check else dashboard.parent) as temporary:
        staged = Path(temporary) / dashboard.name
        staged.write_bytes(normalized)
        if apply_patch(staged, "--reverse", "--dry-run").returncode == 0:
            print("ADCS dashboard panel is already installed.")
            return
        result = apply_patch(staged)
        if result.returncode:
            raise ValueError(f"Patch did not match {dashboard}:\n{result.stdout.strip()}")
        updated = staged.read_bytes()
        ast.parse(updated, filename=str(dashboard))
        if check:
            print(f"Ready to update {dashboard}")
            return

        if b"\r\n" in original and b"\n" not in original.replace(b"\r\n", b""):
            staged.write_bytes(updated.replace(b"\n", b"\r\n"))
        shutil.copymode(dashboard, staged)
        if dashboard.read_bytes() != original:
            raise ValueError(f"{dashboard} changed during installation. Run the installer again.")
        with tempfile.NamedTemporaryFile(dir=dashboard.parent, prefix="groundstation.py.before-adcs-",
                                         suffix=".bak", delete=False) as backup:
            backup.write(original)
        staged.replace(dashboard)
        print(f"Updated {dashboard}")
        print(f"Backup saved to {backup.name}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("nos3", type=Path, nargs="?", default=Path.cwd(), help="NOS3 checkout")
    parser.add_argument("--check", action="store_true", help="check the patch without applying it")
    args = parser.parse_args()
    try:
        install((args.nos3 / DASHBOARD).resolve(strict=True), args.check)
    except (OSError, ValueError, SyntaxError) as error:
        parser.exit(1, f"ADCS dashboard install: {error}\n")


if __name__ == "__main__":
    main()
