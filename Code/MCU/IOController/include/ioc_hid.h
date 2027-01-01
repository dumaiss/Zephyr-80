#ifndef IOC_HID_H
#define IOC_HID_H

#include <stdint.h>

typedef enum {
    HID_HOST_NOT_STARTED = 0,
    HID_HOST_CONTROLLER_READY,
    HID_HOST_SPI_ERROR,
    HID_HOST_BAD_REVISION,
    HID_HOST_INIT_FAILED
} HidHostStatus;

/* Initialise the MAX3421E and the dormant TinyUSB host core.
 *
 * This routine may block briefly while the MAX3421E oscillator starts.  The
 * wait is bounded in the XC8 port, so an absent or failed controller cannot
 * wedge the IOC boot path.  USB interrupt dispatch and enumeration are not
 * enabled by this bring-up phase. */
void hid_host_init(void);

/* Debugger-visible controller bring-up result. */
HidHostStatus hid_host_status(void);
uint8_t       hid_host_revision(void);
/* Raw /USB_INT pin level: zero means the active-low interrupt is asserted. */
uint8_t       hid_host_interrupt_level(void);

/* Live USB state, as opposed to the bring-up probes above.
 *
 * NOT diagnostic: this is what backs the passive HIDSTATUS page in every build.
 * Reading it acknowledges nothing, runs no task and touches no register.
 *
 * keyboard_addr is 0 when no keyboard is mounted; USB device address 0 is the
 * enumeration default address and never belongs to a configured device, so it
 * is unambiguous as a sentinel.  last_report is the boot protocol layout:
 * modifier, reserved, then six keycodes. */
typedef struct {
    uint8_t  device_count;
    uint8_t  keyboard_addr;
    uint16_t report_count;
    uint8_t  speed;             /* tusb_speed_t: 0 full, 1 low, 0xff unknown */
    uint8_t  last_report[8];
} HidHostUsbState;

void hid_host_usb_state(HidHostUsbState *state);

/* Stable, passive gamepad enumeration state for HID_STATUS page 6.  Counts
 * saturate rather than wrapping so a long-running machine cannot look unused.
 * Per-slot report fields describe the current or most recently removed F310;
 * addr 0 means the slot is not currently mounted. */
typedef struct {
    uint8_t  device_count;      /* live mounted addresses 1..DEVICE_MAX */
    uint8_t  mount_count;
    uint8_t  unmount_count;
    uint8_t  last_device_addr;  /* highest live non-hub address, or 0xff */
    uint16_t last_device_vid;
    uint16_t last_device_pid;
    uint8_t  hid_mount_count;
    uint8_t  last_hid_addr;
    uint8_t  last_hid_protocol;
    uint8_t  gamepad_addr[2];
    uint8_t  gamepad_instance[2];
    uint8_t  gamepad_first_arm[2];
    uint16_t gamepad_reports[2];
    uint8_t  gamepad_last_len[2];
    uint8_t  gamepad_latch[2];
    /* The HID interface that is neither the keyboard nor an F310 (a dongle's
     * mouse, say): armed and counted, with the latest raw report retained.
     * other_addr 0 means none is mounted. */
    uint8_t  other_addr;
    uint8_t  other_instance;
    uint16_t other_reports;
    uint8_t  other_last_len;
    uint8_t  other_last[8];
    /* That interface decoded as the dongle's mouse: running totals that wrap
     * (two's complement), and the buttons held now. */
    uint16_t mouse_x;
    uint16_t mouse_y;
    uint16_t mouse_wheel;
    uint8_t  mouse_buttons;
} HidHostGamepadState;

void hid_host_gamepad_state(HidHostGamepadState *state);

/* One pass of USB host service: dispatch /USB_INT if asserted, then run
 * tuh_task().  Returns promptly when there is nothing to do.
 *
 * MUST be called from the main loop's idle branch only, never between a host
 * request and its reply -- enumeration can occupy the controller for a long
 * time and the SIO link will not wait.  Does nothing until the controller has
 * reached HID_HOST_CONTROLLER_READY. */
void hid_host_task(void);

/* Snapshot of what is currently attached, for CMD_HID_STATUS. */
void hid_host_usb_state(HidHostUsbState *state);

/* Nonblocking terminal-input queue.  HID boot reports are translated to
 * ASCII/control bytes and VT100 key sequences before entering this queue.
 * These routines run only from the foreground command/USB loop and are not
 * ISR-safe. */
/* True once CTRL-ALT-ESC has been seen on the USB keyboard.  Latched in the
 * report callback and acted on by the main loop, which resets the machine. */
bool hid_reset_requested(void);

uint8_t hid_input_get(void);
uint8_t hid_input_queued(void);
uint8_t hid_input_dropped(void);

/* Mouse motion since the last take, for CMD_HID_MOUSE.  Taking clears dx, dy,
 * wheel, pressed, released and activity.  dx/dy/wheel are two's-complement 16-bit, capped at
 * +/-32767.  Foreground only, like the input queue. */
/* Same values as IOC_HID_MOUSE_MOUNTED / _DECODED in ioc_frame.h, which carry
 * them on the wire; the headers stay independent, as for
 * HID_GPOUT_XFER_ERROR. */
#define HID_MOUSE_MOUNTED 0x01u
#define HID_MOUSE_DECODED 0x02u

typedef struct {
    uint8_t  flags;     /* HID_MOUSE_MOUNTED | HID_MOUSE_DECODED */
    uint8_t  buttons;   /* held now */
    uint8_t  pressed;   /* pressed at any point since the last take */
    uint8_t  released;  /* falling edges, including unplug */
    uint16_t dx;
    uint16_t dy;
    uint16_t wheel;
} HidMouseRead;

void hid_mouse_take(HidMouseRead *out);
/** Foreground snapshot independent of the active mask. Bits 0/1 mean
 * queued keyboard data and unconsumed mouse activity respectively. */
uint8_t hid_pending(void);
/** Replace the validated mask and publish the current shared level.
 * This never consumes input. Called only from serialized command service. */
void hid_notify(uint8_t mask);

#endif /* IOC_HID_H */
