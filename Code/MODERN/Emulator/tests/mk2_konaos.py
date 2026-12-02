"""The `mk2-konaos` case of tests/run.py: KonaOS on the Mk2 machine.

The KonaOS Mk2 production image (`make BOARD=mk2`: build-mk2/konaos-mk2.bin)
on `zephyr80mk2`, its V9958/HID console driven by keys and read off the
screen (mk2_konaos.lua), with a card folder holding the Mk2 placement probe
(build-mk2/sys/user/placetest.exe), PCMPlay built here from its sources
(UserSoftware/PCMPlay) with the standalone Mk2 SDK, and a one-second
16 kHz PCM file:

  shell   boot to the card's prompt (the first control write after reset
          finds pass mode), `echo`, placetest (far calls across two far
          segments and a timer event in far code), PCMPlay on the
          real-time interrupt to `Playback complete.` with no underruns,
          `reboot` (the IO controller's reset command), the second boot's
          first control write again over pass mode, its prompt and `echo`.

The manifest records the command, the inputs and their hashes, the font's
provenance and the PCMPlay build."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tarfile
import time

import card_backends
import guest_font
import mame_args

HERE = Path(__file__).resolve().parent
PROBES = {"mk2-konaos": ("shell",)}

RATE, SAMPLES, TITLE = 16000, 16000, b"Mk2 tone"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def pcm(rate, samples, title):
    """A KonaOS PCM v1 file (KonaOS tools/pcmconv.py pack_header): the
    512-byte header, then unsigned 8-bit mono samples."""
    header = bytearray(512)
    struct.pack_into("<4sBBBBIIIIHHI", header, 0, b"KPCM", 1, 0, 1, 8, rate, samples, samples, 512, 512, 0, 0)
    header[32:32 + len(title)] = title
    return bytes(header) + bytes(((i * 7) ^ (i >> 8)) & 0xFF for i in range(samples))


def build_pcmplay(sources, sdk, work):
    """PCMPlay from its sources against the Mk2 SDK tarball, out of tree."""
    player = work / "PCMPlay"
    if player.exists():
        shutil.rmtree(player)
    player.mkdir(parents=True)
    shutil.copy(sources / "Makefile", player)
    shutil.copytree(sources / "src", player / "src")
    with tarfile.open(sdk) as tar:
        name = tar.getnames()[0].split("/")[0]
    command = ["make", "-C", str(player), "KOS_JOBS=1", f"KOS_SDK_ARCHIVE={sdk}", f"KOS_SDK_ROOT=build/{name}", "all"]
    result = subprocess.run(command, capture_output=True, text=True)
    log = "$ " + " ".join(command) + "\n" + result.stdout + result.stderr
    exe = player / "build" / "user" / "pcmplay.exe"
    return (exe.read_bytes() if result.returncode == 0 and exe.is_file() else None), log, command


def run_shell(mame, inputs, case_dir):
    case_dir.mkdir(parents=True, exist_ok=True)
    pcmplay, build_log, build = build_pcmplay(inputs["pcmplay"].parent, inputs["mk2sdk"], case_dir / "build")
    if pcmplay is None:
        return False, 1, build_log + "DIAG PCMPlay did not build\n", build, {}
    sample = pcm(RATE, SAMPLES, TITLE)
    card = case_dir / "card"
    if card.exists():
        shutil.rmtree(card)
    tree = {"/PLACE.EXE": inputs["mk2place"].read_bytes(), "/PCMPLAY.EXE": pcmplay, "/T.PCM": sample}
    card_backends.fill_folder(card, tree)
    run_dir = case_dir / "run"
    run_dir.mkdir(parents=True, exist_ok=True)
    deadline, wall = 120, 400
    image = inputs["mk2"]
    command = [str(mame.resolve()), "zephyr80mk2", "-noreadconfig", "-skip_gameinfo", "-video", "none", "-sound", "none",
               "-nothrottle", "-seconds_to_run", str(deadline + 2),
               "-cfg_directory", str(run_dir / "cfg"), "-nvram_directory", str(run_dir / "nvram"),
               "-state_directory", str(run_dir / "sta"), "-snapshot_directory", str(run_dir / "snap"),
               "-flash", str(image), "-carddir", str(card),
               "-autoboot_script", str(HERE / "harness.lua"), "-autoboot_delay", "0", *mame_args.EXTRA]
    environment = dict(os.environ, HARNESS_CASE="mk2-konaos", HARNESS_SCRIPT=str(HERE / "mk2_konaos.lua"),
                       HARNESS_DIR=str(run_dir), HARNESS_DEADLINE=str(deadline), HARNESS_PROMPT="/> ")
    font = guest_font.write("konaos-mk2", Path(image), run_dir / "font.bin")
    environment["HARNESS_FONT"] = str(run_dir / "font.bin")
    manifest = {"body": "mk2-konaos", "command": command,
                "flash": {"path": str(image), "sha256": sha(Path(image).read_bytes())},
                "card": {name: sha(data) for name, data in tree.items()}, "pcmplay_build": build, "font": font,
                "limits": {"emulated_seconds": deadline, "wall_seconds": wall},
                "environment": {k: v for k, v in environment.items() if k.startswith("HARNESS_")}}
    (run_dir / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    start = time.monotonic()
    try:
        result = subprocess.run(command, env=environment, capture_output=True, text=True, timeout=wall)
        code, log = result.returncode, result.stdout + result.stderr
    except subprocess.TimeoutExpired as exc:
        code = 124
        log = (exc.stdout or b"").decode(errors="replace") + f"\nWALL TIMEOUT after {wall} seconds; MAME killed\n"
    log = build_log + log + f"RUN wall {time.monotonic() - start:.3f} s\n"
    (run_dir / "mame.log").write_text(log)
    verdicts = [line for line in log.splitlines() if re.match(r"(PASS|FAIL) harness mk2-konaos: ", line)]
    ok = code == 0 and len(verdicts) == 1 and verdicts[0].startswith("PASS")
    return ok, code, log, command, {"card": str(card), "transcript": str(run_dir / "transcript.txt")}


def run(case, mame, inputs, output, cases=None):
    output.mkdir(parents=True, exist_ok=True)
    results = []
    for probe in cases or PROBES[case]:
        case_dir = output / probe
        if case_dir.exists():
            shutil.rmtree(case_dir)
        start = time.monotonic()
        ok, code, log, command, info = run_shell(mame, inputs, case_dir)
        wall = time.monotonic() - start
        (output / f"{probe}.log").write_text(log)
        lines = log.splitlines()
        emulated = [float(m) for m in re.findall(r"^TRACE emulated ([0-9.]+) s", log, re.M)]
        results.append({"case": probe, "pass": ok, "exit": code, "wall_seconds": round(wall, 3),
                        "emulated_seconds": round(sum(emulated), 6) if emulated else None,
                        "verdict": " / ".join(line for line in lines if re.match(r"(PASS|FAIL)( harness)? ", line)) or None,
                        "traces": [line for line in lines if line.startswith(("TRACE ", "RUN wall"))],
                        "diagnostics": [line for line in lines if line.startswith("DIAG ")],
                        "log": str(output / f"{probe}.log"), "command": command, **info})
    (output / "results.json").write_text(json.dumps(results, indent=2) + "\n")
    return results
