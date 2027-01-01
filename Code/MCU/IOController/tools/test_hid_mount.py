#!/usr/bin/env python3
"""Run the production mount callback: which slot does each HID interface get?"""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "src/ioc_hid.c").read_text()
start = source.index("void tuh_hid_mount_cb(")
callback = source[start:source.index("\n}", start) + 3]

TEST = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#define HID_ITF_PROTOCOL_KEYBOARD 1
#define HID_ITF_PROTOCOL_MOUSE 2
#define HID_LED_NUM_LOCK 1u
#define F310_VID 0x046d
#define F310_DIRECTINPUT_PID 0xc216
#define CONTROLLER_LATCH_PORTS 2u
#define GAMEPAD_SLOT_NONE 0xffu
static uint8_t hid_mount_calls, hid_mount_daddr, hid_mount_inst, hid_mount_proto, hid_arm_ok;
static uint16_t hid_mount_vid, hid_mount_pid;
static uint8_t gamepad_addr[2], gamepad_instance[2], gamepad_first_arm[2];
static uint32_t gamepad_next_poll_ms[2];
static bool gamepad_report_pending[2];
static uint16_t gamepad_reports[2], gamepad_last_len[2];
static uint8_t other_addr, other_instance;
static uint16_t other_reports, other_last_len;
static uint8_t keyboard_addr, keyboard_instance, keyboard_speed, keyboard_last[8];
static uint16_t keyboard_reports;
static uint8_t caps_lock, num_lock, repeat_key, led_report;
static bool led_dirty;
static uint8_t protocol, armed;
static uint8_t tuh_hid_interface_protocol(uint8_t d, uint8_t i) { (void)d; (void)i; return protocol; }
static bool tuh_vid_pid_get(uint8_t d, uint16_t *v, uint16_t *p) { (void)d; *v = 0x3938; *p = 0x1283; return true; }
static uint8_t gamepad_slot_for(uint8_t d, uint8_t i) { (void)d; (void)i; return GAMEPAD_SLOT_NONE; }
static bool tuh_hid_receive_report(uint8_t d, uint8_t i) { (void)d; armed |= (uint8_t)(1u << i); return true; }
static int tuh_speed_get(uint8_t d) { (void)d; return 0; }
@CALLBACK@
static void plug(uint8_t instance, uint8_t proto) { protocol = proto; tuh_hid_mount_cb(1, instance, 0, 0); }
static void clear(void) { keyboard_addr = other_addr = armed = 0; keyboard_instance = other_instance = 9; }
static void is(uint8_t keyboard, uint8_t mouse) {
    assert(keyboard_addr == 1 && keyboard_instance == keyboard);
    assert(other_addr == 1 && other_instance == mouse);
    assert(armed == 3);
}
int main(void) {
    clear(); plug(0, 1); plug(1, 2); is(0, 1);      /* the dongle on the board */
    clear(); plug(0, 2); plug(1, 1); is(1, 0);      /* mouse first */
    clear(); plug(0, 0); plug(1, 0); is(0, 1);      /* neither says what it is */
    clear(); plug(0, 2); assert(keyboard_addr == 0 && other_addr == 1 && armed == 1);
    puts("test_hid_mount: PASS (keyboard and mouse get their slots in either order)");
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    c, binary = Path(tmp) / "mount.c", Path(tmp) / "mount"
    c.write_text(TEST.replace("@CALLBACK@", callback))
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-Wno-unused-but-set-variable",
                    str(c), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
