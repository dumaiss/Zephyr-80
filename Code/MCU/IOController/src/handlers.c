#include <xc.h>
#include <string.h>
#include "handlers.h"
#include "ioc_frame.h"
#include "config.h"
#include "sd_card.h"
#include "sd_cache.h"
#include "external_sync.h"
#include "timebase.h"
#include "ioc_hid.h"
#include "volume.h"
#include "boot_guard.h"

/* Every record read the host asks for, whether it hits the cache or not.  This
 * is the number that says whether CP/M is issuing the reads the file size
 * implies, or many times more.  Defined here rather than beside its handler so
 * handler_ping(), which reports it, sees it. */
static uint16_t rec_reads;
#include "bulk_channel.h"

void handler_ping(const IocFrame *request, IocFrame *reply)
{
    memset(reply->bytes, 0, IOC_FRAME_SIZE);
    reply->bytes[IOC_OFF_CLASS]  = RSP_PING;
    reply->bytes[IOC_OFF_SEQ]    = request->bytes[IOC_OFF_SEQ];
    reply->bytes[IOC_OFF_STATUS] = IOC_STATUS_OK;
    /* The common packet is variable length.  Include every diagnostic byte
     * through offset 29; the first 16 payload bytes still echo the request. */
    reply->bytes[IOC_OFF_LEN]    = IOC_COMMAND_MAX_DATA;
    /* Echo test pattern from payload bytes 4-19 */
    memcpy(&reply->bytes[IOC_OFF_PAYLOAD],
           &request->bytes[IOC_OFF_PAYLOAD],
           16u);
    /* Bytes 20-31: reserved, already zero from memset -- except the firmware
     * level, so a host never has to infer which build answered. */
    reply->bytes[IOC_OFF_PING_LEVEL] = IOC_FW_LEVEL;

    /* Power handshake snapshot; see IOC_OFF_PING_POWER. */
    {
        uint8_t p = 0u;
        if (PWR_OFF_PORT)          p |= IOC_PING_PWR_OFF_PIN;
        if (PWR_OFF_LAT)           p |= IOC_PING_PWR_OFF_LAT;
        if (PWR_OFF_TRIS == 0u)    p |= IOC_PING_PWR_OFF_DRIVEN;
        if (SHUTDOWN_RQ_PORT)      p |= IOC_PING_SHUTDOWN_PIN;
        if (PIR10bits.INT2IF)      p |= IOC_PING_SHUTDOWN_LATCH;
        if (SHUTDOWN_RQ_WPU)       p |= IOC_PING_SHUTDOWN_WPU;
        if (external_sync_is_established()) p |= IOC_PING_LINK_SYNCED;
        if (boot_stack_reset()) p |= IOC_PING_STACK_RESET;
        reply->bytes[IOC_OFF_PING_POWER] = p;
    }

    /* Service-loop accounting, carried by PING itself so it survives a link too
     * flaky to complete a second transaction. */
    {
        extern uint16_t svc_calls, svc_aborts;
        uint16_t r = svc_calls;
        uint16_t i = svc_aborts;
        reply->bytes[IOC_OFF_PING_CALLS_LO]  = (uint8_t)r;
        reply->bytes[IOC_OFF_PING_CALLS_HI]  = (uint8_t)(r >> 8);
        reply->bytes[IOC_OFF_PING_ABORTS_LO] = (uint8_t)i;
        reply->bytes[IOC_OFF_PING_ABORTS_HI] = (uint8_t)(i >> 8);

    }
}

/* RESET is a terminal, disruptive command.
 * Assert the host reset pair for ~10 ms, then reset the MCU.
 * This function does not return normally.
 */
void handler_reset(void)
{
    /* Assert host reset (same polarity as boot_reset_pulse) */
    HOST_RESET_LAT      = HOST_RESET_ASSERTED;
    HOST_RESET_HIGH_LAT = HOST_RESET_HIGH_ASSERTED;

    /* Hold for ~10 ms at 64 MHz (rough busy-wait) */
    __delay_ms(10);

    /* Self-reset via software reset — MCU will restart and re-run boot */
    RESET();

    /* Should not reach here.  Spin as a fallback. */
    for (;;)
        ;
}

/* The 512-byte block lives here rather than on the stack: the frame handlers
 * run from the main loop, and a half-kilobyte automatic would dwarf everything
 * else the PIC has on the stack. */
static uint8_t xfer_block[SD_BLOCK_SIZE];

static void reply_put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* Echo the LBA the MCU decoded, so the host can verify it before moving data.
 * See IOC_OFF_READY_LBA for why this exists. */
static void reply_echo_lba(IocFrame *reply, uint32_t lba)
{
    reply_put32(&reply->bytes[IOC_OFF_READY_LBA], lba);
}

/* Read block 0 and hand back its first IOC_SD_READ_BYTES bytes.
 *
 * Blocking: the first call also initialises the card, which can take about a
 * second.  The host tolerates that easily -- its per-byte receive timeout is
 * several seconds -- but the main loop is stalled meanwhile, so the controller
 * latch counter pauses for the duration.
 */
void handler_sd_read(const IocFrame *request, IocFrame *reply)
{
    SdStatus st;

    memset(reply->bytes, 0, IOC_FRAME_SIZE);
    reply->bytes[IOC_OFF_CLASS] = RSP_SD_READ;
    reply->bytes[IOC_OFF_SEQ]   = request->bytes[IOC_OFF_SEQ];

    st = sd_card_read_block(0uL, xfer_block);
    reply->bytes[IOC_OFF_STATUS] = ioc_status_from_sd(st);

    if (st != SD_OK) {
        /* Hand back what the card actually said instead of nothing.  All FFh
         * means nothing drove DO at all; anything else means it is talking. */
        reply->bytes[IOC_OFF_LEN] = (uint8_t)SD_TRACE_BYTES;
        memcpy(&reply->bytes[IOC_OFF_PAYLOAD], sd_card_trace(), SD_TRACE_BYTES);
        return;
    }

    reply->bytes[IOC_OFF_LEN] = IOC_SD_READ_BYTES;
    memcpy(&reply->bytes[IOC_OFF_PAYLOAD], xfer_block, IOC_SD_READ_BYTES);
}

void handler_xfer_status(const IocFrame *request, IocFrame *reply)
{
    memset(reply->bytes, 0, IOC_FRAME_SIZE);
    reply->bytes[IOC_OFF_CLASS]  = RSP_XFER_STATUS;
    reply->bytes[IOC_OFF_SEQ]    = request->bytes[IOC_OFF_SEQ];
    reply->bytes[IOC_OFF_STATUS] = IOC_STATUS_OK;
    reply->bytes[IOC_OFF_LEN]    = IOC_DONE_PAYLOAD_LEN;

    reply->bytes[IOC_OFF_DONE_XFER_ID] = bulk_channel_last_xfer_id();
    reply->bytes[IOC_OFF_DONE_STATUS]  = bulk_channel_last_status();

}

/* Link bring-up.  Releasing /SYNC and clearing the flag BEFORE the reply is
 * sent is the whole point: external_sync_send() samples it on entry, so this
 * reply is the one that carries a fresh falling /SYNC edge and re-establishes
 * the host's character boundary.  Idempotent, so it doubles as recovery. */
void handler_link_sync(const IocFrame *request, IocFrame *reply)
{
    /* BOTH lanes.  They are kept behaviourally identical apart from block size,
     * so a link bring-up re-establishes both character boundaries rather than
     * leaving the bulk lane in whatever state it happened to be in. */
    external_sync_request_resync();
    bulk_channel_request_resync();

    memset(reply->bytes, 0, IOC_FRAME_SIZE);
    reply->bytes[IOC_OFF_CLASS]  = RSP_LINK_SYNC;
    reply->bytes[IOC_OFF_SEQ]    = request->bytes[IOC_OFF_SEQ];
    reply->bytes[IOC_OFF_STATUS] = IOC_STATUS_OK;
}

/* Stable passive F310 status.  This page is intentionally available in both
 * firmware profiles and reads only foreground-owned state. */
static void handler_hid_gamepad_page(const IocFrame *request, IocFrame *reply)
{
    static HidHostGamepadState pad;

    hid_host_gamepad_state(&pad);
    memset(reply->bytes, 0, IOC_FRAME_SIZE);
    reply->bytes[IOC_OFF_CLASS]  = RSP_HID_STATUS;
    reply->bytes[IOC_OFF_SEQ]    = request->bytes[IOC_OFF_SEQ];
    reply->bytes[IOC_OFF_STATUS] = IOC_STATUS_OK;
    reply->bytes[IOC_OFF_LEN]    = IOC_HID_GAMEPAD_PAYLOAD_LEN;

    reply->bytes[IOC_OFF_HIDPAD_PAGE]          = IOC_HID_PAGE_GAMEPAD;
    reply->bytes[IOC_OFF_HIDPAD_DEVICES]       = pad.device_count;
    reply->bytes[IOC_OFF_HIDPAD_MOUNTS]        = pad.mount_count;
    reply->bytes[IOC_OFF_HIDPAD_UNMOUNTS]      = pad.unmount_count;
    reply->bytes[IOC_OFF_HIDPAD_LAST_ADDR]     = pad.last_device_addr;
    reply->bytes[IOC_OFF_HIDPAD_LAST_VID_LO]   = (uint8_t)pad.last_device_vid;
    reply->bytes[IOC_OFF_HIDPAD_LAST_VID_HI]   = (uint8_t)(pad.last_device_vid >> 8);
    reply->bytes[IOC_OFF_HIDPAD_LAST_PID_LO]   = (uint8_t)pad.last_device_pid;
    reply->bytes[IOC_OFF_HIDPAD_LAST_PID_HI]   = (uint8_t)(pad.last_device_pid >> 8);
    reply->bytes[IOC_OFF_HIDPAD_HID_MOUNTS]    = pad.hid_mount_count;
    reply->bytes[IOC_OFF_HIDPAD_LAST_HID_ADDR] = pad.last_hid_addr;
    reply->bytes[IOC_OFF_HIDPAD_PAD0_ADDR]     = pad.gamepad_addr[0];
    reply->bytes[IOC_OFF_HIDPAD_PAD0_INST]     = pad.gamepad_instance[0];
    reply->bytes[IOC_OFF_HIDPAD_PAD0_ARM]      = pad.gamepad_first_arm[0];
    reply->bytes[IOC_OFF_HIDPAD_PAD0_RPT_LO]   = (uint8_t)pad.gamepad_reports[0];
    reply->bytes[IOC_OFF_HIDPAD_PAD0_RPT_HI]   = (uint8_t)(pad.gamepad_reports[0] >> 8);
    reply->bytes[IOC_OFF_HIDPAD_PAD0_LEN]      = pad.gamepad_last_len[0];
    reply->bytes[IOC_OFF_HIDPAD_PAD0_LATCH]    = pad.gamepad_latch[0];
    reply->bytes[IOC_OFF_HIDPAD_PAD1_ADDR]     = pad.gamepad_addr[1];
    reply->bytes[IOC_OFF_HIDPAD_PAD1_INST]     = pad.gamepad_instance[1];
    reply->bytes[IOC_OFF_HIDPAD_PAD1_ARM]      = pad.gamepad_first_arm[1];
    reply->bytes[IOC_OFF_HIDPAD_PAD1_RPT_LO]   = (uint8_t)pad.gamepad_reports[1];
    reply->bytes[IOC_OFF_HIDPAD_PAD1_RPT_HI]   = (uint8_t)(pad.gamepad_reports[1] >> 8);
    reply->bytes[IOC_OFF_HIDPAD_PAD1_LEN]      = pad.gamepad_last_len[1];
    reply->bytes[IOC_OFF_HIDPAD_PAD1_LATCH]    = pad.gamepad_latch[1];
    reply->bytes[IOC_OFF_HIDPAD_LAST_HID_PROTO] = pad.last_hid_protocol;
}

/* The raw second HID interface.  Same passive source as page 6. */
static void handler_hid_other_page(const IocFrame *request, IocFrame *reply)
{
    static HidHostGamepadState pad;
    static uint8_t i;

    hid_host_gamepad_state(&pad);
    memset(reply->bytes, 0, IOC_FRAME_SIZE);
    reply->bytes[IOC_OFF_CLASS]  = RSP_HID_STATUS;
    reply->bytes[IOC_OFF_SEQ]    = request->bytes[IOC_OFF_SEQ];
    reply->bytes[IOC_OFF_STATUS] = IOC_STATUS_OK;
    reply->bytes[IOC_OFF_LEN]    = IOC_HID_OTHER_PAYLOAD_LEN;

    reply->bytes[IOC_OFF_HIDO_PAGE]   = IOC_HID_PAGE_OTHER;
    reply->bytes[IOC_OFF_HIDO_ADDR]   = pad.other_addr;
    reply->bytes[IOC_OFF_HIDO_INST]   = pad.other_instance;
    reply->bytes[IOC_OFF_HIDO_RPT_LO] = (uint8_t)pad.other_reports;
    reply->bytes[IOC_OFF_HIDO_RPT_HI] = (uint8_t)(pad.other_reports >> 8);
    reply->bytes[IOC_OFF_HIDO_LEN]    = pad.other_last_len;
    for (i = 0u; i < 8u; i++)
        reply->bytes[IOC_OFF_HIDO_LAST + i] = pad.other_last[i];
    reply->bytes[IOC_OFF_HIDO_BUTTONS]  = pad.mouse_buttons;
    reply->bytes[IOC_OFF_HIDO_X]        = (uint8_t)pad.mouse_x;
    reply->bytes[IOC_OFF_HIDO_X + 1u]   = (uint8_t)(pad.mouse_x >> 8);
    reply->bytes[IOC_OFF_HIDO_Y]        = (uint8_t)pad.mouse_y;
    reply->bytes[IOC_OFF_HIDO_Y + 1u]   = (uint8_t)(pad.mouse_y >> 8);
    reply->bytes[IOC_OFF_HIDO_WHEEL]    = (uint8_t)pad.mouse_wheel;
    reply->bytes[IOC_OFF_HIDO_WHEEL + 1u] = (uint8_t)(pad.mouse_wheel >> 8);
}

void handler_hid_status(const IocFrame *request, IocFrame *reply)
{
    /* File-static, not a local.  Every one of these is passed by pointer into a
     * nested accessor, and XC8 overlays this function's live locals with the
     * callee's argument area -- the same defect fixed seven times inside
     * TinyUSB.  It is why report_count read 0000 while last_report held real
     * data, and why speed read an impossible 02.  Static storage is outside the
     * overlay, and the IOC services one command at a time, so there is no
     * reentrancy to protect against. */
    static HidHostUsbState usb;
    uint8_t         i;

    if (request->bytes[IOC_OFF_HID_REQ_PAGE] == IOC_HID_PAGE_GAMEPAD) {
        handler_hid_gamepad_page(request, reply);
        return;
    }

    if (request->bytes[IOC_OFF_HID_REQ_PAGE] == IOC_HID_PAGE_OTHER) {
        handler_hid_other_page(request, reply);
        return;
    }

    hid_host_usb_state(&usb);

    memset(reply->bytes, 0, IOC_FRAME_SIZE);
    reply->bytes[IOC_OFF_CLASS]        = RSP_HID_STATUS;
    reply->bytes[IOC_OFF_SEQ]          = request->bytes[IOC_OFF_SEQ];
    reply->bytes[IOC_OFF_STATUS]       = IOC_STATUS_OK;
    reply->bytes[IOC_OFF_LEN]          = IOC_HID_STATUS_PAYLOAD_LEN;
    reply->bytes[IOC_OFF_HID_STATUS]   = (uint8_t)hid_host_status();
    reply->bytes[IOC_OFF_HID_REVISION] = hid_host_revision();
    reply->bytes[IOC_OFF_HID_USB_INT]  = hid_host_interrupt_level();

    reply->bytes[IOC_OFF_HID_DEV_COUNT]  = usb.device_count;
    reply->bytes[IOC_OFF_HID_KBD_ADDR]   = usb.keyboard_addr;
    reply->bytes[IOC_OFF_HID_REPORTS_LO] = (uint8_t)(usb.report_count & 0xffu);
    reply->bytes[IOC_OFF_HID_REPORTS_HI] = (uint8_t)(usb.report_count >> 8);

    reply->bytes[IOC_OFF_HID_KBD_SPEED]  = usb.speed;

    for (i = 0u; i < IOC_HID_LAST_REPORT_LEN; i++)
        reply->bytes[IOC_OFF_HID_LAST_REPORT + i] = usb.last_report[i];
}

void handler_hid_input(const IocFrame *request, IocFrame *reply)
{
    static uint8_t wanted;
    static uint8_t count;
    static uint8_t i;

    wanted = request->bytes[IOC_OFF_HID_INPUT_MAX];
    count = hid_input_queued();

    if (wanted > IOC_HID_INPUT_MAX_DATA)
        wanted = IOC_HID_INPUT_MAX_DATA;
    if (count > wanted)
        count = wanted;

    memset(reply->bytes, 0, IOC_FRAME_SIZE);
    reply->bytes[IOC_OFF_CLASS]  = RSP_HID_INPUT;
    reply->bytes[IOC_OFF_SEQ]    = request->bytes[IOC_OFF_SEQ];
    reply->bytes[IOC_OFF_STATUS] = IOC_STATUS_OK;

    for (i = 0u; i < count; i++)
        reply->bytes[IOC_OFF_HID_INPUT_DATA + i] = hid_input_get();
    reply->bytes[IOC_OFF_HID_INPUT_QUEUED]  = hid_input_queued();
    reply->bytes[IOC_OFF_HID_INPUT_DROPPED] = hid_input_dropped();
    reply->bytes[IOC_OFF_LEN] = (uint8_t)(IOC_HID_INPUT_META_LEN + count);
}

/** Encode one foreground snapshot. Static staging avoids an address
 * into XC8's overlaid automatic storage. Both commands share it. */
static void mouse_payload(uint8_t *data, bool extended)
{
    static HidMouseRead m;
    hid_mouse_take(&m);
    data[0] = m.flags;
    data[1] = m.buttons;
    data[2] = m.pressed;
    data[3] = (uint8_t)m.dx;
    data[4] = (uint8_t)(m.dx >> 8);
    data[5] = (uint8_t)m.dy;
    data[6] = (uint8_t)(m.dy >> 8);
    data[7] = (uint8_t)m.wheel;
    data[8] = (uint8_t)(m.wheel >> 8);
    if (extended)
        data[9] = m.released;
}

void handler_hid_mouse(const IocFrame *request, IocFrame *reply)
{
    memset(reply->bytes, 0, IOC_FRAME_SIZE);
    reply->bytes[IOC_OFF_CLASS] = RSP_HID_MOUSE;
    reply->bytes[IOC_OFF_SEQ] = request->bytes[IOC_OFF_SEQ];
    reply->bytes[IOC_OFF_LEN] = IOC_HID_MOUSE_PAYLOAD_LEN;
    mouse_payload(&reply->bytes[IOC_OFF_PAYLOAD], false);
}

void handler_hid_service(const IocFrame *request, IocFrame *reply)
{
    /* USB callbacks and dispatch run in the same foreground loop. Validate
     * the entire request before any take, then transfer unread causes to
     * the reply and publish the new level before USB can run again. */
    const uint8_t len = request->bytes[IOC_OFF_LEN];
    const uint8_t mask = request->bytes[IOC_OFF_PAYLOAD];
    const uint8_t capacity = request->bytes[IOC_OFF_PAYLOAD + 1u];
    const uint8_t mouse = request->bytes[IOC_OFF_PAYLOAD + 2u];
    uint8_t end = IOC_HID_SERVICE_META;
    uint8_t count;

    memset(reply->bytes, 0, IOC_FRAME_SIZE);
    reply->bytes[IOC_OFF_CLASS] = RSP_HID_SERVICE;
    reply->bytes[IOC_OFF_SEQ] = request->bytes[IOC_OFF_SEQ];

    /* Mask only leaves all pending sources armed as requested. */
    if (len == 1u && mask <= IOC_HID_SERVICE_MASK) {
        hid_notify(mask);
        reply->bytes[IOC_OFF_PAYLOAD] = mask;
        reply->bytes[IOC_OFF_LEN] = 1u;
        return;
    }
    if (len != 3u || mask > IOC_HID_SERVICE_MASK || mouse > 1u ||
        capacity > (mouse ? IOC_HID_SERVICE_BOTH : IOC_HID_SERVICE_KEYS)) {
        reply->bytes[IOC_OFF_STATUS] = IOC_STATUS_ERROR;
        return;
    }

    /* Snapshot only requested data. No later clear on transmit or grant. */
    if (mouse) {
        mouse_payload(&reply->bytes[IOC_OFF_PAYLOAD + IOC_HID_SERVICE_META], true);
        end += IOC_HID_SERVICE_MOUSE;
    }
    count = hid_input_queued();
    if (count > capacity)
        count = capacity;
    while (count != 0u) {
        reply->bytes[IOC_OFF_PAYLOAD + end++] = hid_input_get();
        count--;
    }

    /* A source still pending is represented by the returned hint. Leaving
     * it enabled would obscure arrivals on the other side of /CTSB. */
    reply->bytes[IOC_OFF_LEN] = end;
    reply->bytes[IOC_OFF_PAYLOAD] = hid_pending();
    reply->bytes[IOC_OFF_PAYLOAD + 1u] = hid_input_queued();
    reply->bytes[IOC_OFF_PAYLOAD + 2u] = hid_input_dropped();
    hid_notify((uint8_t)(mask & ~reply->bytes[IOC_OFF_PAYLOAD]));
}

void handler_unknown(const IocFrame *request, IocFrame *reply)
{
    memset(reply->bytes, 0, IOC_FRAME_SIZE);
    reply->bytes[IOC_OFF_CLASS]  = RSP_UNKNOWN_COMMAND;
    reply->bytes[IOC_OFF_SEQ]    = request->bytes[IOC_OFF_SEQ];
    reply->bytes[IOC_OFF_STATUS] = IOC_STATUS_UNKNOWN_CMD;
}

/* ---------------------------------------------------------------------------
 * Record-addressed access
 *
 * The CP/M BIOS storage driver talks in 128-byte records and never sees a
 * block.  Everything below is a thin shell over sd_cache: decode the record
 * number, hand off, report.  The deblocking, the LRU and the write policy all
 * live in sd_cache.c, which is where they can be reasoned about without a
 * frame layout in the way.
 * --------------------------------------------------------------------------- */

/* Staging buffer for one record.  Separate from xfer_block because the bulk
 * lane streams straight out of (or into) it while the cache slot it came from
 * stays intact -- copying is what keeps the cache from being aliased by a
 * transfer that might fail halfway. */
static uint8_t xfer_record[IOC_SD_RECORD_BYTES];

static uint32_t decode_record(const IocFrame *request)
{
    return  (uint32_t)request->bytes[IOC_OFF_RECORD_0]
         | ((uint32_t)request->bytes[IOC_OFF_RECORD_0 + 1u] << 8)
         | ((uint32_t)request->bytes[IOC_OFF_RECORD_0 + 2u] << 16)
         | ((uint32_t)request->bytes[IOC_OFF_RECORD_0 + 3u] << 24);
}

/* The optional unit byte.
 *
 * Read only when the frame says it is there.  A BIOS built before volumes
 * existed sends LEN 4 and gets unit 0, which is exactly the volume it has
 * always addressed -- so this whole feature reaches an unmodified Z80 side as
 * no change at all. */
static uint8_t decode_unit(const IocFrame *request)
{
    if (request->bytes[IOC_OFF_LEN] < IOC_SD_RECORD_UNIT_LEN)
        return 0u;

    return request->bytes[IOC_OFF_RECORD_UNIT];
}

static void reply_header(const IocFrame *request, IocFrame *reply,
                         uint8_t cls, uint8_t status, uint8_t len)
{
    memset(reply->bytes, 0, IOC_FRAME_SIZE);
    reply->bytes[IOC_OFF_CLASS]  = cls;
    reply->bytes[IOC_OFF_SEQ]    = request->bytes[IOC_OFF_SEQ];
    reply->bytes[IOC_OFF_STATUS] = status;
    reply->bytes[IOC_OFF_LEN]    = len;
}

/* Read one record.  The cache is consulted BEFORE the reply goes out, so a
 * READY here is the same genuine promise the block read makes: the bytes are
 * already in SRAM and the bulk phase cannot fail for want of the card. */
void handler_sd_read_rec(const IocFrame *request, IocFrame *reply)
{
    uint32_t record = decode_record(request);
    uint8_t  unit   = decode_unit(request);

    rec_reads++;
    uint8_t  status = vol_read_record(unit, record, xfer_record);

    reply_header(request, reply, RSP_SD_READ_REC,
                 status, IOC_READY_PAYLOAD_LEN);

    if (status != IOC_STATUS_OK)
        return;                 /* no id, no length: host must not read */

    reply->bytes[IOC_OFF_READY_XFER_ID]   = bulk_channel_next_xfer_id();
    reply->bytes[IOC_OFF_READY_DIRECTION] = BULK_DIR_MCU_TO_Z80;
    reply->bytes[IOC_OFF_READY_LEN_LO]    = (uint8_t)IOC_SD_RECORD_BYTES;
    reply->bytes[IOC_OFF_READY_LEN_HI]    = 0u;
    reply_echo_lba(reply, record);

    bulk_channel_arm(xfer_record, IOC_SD_RECORD_BYTES,
                     reply->bytes[IOC_OFF_READY_XFER_ID],
                     RSP_SD_READ_REC, request->bytes[IOC_OFF_SEQ],
                     IOC_STATUS_OK);
}

/* One volume-relative 512-byte block, for host-side deblocking.
 *
 * Deliberately the same shape as handler_sd_read_rec: same decoders, same
 * volume layer, same cache, same READY/BULK lifecycle and metadata binding.
 * The only differences are the addressing unit and the length.
 *
 * It reuses xfer_block, which already exists for the raw diagnostic paths and
 * is allocated in every build -- so this costs no additional RAM on a part
 * whose data stack is already full. */
void handler_sd_read_block(const IocFrame *request, IocFrame *reply)
{
    uint32_t block = decode_record(request);   /* same payload shape */
    uint8_t  unit  = decode_unit(request);
    uint8_t  status;

    status = vol_read_block(unit, block, xfer_block);

    reply_header(request, reply, RSP_SD_READ_BLOCK,
                 status, IOC_READY_PAYLOAD_LEN);

    if (status != IOC_STATUS_OK)
        return;                 /* no id, no length: host must not read */

    reply->bytes[IOC_OFF_READY_XFER_ID]   = bulk_channel_next_xfer_id();
    reply->bytes[IOC_OFF_READY_DIRECTION] = BULK_DIR_MCU_TO_Z80;
    reply->bytes[IOC_OFF_READY_LEN_LO]    = (uint8_t)SD_BLOCK_SIZE;
    reply->bytes[IOC_OFF_READY_LEN_HI]    = (uint8_t)(SD_BLOCK_SIZE >> 8);
    reply_echo_lba(reply, block);   /* the host checks this against its own */

    bulk_channel_arm(xfer_block, SD_BLOCK_SIZE,
                     reply->bytes[IOC_OFF_READY_XFER_ID],
                     RSP_SD_READ_BLOCK, request->bytes[IOC_OFF_SEQ],
                     IOC_STATUS_OK);
}

static uint32_t pending_write_record;
static uint8_t  pending_write_unit;

/* Runs once the record has arrived and been de-shifted.
 *
 * Unlike the block write path this usually does NOT touch the card: the record
 * lands in a cache slot and is committed by the flush timer.  The exception is
 * the write-through block, where this returns the card's own status.  Either
 * way the DONE query stays mandatory -- it is the only thing that reports a
 * bulk CRC failure, and a deferred write can still fail here by being unable to
 * read the containing block. */
static uint8_t commit_sd_write_record(void)
{
    return vol_write_record(pending_write_unit,
                            pending_write_record,
                            xfer_record);
}

void handler_sd_write_rec(const IocFrame *request, IocFrame *reply)
{
    pending_write_record = decode_record(request);
    pending_write_unit   = decode_unit(request);

    reply_header(request, reply, RSP_SD_WRITE_REC,
                 IOC_STATUS_OK, IOC_READY_PAYLOAD_LEN);

    reply->bytes[IOC_OFF_READY_XFER_ID]   = bulk_channel_next_xfer_id();
    reply->bytes[IOC_OFF_READY_DIRECTION] = BULK_DIR_Z80_TO_MCU;
    reply->bytes[IOC_OFF_READY_LEN_LO]    = (uint8_t)IOC_SD_RECORD_BYTES;
    reply->bytes[IOC_OFF_READY_LEN_HI]    = 0u;
    reply_echo_lba(reply, pending_write_record);

    bulk_channel_arm_receive(xfer_record, IOC_SD_RECORD_BYTES,
                             reply->bytes[IOC_OFF_READY_XFER_ID],
                             CMD_SD_WRITE_REC, request->bytes[IOC_OFF_SEQ],
                             commit_sd_write_record);
}

/* Commit everything now.  No bulk phase: the status in the reply IS the answer,
 * so this is the one storage command a host can trust without a DONE query.
 *
 * Blocking for as long as the dirty slots take -- up to four card writes, and
 * an SD card is entitled to a couple of hundred milliseconds each on an
 * erase-block boundary.  That is the point: a host calling this wants the
 * card consistent before it does whatever comes next. */
void handler_sd_flush(const IocFrame *request, IocFrame *reply)
{
    SdStatus st = sd_cache_flush();

    reply_header(request, reply, RSP_SD_FLUSH, ioc_status_from_sd(st), 0u);
}

/* ---------------------------------------------------------------------------
 * Volume commands
 *
 * Neither of these is needed to boot.  The controller auto-mounts by
 * convention on first SD use, which is what keeps the default path free of Z80
 * code; CMD_VOL_MOUNT exists so a MOUNT.COM can swap volumes at runtime, and
 * CMD_VOL_INFO so a host reads the mode rather than inferring it.
 * --------------------------------------------------------------------------- */

static void fill_vol_info(IocFrame *reply, uint8_t unit)
{
    /* Written STRAIGHT into the reply frame -- no intermediate array.
     *
     * This used to stage through a 21-byte automatic and copy it across.  On a
     * part whose overlay allocator is already working from a call graph XC8
     * cannot analyse, a local array of that size in a command handler is
     * exactly the kind of demand that has broken this firmware before, and the
     * staging bought nothing: the destination offsets are contiguous. */
    reply->bytes[IOC_OFF_VOL_UNIT] = unit;
    vol_report(unit, &reply->bytes[IOC_OFF_VOL_MODE]);

    /* Reported, not inferred.  A unit in raw mode because the guard tripped
     * and a unit in raw mode because the card has no filesystem look exactly
     * alike from the outside, and they are entirely different problems. */
    reply->bytes[IOC_OFF_VOL_GUARD]  = boot_degraded() ? 1u : 0u;
    reply->bytes[IOC_OFF_VOL_RESETS] = boot_reset_count();
    reply->bytes[IOC_OFF_VOL_STKRST] = boot_stack_reset() ? 1u : 0u;
}

void handler_vol_mount(const IocFrame *request, IocFrame *reply)
{
    uint8_t  unit = request->bytes[IOC_OFF_VOL_REQ_UNIT];
    uint8_t  status;
    SdStatus st;

    if (unit >= VOL_UNITS) {
        reply_header(request, reply, RSP_VOL_MOUNT,
                     IOC_STATUS_VOL_UNMOUNTED, IOC_VOL_INFO_LEN);
        reply->bytes[IOC_OFF_VOL_UNIT] = unit;
        return;
    }

    /* Bring the conventional mounts up first, so a MOUNT.COM that runs before
     * any disk access sees the same starting state a booted system does. */
    st = vol_ensure_mounted();
    if (st == SD_OK)
        st = vol_mount(unit, &request->bytes[IOC_OFF_VOL_REQ_NAME]);

    /* SD_ERR_UNUSABLE is what vol_mount() returns for a file that is the wrong
     * size or too fragmented -- a real answer with a real remedy, and not the
     * "this card is not a card" the SD driver means by it. */
    status = (st == SD_ERR_UNUSABLE) ? IOC_STATUS_VOL_BAD_IMAGE
                                     : ioc_status_from_sd(st);

    reply_header(request, reply, RSP_VOL_MOUNT, status, IOC_VOL_INFO_LEN);

    fill_vol_info(reply, unit);
}

void handler_vol_info(const IocFrame *request, IocFrame *reply)
{
    uint8_t unit = request->bytes[IOC_OFF_VOL_REQ_UNIT];

    /* NO vol_ensure_mounted() HERE.  A status query must not change state and
     * must not block.
     *
     * It used to call it, and that was wrong twice.  It can run sd_card_init(),
     * which polls ACMD41 at 125 kHz and takes up to about a second -- far past
     * the BIOS's IOCALL timeout, so the query returned
     * IOC_XPORT_TIMEOUT_REPLY_MARKER instead of an answer.  And when the card
     * session has been lost it calls vol_init(), which DISCARDS every mount --
     * so asking what was mounted could unmount it.
     *
     * This reports what is known right now.  If nothing has touched storage
     * yet, "not mounted" is the honest answer, not something to go and fix. */
    reply_header(request, reply, RSP_VOL_INFO, IOC_STATUS_OK,
                 IOC_VOL_INFO_LEN);

    fill_vol_info(reply, unit);
}

