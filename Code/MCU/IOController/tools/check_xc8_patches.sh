#!/bin/sh
# Fail the build if the TinyUSB XC8 patch set is missing or has drifted.
#
# The patches are one commit on a fork branch, not scattered edits, so their
# presence is checkable.  Losing one during a vendor refresh does not break the
# build -- it breaks enumeration, intermittently, on hardware.  Converting that
# into a build error is the whole point of this script.
#
# Everything named xc8_saved_* is correctness storage.  Calls whose storage is
# missing are found in the finished build by tools/check_overlays.py; this script
# names what was lost, before the build.
# See docs/XC8-PATCHES.md.
set -eu

TUSB=${1:-third_party/tinyusb}

if [ ! -d "$TUSB/src" ]; then
    echo "check_xc8_patches: $TUSB not present (submodule not initialised?)" >&2
    exit 1
fi

fail=0
check() {
    # $1 = file, $2 = symbol/marker, $3 = what it protects
    if ! grep -q -- "$2" "$TUSB/$1" 2>/dev/null; then
        echo "  MISSING: $2" >&2
        echo "           in $1 -- $3" >&2
        fail=1
    fi
}

# Correctness storage: each written before a nested call XC8's static-auto
# overlay would clobber, and read straight back into live state after it.
check src/host/usbh.c          _xc8_queue_event        "event copied before the nested FIFO call"
check src/host/usbh.c          xc8_saved_itf       "desc_itf preserved across driver->open()"
check src/host/hub.c           xc8_saved_hub_ep    "hub endpoint address preserved across tuh_edpt_open()"
check src/host/hub.c           xc8_saved_hub_daddr "hub device address preserved across tuh_edpt_open()"
check src/class/hid/hid_host.c xc8_saved_hid_itf   "HID object pointer preserved across endpoint open"
check src/class/hid/hid_host.c xc8_saved_hid_ep_addr    "HID endpoint address preserved across endpoint open"
check src/class/hid/hid_host.c xc8_saved_hid_ep_mps     "HID packet size and boot-report fallback"
check src/class/hid/hid_host.c xc8_saved_hid_next_desc  "next descriptor pointer preserved across endpoint open"
check src/class/hid/hid_host.c xc8_saved_hid_report_type   "report descriptor type preserved across endpoint open"
check src/class/hid/hid_host.c xc8_saved_hid_report_len_lo "report descriptor length preserved across endpoint open"
check src/class/hid/hid_host.c xc8_saved_hid_desc_itf   "interface descriptor preserved across endpoint open"
check src/class/hid/hid_host.c xc8_saved_hid_ep_idx     "endpoint counter preserved across endpoint open"
check src/class/hid/hid_host.c xc8_saved_close_idx      "close loop preserved across the unmount callback"
check src/class/hid/hid_host.c "p_hid->epin_size = 8;"  "a zero packet size is never submitted"
check src/host/hub.c           xc8_saved_hub_itf_num    "hub interface number preserved across tuh_edpt_open()"
check src/host/usbh.c          xc8_saved_open_ep        "endpoint descriptor preserved across tu_edpt_validate()"
check src/host/usbh.c          xc8_saved_rm_hub_addr    "hub address preserved while a device is removed"

# Structural workarounds that are not variables.
check src/common/tusb_fifo.h   "defined(__XC8)"        "FIFO bit-fields replaced: XC8 rejects >8-bit bit-field bases"
check src/tusb.c               "defined(__XC8)"        "weak tusb_time_delay_ms_api compiled out; the port supplies it"

# A RAM buffer read through (const X *)(uintptr_t) is read from flash by XC8.
# It works while flash is empty at that address, and breaks as the image grows.
# tools/check_flash_reads.py looks for the same thing in the machine code.
if grep -nE "\*\(\(const [A-Za-z_0-9]+ ?\*\) ?\(uintptr_t\)" "$TUSB"/src/host/*.c \
        "$TUSB"/src/class/hid/hid_host.c "$TUSB"/src/portable/analog/max3421/*.c >&2; then
    echo "  WRONG: RAM read through a const pointer made from an integer (see above)" >&2
    fail=1
fi

if [ "$fail" -ne 0 ]; then
    echo "check_xc8_patches: ERROR - XC8 correctness patches are missing or undone." >&2
    echo "  A refresh that drops these still BUILDS; it fails on hardware," >&2
    echo "  intermittently, during enumeration.  See docs/XC8-PATCHES.md." >&2
    exit 1
fi

echo "check_xc8_patches: OK (20 correctness workarounds present)"
