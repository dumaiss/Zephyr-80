"""Build an SDK guest and exercise eight FILEs through MAME's real IOC core.

Run with --mame, --sdk (an extracted KonaOS SDK), --image (console-serial
system image) and --output (disposable build/card/log directory).
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import card_backends


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("mame", "sdk", "image", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    out = args.output.resolve()
    build = out / "build-guest"
    build.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(HERE / "capacity.c", build / "capacity.c")
    (build / "Makefile").write_text(
        "include $(KOS_SDK_ROOT)/mk/kos.mk\n"
        "$(eval $(call exe_program,capacity,.,capacity.c,STACK=512))\n"
        ".DEFAULT_GOAL := all\nall: capacity\n")
    command = ["make", "-j1", "KOS_SDK_ROOT=" + str(args.sdk.resolve())]
    result = subprocess.run(command, cwd=build, capture_output=True, text=True)
    (out / "build.log").write_text("$ " + " ".join(command) + "\n" + result.stdout + result.stderr)
    if result.returncode:
        return result.returncode
    card = out / "card"
    card.mkdir(exist_ok=True)
    exe = build / "build/user/capacity.exe"
    shutil.copyfile(exe, card / "CAPACITY.EXE")
    data = bytes((i * 13 + (i >> 8) + 7) & 255 for i in range(20004))
    (card / "CAP.BIN").write_bytes(data)
    expected = "capacity: eight FILE cursors, ninth refusal, all-slot reuse PASS"
    ok, code, log, command, traces = card_backends.mame_run(
        args.mame, args.image, out / "run", "card-shell", ["-carddir", str(card)],
        120, 180, [("capacity", [expected])], "/> ")
    (out / "guest.log").write_text(log)
    identities = {str(p): hashlib.sha256(p.read_bytes()).hexdigest()
                  for p in (args.mame, args.image, exe, HERE / "capacity.c", HERE / "capacity.py")}
    passed = ok and "capacity: FAIL" not in log and (card / "CAP.BIN").read_bytes() == data
    (out / "result.json").write_text(json.dumps(dict(
        passed=passed, exit=code, command=command, identities=identities,
        fixture_sha256=hashlib.sha256(data).hexdigest(), fixture_bytes=len(data), traces=traces), indent=2) + "\n")
    print("PASS" if passed else "FAIL", expected)
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
