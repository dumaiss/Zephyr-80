#!/usr/bin/env python3
"""Compile the actual foreground HID producers, queue and wire handlers for the host.

The GPIO latch is a byte. USB report delivery and command framing are supplied
by the test. The separate lane suite covers CRC, grants, and SIO sampling.
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def between(source, first, last):
    start = source.index(first)
    return source[start:source.index(last, start)]


def routine(source, signature):
    return between(source, signature, "\n}") + "\n}\n"


def build(directory):
    hid = (ROOT / "src/ioc_hid.c").read_text()
    handlers = (ROOT / "src/handlers.c").read_text()
    sync = (ROOT / "src/external_sync.c").read_text()
    assert "case CMD_HID_SERVICE:" in (ROOT / "src/dispatch.c").read_text()
    source = """
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ioc_frame.h"
#include "ioc_hid.h"
#define CTSB_ASSERTED 0
#define CTSB_IDLE 1
static unsigned CTSB_LAT;
static uint8_t other_addr;
"""
    source += between(hid, "#define MOUSE_REPORT_ID", "static uint16_t usb_task_calls")
    source += between(hid, "#define HID_INPUT_QUEUE_SIZE", "static uint8_t caps_lock")
    source += between(hid, "static uint8_t mouse_released", "uint8_t hid_pending(void)")
    for sig in ("uint8_t hid_pending(", "static void input_doorbell_update(", "void hid_notify(",
                "static void input_drop(", "static bool input_reserve(", "static void input_put_unchecked(",
                "static void input_put_byte(", "uint8_t hid_input_get(", "uint8_t hid_input_queued(",
                "uint8_t hid_input_dropped(", "void hid_mouse_take("):
        source += routine(hid, sig)
    source += routine(sync, "static bool is_command_class(")
    for sig in ("static void mouse_payload(", "void handler_hid_mouse(", "void handler_hid_service("):
        source += routine(handlers, sig)
    source += "\nstatic void reset(void) {\n" + between(hid, "    input_head               =", "    caps_lock                =") + "}\n"
    source += "static void unplug(void) {\n" + between(hid, "        other_addr = 0u;", "\n    }") + "\n}\n"
    source += "static void report_mouse(uint8_t *report, unsigned len) {\n"
    source += between(hid, "        if (len == MOUSE_REPORT_LEN", "\n    }\n") + "\n}\n"
    source += (ROOT / "tools/test_hid_service.c").read_text()
    path = directory / "hid.c"
    path.write_text(source)
    binary = directory / "test_hid_service"
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-O1",
                    "-I", str(ROOT / "include"), str(path), "-o", str(binary)], check=True)
    return binary


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run([build(Path(tmp))], check=True)
