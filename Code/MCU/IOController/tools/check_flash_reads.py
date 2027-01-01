#!/usr/bin/env python3
"""Refuse firmware that reads program memory through an address made from an integer.

XC8 turns *(const X *)(uintptr_t)p into a table read with TBLPTRU = 80h, whatever
p points to. If p is a RAM buffer, the result is the flash at the same number.
Empty flash (FFh) can hide that until the image grows over the address; see
docs/XC8-PATCHES.md. Reads of real constants do not use 80h.

Usage: check_flash_reads.py build/io_controller.s
"""
import re
import sys


def forced_reads(lines):
    """Return the functions holding such a read."""
    found, function, armed = [], "?", 0
    for line in lines:
        code = line.split(";")[0].strip()
        label = re.match(r"(_[\w@$]+):", line)
        if label and not label[1].startswith("__"):
            function = label[1][1:]
        if re.match(r"movlw\s+(0x80|080h|128)$", code):
            armed = 8
        elif armed and code:
            armed -= 1
            if re.search(r"\btblptru$", code) and function not in found:
                found.append(function)
    return found


if __name__ == "__main__":
    with open(sys.argv[1], errors="replace") as source:
        bad = forced_reads(source)
    if bad:
        sys.exit("check_flash_reads: ERROR - RAM may be read from flash in: " + ", ".join(bad) +
                 "\n  See docs/XC8-PATCHES.md, host/hub.c.")
    print("check_flash_reads: OK")
