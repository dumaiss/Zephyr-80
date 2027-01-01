# TinyUSB XC8 patch set

Which changes to the vendored TinyUSB tree are **correctness workarounds for the
XC8 compiler**, and why. The bring-up counters that used to sit among them
(`usbh_xc8_*`) were removed on 2027-01-01, so every `__XC8` block that is left is
needed.

Losing a compiler workaround during a vendor refresh reintroduces intermittent
enumeration failures that are much harder to rediscover than to document. That
is the whole reason this file exists.

## Provenance — better than the review assumed

The review expected "scattered edits inside `third_party/tinyusb`". They are
not scattered. The patch set is already isolated:

| | |
|---|---|
| Vendored as | a git **submodule**, not a copy |
| Fork | `https://github.com/dumaiss/tinyusb.git` |
| Branch | `zephyr80-xc8-max3421` (pushed to the fork) |
| Upstream base | `hathach/tinyusb` tag **0.20.0** |
| The patch | `55b0d86f9` "Support XC8 PIC18 MAX3421E host with hub and HID" and the commits after it |

So the complete patch set is recoverable at any time with:

```sh
git -C third_party/tinyusb diff 3af1bec1a HEAD
```

A refresh is a rebase of these commits onto a newer tag, not a re-derivation.

## Two faults that build cleanly and fail on the board

### Shared variables

XC8 gives the variables of a function fixed addresses, and lets two functions
share an address when neither can run inside the other. It works that out from
the call graph. TinyUSB calls its drivers and callbacks through tables of
function pointers, and XC8 does not follow those when it places variables. So a
function can share memory with one that it calls, and its pointer or index has
another value after the call.

The cure is storage that is never shared: a `static` variable, written before
the call and read back after it. That is safe here because USB runs from the
main loop only, and these functions never run inside themselves. In TinyUSB these
variables are named `xc8_saved_*`. In `src/ioc_hid.c` they are plain `static`
variables with a comment.

`tools/check_overlays.py` looks for the fault in every finished build, and the
build fails if it finds one. On 2027-01-01 it found 18 such calls in firmware 77.
They include:

- `hidh_close()` cleared memory through a pointer that the unmount callback had
  overwritten, on every unplug;
- `hidh_open()` lost its descriptor and its loop counter, which matters for an
  interface with two endpoints;
- `process_removed_device()` lost the hub address it compares against;
- `hub_open()` stored the hub's interface number from a lost pointer.

| Storage | File | Kept across |
|---|---|---|
| `_xc8_queue_event`, `xc8_saved_queue_in_isr` | `host/usbh.c` | the FIFO call in `queue_event()` |
| `xc8_saved_itf` | `host/usbh.c` | `driver->open()` |
| `xc8_saved_open_daddr`, `_open_ep` | `host/usbh.c` | `tu_edpt_validate()` |
| `xc8_saved_rm_hub_addr`, `_rm_hub_port` | `host/usbh.c` | the unmount callback and `driver->close()` |
| `xc8_saved_hub_ep`, `_hub_daddr`, `_hub_itf_num` | `host/hub.c` | `tuh_edpt_open()` |
| `xc8_saved_status_daddr` | `host/hub.c` | `usbh_edpt_xfer()` |
| `xc8_saved_hid_*` | `class/hid/hid_host.c` | `tuh_edpt_open()` in `hidh_open()` |
| `xc8_saved_close_daddr`, `_close_idx` | `class/hid/hid_host.c` | the unmount callback |
| `xc8_saved_rx_daddr`, `_rx_ep` | `class/hid/hid_host.c` | `usbh_edpt_xfer()` |
| `xc8_saved_unlock_*`, `xc8_saved_conn_*` | `portable/.../hcd_max3421.c` | the chip-select call, queueing the removal |

### RAM read from flash

See `host/hub.c` below. `tools/check_flash_reads.py` refuses it in every build.

## Correctness changes by file

Hunks that change program behaviour under XC8 and must survive any refresh.

### `common/tusb_fifo.h`
XC8 accepts only integral types no wider than 8 bits as bit-field bases. The
packed `item_size : 15` / `overwritable : 1` struct is replaced with plain
`uint16_t` + `bool` fields.

### `common/tusb_compiler.h`
`TU_ATTR_*` attribute definitions extended to `__clang__` alongside `__GNUC__`.

### `tusb.c`
XC8 does not honour the weak attribute, so the default `tusb_time_delay_ms_api()`
is compiled out and the port supplies its own. This is also wanted on the
merits: the default is only as accurate as `millis()` is granular, and a coarse
tick lets a delay finish *early*, which breaks the reset-recovery wait that
enumeration depends on. Also a `tu_edpt_validate()` cast change, and
`tu_desc_get_interface_total_len()` steps through the descriptors itself instead
of calling `tu_desc_next()`, which shares its variables.

### `host/usbh.c`
Event copied into `_xc8_queue_event` before the nested FIFO call. `desc_itf`
preserved across `driver->open()`. Unsupported callback-less blocking control
transfers refused cleanly rather than entering a path XC8 cannot implement
correctly.

### `host/hub.c`, `host/hub.h`
Endpoint address and device address preserved across `tuh_edpt_open()` before
the retained hub object is updated.

The hub's answers are read through a plain pointer. Upstream writes
`*((const X *) (uintptr_t) xfer->buffer)`, and XC8 reads that from **flash** at
the buffer's RAM address (0DF2h here). Empty flash reads FFh, "connected,
everything changed", which worked by luck through level 76. Level 77 was the
first image with code at that address: no keyboard, no mouse, no Ctrl+Alt+Esc.
Found 2027-01-01 by reading the chip back and comparing good and bad images.
`tools/check_xc8_patches.sh` refuses the cast, and `tools/check_flash_reads.py`
refuses the resulting table read anywhere in the firmware.

### `class/hid/hid_host.c`
HID object pointer, endpoint descriptor fields, next descriptor and
report-descriptor fields preserved across nested endpoint-open calls; the
open-coded binding path where nested inline helpers were miscompiled; the valid
boot-report packet-size fallback.

No interface is sent SET_PROTOCOL(boot). Before level 78 a lost pointer hid every
interface's protocol byte, so nothing was ever switched, and the decoders in
`src/ioc_hid.c` were written for that. With the byte readable, switching only the
keyboard was enough to stop the mouse of the same dongle from being decoded.

### `portable/analog/max3421/hcd_max3421.c`
Byte-offset descriptor decoding and XC8-compatible structure definitions that
avoid unsupported bit-field bases and miscompiled inline helpers.

## Rules for a vendor update

1. The refresh is a rebase of the commits after `3af1bec1a` onto the new tag on the
   `zephyr80-xc8-max3421` branch. Do not re-derive the patches.
2. Every conflict in a hunk listed under "Correctness changes by file" must be
   resolved in favour of keeping the workaround. A dropped hunk builds fine.
3. After a refresh, verify enumeration on real hardware: keyboard attach,
   hot unplug and replug, and attach through a hub. Those are the paths the
   overlay workarounds protect. The build checks find a missing workaround, but
   they do not replace the board.
4. Update this file in the same change.
