#!/usr/bin/env python3
"""Host geometry test for the native charge screen (issue #1, 2026-12-06).

Compiles device/roc/h700-common/charger/roc_charge_screen.c with the host
compiler, runs its --selftest renderer, and diffs all six rendered frames
against the committed charge_{0..5}.raw.gz assets byte for byte. The on-device
painter must reproduce those exact pixels: the 12-04 on-device validation
(permissive charge boot) was done with these frames, so any rendering change
would invalidate that evidence.

Run:  python3 tools/test_charge_screen_geometry.py
"""

from __future__ import annotations

import argparse
import gzip
import hashlib
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
SOURCE = REPO / "android/h700-android10/device/roc/h700-common/charger/roc_charge_screen.c"
FRAMES_DIR = REPO / "android/h700-android10/device/roc/h700-common/charger"
LEVELS = range(6)
FRAME_BYTES = 640 * 480 * 4


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="cc", help="host C compiler")
    args = parser.parse_args()

    if shutil.which(args.cc) is None:
        print(f"FAIL: compiler {args.cc} not found")
        return 2

    with tempfile.TemporaryDirectory(prefix="charge-screen-geometry-") as tmp:
        work = Path(tmp)
        binary = work / "roc_charge_screen_host"
        compile_cmd = [args.cc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                       "-I", str(SOURCE.parent), str(SOURCE), "-o", str(binary)]
        result = subprocess.run(compile_cmd, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True)
        if result.returncode != 0:
            print("FAIL: host compile failed")
            print(result.stdout)
            return 1

        result = subprocess.run([str(binary), "--selftest", str(work)],
                                stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True)
        if result.returncode != 0:
            print("FAIL: --selftest failed")
            print(result.stdout)
            return 1

        failures = 0
        for level in LEVELS:
            asset = FRAMES_DIR / f"charge_{level}.raw.gz"
            reference = gzip.decompress(asset.read_bytes())
            rendered = (work / f"level_{level}.bgra").read_bytes()
            if len(rendered) != FRAME_BYTES:
                print(f"FAIL: level {level}: rendered {len(rendered)} bytes, "
                      f"expected {FRAME_BYTES}")
                failures += 1
                continue
            if rendered != reference:
                differing = sum(1 for a, b in zip(rendered, reference) if a != b)
                print(f"FAIL: level {level}: {differing} bytes differ from "
                      f"{asset.name} (sha256 {hashlib.sha256(reference).hexdigest()[:16]}…)")
                failures += 1
            else:
                print(f"ok: level {level} byte-identical to charge_{level}.raw.gz")

    if failures:
        print(f"FAIL: {failures} level(s) differ")
        return 1
    print("PASS: all 6 levels byte-identical")
    return 0


if __name__ == "__main__":
    sys.exit(main())
