#!/usr/bin/env python3
"""Compare the contents of the IOC, read back with ipecmd, with firmware files.

  ipecmd.sh -TPSNAP -P18F57Q84 -GF"$PWD/chip.hex"     (reads only)
  compare_chip.py chip.hex build/io_controller.hex [more.hex ...]

"programmed, not in file" above zero means old code was left in the chip: erase it.
"""
import sys


def load(path):
    """Return {address: byte} of an Intel HEX file."""
    base, memory = 0, {}
    for line in open(path):
        line = line.strip()
        if not line.startswith(":"):
            continue
        record = bytes.fromhex(line[1:])
        if record[3] == 4:
            base = int.from_bytes(record[4:6], "big") << 16
        elif record[3] == 0:
            start = base + record[1] * 256 + record[2]
            memory.update((start + i, b) for i, b in enumerate(record[4:-1]))
    return memory


def main():
    chip = load(sys.argv[1])
    for path in sys.argv[2:]:
        image = load(path)
        wrong = [a for a in image if chip.get(a, 255) != image[a]]
        left = [a for a in chip if a < 0x20000 and a not in image and chip[a] != 255]
        print(f"{path}: {len(wrong)} bytes differ, {len(left)} programmed, not in file"
              + (" -- SAME" if not wrong and not left else ""))
        for name, where in (("differs", wrong), ("left over", left)):
            if where:
                print(f"    {name}: first {min(where):05X}h, last {max(where):05X}h")


if __name__ == "__main__":
    main()
