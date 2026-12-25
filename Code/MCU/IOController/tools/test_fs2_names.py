#!/usr/bin/env python3
"""UNLINK and RENAME close the handles on their file and no others.

Builds src/fs2.c with the firmware's FatFs for the PC and runs it
(test_fs2_names.c) on a FAT16 and a FAT32 image, then checks each volume."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
for tool in ("cc", "mkfs.fat", "fsck.fat"):
    if shutil.which(tool) is None:
        sys.exit(f"test_fs2_names: {tool} is not installed")
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "test_fs2_names"
    fatfs = root / "third_party/fatfs"
    subprocess.run(["cc", "-std=gnu99", "-O1", "-g", "-fsanitize=address,undefined",
                    "-I", str(root / "include"), "-I", str(fatfs), "-o", str(exe),
                    str(root / "tools/test_fs2_names.c"), str(root / "src/fs2.c"),
                    str(fatfs / "ff.c")], check=True)
    for bits, megabytes in ((16, 32), (32, 64)):
        image = Path(tmp) / f"fat{bits}.img"
        with image.open("wb") as f:
            f.truncate(megabytes << 20)
        subprocess.run(["mkfs.fat", "-F", str(bits), "-s", "1", str(image)] if bits == 32
                       else ["mkfs.fat", "-F", "16", str(image)],
                       check=True, stdout=subprocess.DEVNULL)
        run = subprocess.run([str(exe), str(image)], capture_output=True, text=True)
        fsck = subprocess.run(["fsck.fat", "-n", str(image)], capture_output=True, text=True)
        if run.returncode or fsck.returncode:
            sys.exit(f"FAT{bits}:\n{run.stdout}{run.stderr}{fsck.stdout}{fsck.stderr}")
        print(f"PASS: FAT{bits}: UNLINK and RENAME with open handles, {run.stdout.strip()}, volume clean")
