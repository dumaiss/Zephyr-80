#include "rt_clock.h"
#include <xc.h>
#include <stdint.h>
#include <stdbool.h>

#include "config.h"
#include "ioc_frame.h"
#include "external_sync.h"
#include "dispatch.h"
#include "spi1_bus.h"
#include "controller_latch.h"
#include "timebase.h"
#include "sd_cache.h"
#include "power.h"
#include "bulk_channel.h"
#include "sd_card.h"
#include "ioc_hid.h"
#include "handlers.h"
#include "volume.h"
#include "boot_guard.h"
#if IOC_FS_COMMANDS
#include "fs_share.h"
#include "fs2.h"
#endif

/* ---------------------------------------------------------------------------
 * Platform initialization
 * ---------------------------------------------------------------------------
 *
 * The firmware runs as a foreground polling loop.  Interrupts stay disabled:
 * the Z80 requests service by asserting /SIO1B_INT low, and the PIC services
 * exactly one command transaction on that falling edge.
 */
static void platform_init(void)
{
    INTCON0bits.GIE = 0;

    /* 64 MHz HFINTOSC. */
    OSCCON1 = 0x60;
    OSCFRQ  = 0x08;
    OSCTUNE = 0x00;

    /* Every pin in the map is digital. */
    ANSELA = 0x00;
    ANSELB = 0x00;
    ANSELD = 0x00;
    ANSELE = 0x00;
    ANSELF = 0x00;
    ODCONA = 0x00;
    WPUA   = 0x00;

    /* /PWR_OFF FIRST, before anything slow.
     *
     * Until this pin is driven, the net is held only by pull-ups and the PMU
     * cannot tell a booting controller from one asking for power off. Observed
     * on hardware: with the card in, the machine would not start; with it out,
     * it did. The PMU has a one second grace period for exactly this, and the
     * only way to spend that budget is to dawdle here -- boot_reset_pulse()
     * alone is 100 ms, and card init can be most of a second.
     *
     * Latch to idle while still an input, then drive. The other order lets the
     * pin glitch through asserted, which on this net is a power cut. */
    PWR_OFF_LAT  = PWR_OFF_IDLE;
    PWR_OFF_TRIS = 0;

    /* Inactive shared-bus selects stay idle while the command link clocks. */
    IO_USB_CS_LAT  = IO_USB_CS_IDLE;
    IO_USB_CS_TRIS = 0;

    IO_SD_CS_LAT  = IO_SD_CS_IDLE;
    IO_SD_CS_TRIS = 0;

    /* SD activity indicator: parked off until a card access starts. */
    SD_BUSY_ANSEL = 0;
    SD_BUSY_LAT   = SD_BUSY_IDLE;
    SD_BUSY_TRIS  = 0;

    SIOA_CS_LAT  = SIOA_CS_IDLE;
    SIOA_CS_TRIS = 0;

    CTRL_LAT_CS_LAT  = CTRL_LAT_CS_IDLE;
    CTRL_LAT_CS_TRIS = 0;

    /* SIO1/A External Sync starts high; the first MCU->host Bulk transfer
     * drops it once and then holds it low until an explicit link resync. */
    SYNCA_LAT  = SYNCA_IDLE;
    SYNCA_TRIS = 0;

    /* SIO1 modem control: the PIC drives all four, parked deasserted.
     *
     * /CTSB is the HID input doorbell, not flow control -- it is asserted
     * while the keyboard queue holds bytes and released when it empties.  See
     * input_doorbell_update() in ioc_hid.c.  Parking it idle here is the safe
     * default: a host that samples it before this runs reads "no input".
     */
    CTSA_LAT  = CTSA_IDLE;
    CTSA_TRIS = 0;
    CTSB_LAT  = CTSB_IDLE;
    CTSB_TRIS = 0;
    DCDA_LAT  = DCDA_IDLE;
    DCDA_TRIS = 0;
    DCDB_LAT  = DCDB_IDLE;
    DCDB_TRIS = 0;

    /* The PIC does not currently implement the manual NMI request.  Leave its
     * /NMI connection high-impedance so it cannot fight another card driving
     * the shared bus signal.  Preload the latch for any future use.
     *
     * The weak pull-up is not optional: nothing else on the net holds it, and
     * the Z80's NMI input is edge-triggered, so without it the host takes
     * spurious NMIs -- measured with the CTC endurance ROM, and the reason a
     * program could appear to restart itself.  Input plus pull-up keeps the
     * net deasserted while leaving any card free to pull it low. */
    HOST_NMI_LAT  = HOST_NMI_IDLE;
    HOST_NMI_TRIS = 1;
    HOST_NMI_WPU  = 1;
    rt_clock_init();          /* PWM1 stopped: /NMI stays as above */

    /* /PWR_OFF was taken to its idle level above, deliberately early.
     * /SHUTDOWN_RQ is set up by power_init(); it is an input and nothing is
     * waiting on it. */

    USB_INT_TRIS     = 1;
    NMI_RQ_TRIS      = 1;

    SIO1B_INT_TRIS = 1;
    SIO1A_INT_TRIS = 1;

    /* GPIO header: inputs until something claims it. */
    IOC_GPIO_TRIS = 0xFF;

    external_sync_init();

    /* Port C peripheral bus.  Claims RC3/RC4/RC5 and all three device-select
     * pins; each device sets its own clock rate before a transaction. */
    spi1_bus_init();

    /* Park both controller ports at their active-low idle value.  The periodic
     * counter test is disabled during SD-card bring-up, so the latch is only
     * rewritten when a USB controller changes state.  The card still
     * initialises lazily on the first SD request. */
    timebase_init();
    controller_latch_init();
    sd_cache_init();

    /* Neither of these touches the card, and neither can reach FatFs.  See the
     * boot-path rule in volume.h. */
    vol_init();
#if IOC_FS_COMMANDS
    fs_share_init();
    fs2_init();
#endif

    power_init();
    timebase_us_init();
}

/* ---------------------------------------------------------------------------
 * Host reset pair
 * ---------------------------------------------------------------------------
 *
 * RF2 RESET is active-low.  RF3 RESET_HIGH is the complementary active-high
 * reset signal.  Both are driven during boot and during CMD_RESET.
 */
static void write_reset(uint8_t asserted)
{
    HOST_RESET_LAT      = asserted ? HOST_RESET_ASSERTED : HOST_RESET_IDLE;
    HOST_RESET_HIGH_LAT = asserted ? HOST_RESET_HIGH_ASSERTED : HOST_RESET_HIGH_IDLE;
}

static void boot_reset_pulse(void)
{
    write_reset(1u);
    HOST_RESET_TRIS      = 0;
    HOST_RESET_HIGH_TRIS = 0;

    __delay_ms(100);
    write_reset(0u);
}

/* ---------------------------------------------------------------------------
 * Command request detection
 * ---------------------------------------------------------------------------
 *
 * /SIO1B_INT is an ACKNOWLEDGED REQUEST line, not a transaction-active line:
 *
 *     low   = the host has a request outstanding
 *     high  = the request has been accepted
 *
 * The host drops it as soon as it has finished transmitting its frame -- long
 * before the reply -- and the PIC observes that release as a required step of
 * servicing, below.  Because the PIC is already committed to the service when
 * it looks, it cannot miss it.
 *
 * Detection is therefore a plain level test.  No edge is involved anywhere, and
 * that is deliberate: the PIC samples this line only in its main loop and is
 * blind for the length of a bulk transfer or a card write -- hundreds of
 * milliseconds.  Anything encoded in an edge during that window is lost with no
 * trace, because the line is already low and will never fall again.
 *
 * Two earlier schemes both failed on exactly that:
 *
 *   - Sampled edge (remember the previous level, look for high-to-low).  Only
 *     works if the PIC happens to sample inside the gap between one request's
 *     release and the next one's assertion.  A host issuing back-to-back
 *     commands re-asserts within microseconds, so the request was simply lost
 *     until the host's ~11 s timeout.
 *
 *   - Level plus a wait-for-release AFTER servicing.  Fails the other way.
 *     During a write the host releases, transmits the bulk payload, waits for
 *     /CTSA and re-asserts for its DONE query -- all while the PIC is still
 *     inside the bulk receive and the card write.  By the time the PIC waited,
 *     the release had already happened and would not repeat.  A short bound
 *     meant it gave up and re-serviced the same low level, clocking junk
 *     windows into a listening host; a long bound meant a ~10 s deadlock.
 *
 * Requiring the release mid-service removes the ambiguity instead of trying to
 * out-sample it.  Having seen this request acknowledged, any low level found
 * while idle must belong to a later one.
 *
 * The bound below only has to cover the host finishing its frame.  The host
 * sends 35 bytes into a 48-byte window, so it has normally released before
 * external_sync_receive() even returns and this costs nothing.  A timeout here
 * is a real fault and is reported by declining to reply, which the host sees as
 * a clean receive timeout rather than as framing garbage.
 */
#define REQUEST_RELEASE_TIMEOUT_LOOPS  20000u

/* ---------------------------------------------------------------------------
 * COMMAND_READY on /DCDB
 * ---------------------------------------------------------------------------
 *
 * /DCDB is a PIC output into the host's SIO1/B, readable by the host as RR0
 * bit 3.  It carries a persistent level, not a pulse:
 *
 *     asserted     command-idle accepts a request, or a reply awaits a grant
 *     deasserted   the PIC will not accept a new command
 *
 * Between transactions READY admits exactly one request, which is
 * what the architecture actually supports: one SPI engine, no concurrent lanes,
 * one transaction in flight.  The host must not assert RTS unless READY.
 *
 * This is backpressure and diagnosability, NOT the fix for the request race --
 * that is the acknowledged-request handshake (see command_request_started()).
 * What it adds is that a host talking to a busy controller can tell, rather
 * than discovering it after an 11 s timeout, and a host talking to a DEAD
 * controller finds out immediately instead of looking identical to a busy one.
 *
 * During a granted transaction /DCDB also offers the prepared reply.
 * Idle READY returns only after all work triggered by the request has
 * finished, including the bulk phase and any card write.
 * Asserting earlier would invite a request the PIC cannot yet service.
 *
 * DO NOT ENABLE AUTO ENABLES ON CHANNEL B.  With WR3 bit 5 clear, as it is
 * today, /DCDB is a pure status bit with no side effects.  Set that bit and
 * /DCDB starts gating the host's RECEIVER, so deasserting it mid-transaction
 * would silently kill reception.  /DCDA on the bulk lane does exactly that, on
 * purpose -- the asymmetry between the two channels is deliberate and is a trap
 * for anyone who assumes they are configured alike.
 */
/* A late grant release must never be sampled as another command.
 * Keep servicing background work while the line remains asserted. */
static bool held_grant;

static void command_ready_set(bool ready)
{
    DCDB_LAT = (ready && !held_grant) ? DCDB_ASSERTED : DCDB_IDLE;
}

static bool command_request_started(void)
{
    return SIO1B_INT_PORT == SIO1B_INT_ACTIVE;
}

static bool wait_request_release(void)
{
    uint16_t guard;

    for (guard = 0u; guard < REQUEST_RELEASE_TIMEOUT_LOOPS; guard++) {
        if (SIO1B_INT_PORT != SIO1B_INT_ACTIVE)
            return true;
    }

    return false;
}

/* ---------------------------------------------------------------------------
 * Command transaction
 * ---------------------------------------------------------------------------
 *
 *   Z80 BIOS                            PIC firmware
 *   --------                            ------------
 *   assert /SIO1B_INT low  -----------> edge detected
 *                                       select SIO1/B on the shared bus
 *                                       clock request from SIO TXDB
 *   release /SIO1B_INT                  dispatch command frame
 *   if STATUS=80h, grant via RTS <----- offer on /DCDB, drop to acknowledge
 *   release grant                       guard, then clock reply to SIO RXDB
 *
 * CMD_RESET is terminal: its handler asserts the reset pair and resets the PIC.
 */
/* How often the service path runs, and how often it gives up before
 * sending a reply.  Entry is on a LEVEL, so the PIC can be woken by a line that is
 * asserted but not yet carrying a frame; the gap between these two numbers is
 * exactly that waste, and it was invisible until the phase timer showed rx and
 * decode accumulating outside the transaction total. */
uint16_t svc_calls;
uint16_t svc_aborts;

static void service_command_request(void)
{
    IocFrame request;
    IocFrame reply;
    bool     have_request;
    bool     dispatched;
    bool     grant;
    uint16_t t;
    uint16_t t_total = timebase_us_now();

    svc_calls++;

    have_request = external_sync_receive(&request);

    /* Acknowledge before replying, whether or not the frame decoded.
     *
     * Doing it on the failure path too is what stops a single missed frame
     * from cascading: the host is left waiting for a reply that will not come,
     * but its RTS is already high, so the PIC cannot mistake that wait for a
     * fresh request and clock junk windows into a receiver that is listening
     * for a preamble. */
    if (!wait_request_release()) {
        svc_aborts++;
        return;
    }

    if (!have_request) {
        svc_aborts++;
        return;
    }

    t = timebase_us_now();
    grant = request.bytes[IOC_OFF_STATUS] == EXTSYNC_REPLY_GRANT;
    request.bytes[IOC_OFF_STATUS] = IOC_STATUS_OK;
    dispatched = dispatch_command(&request, &reply);
    uprof_add(UPROF_DISPATCH, t);

    if (dispatched) {
        t = timebase_us_now();
        if (!external_sync_send(&reply, grant)) {
            held_grant = command_request_started();
            bulk_channel_cancel();
#if IOC_FS_COMMANDS
            fs2_run_end();
#endif
            svc_aborts++;
            return;
        }
        uprof_add(UPROF_SEND, t);

        /* READY -> BULK.  A handler may have staged a bulk transfer; it runs
         * only now, because the bytes must not be clocked onto SIO1/A until
         * the READY reply has actually reached the host.
         *
         * The old PING diagnostic that wrote payload bytes to the controller
         * latch lived here.  It is gone; PING does not touch SPI1. */
        t = timebase_us_now();
#if IOC_FS_COMMANDS
        /* A CMD_FS2_READ_RUN run: its remaining packets.  Each waits for
         * the host to release RTS after the last one (RTS is a level), is
         * then armed, and is admitted by the host's next RTS like any bulk
         * phase.  A failed phase ends the run (the host re-syncs the link). */
        if (bulk_channel_run_if_armed()) {
            while (fs2_run_more() && bulk_channel_wait_host_release() &&
                   fs2_run_next() && bulk_channel_run_if_armed()) {
            }
        }
        fs2_run_end();
#else
        (void)bulk_channel_run_if_armed();
#endif
        uprof_add(UPROF_BULK, t);
    }

    uprof_add(UPROF_TOTAL, t_total);
    uprof_apply_pending_reset();
}

int main(void)
{
    /* First, before anything can disturb PCON0 or the persistent counters. */
    boot_guard_init();

    platform_init();
    boot_reset_pulse();
    hid_host_init();

#if SD_CMD0_LOOP
    sd_card_cmd0_loop();   /* does not return */
#endif

    /* Advertise readiness only once everything is initialised.  Before this
     * the pin sits at its parked idle level, so a host that boots first
     * correctly sees "not ready" rather than talking to a half-configured
     * controller. */
    command_ready_set(true);

    for (;;) {
        if (held_grant) {
            if (!command_request_started()) {
                held_grant = false;
                command_ready_set(true);
            }
        } else if (command_request_started()) {
            command_ready_set(false);   /* accepting: no further requests */
            service_command_request();
            command_ready_set(true);    /* all work done, including bulk/SD */
        }

        /* One owner of the Timer2 flag; everything below compares against it.
         * Polled FIRST so the shutdown debounce below reads a tick count that
         * is current within this pass, rather than one left over from the
         * previous one. */
        timebase_poll();

        /* Shutdown request from the PMU.
         *
         * Checked at the top of an idle pass, which is the only place it can be
         * acted on: a transaction in progress must finish before the cache is
         * committed, and the loop is single-threaded so it always has.
         *
         * ORDER MATTERS.  COMMAND_READY drops FIRST, before the flush, because
         * the host gates every IOCALL on it -- so from that moment the Z80
         * cannot start another write.  Flushing first and lowering it after
         * would leave a window in which a write lands in a slot that has just
         * been committed, and the rails would be cut with that block dirty.
         *
         * A failed flush still powers off.  The user asked for a shutdown; not
         * shutting down is a worse answer than shutting down with a block
         * uncommitted, and there is nobody left to report to. */
        if (power_shutdown_requested()) {
            /* Stop accepting commands first.  The host gates every IOCALL on
             * COMMAND_READY, so from this moment the Z80 cannot start another
             * write, and nothing can dirty a slot the flush has already
             * committed.  That is sufficient on its own -- the Z80 is not reset
             * here, because /SHUTDOWN_RQ is a shutdown request and nothing
             * more. */
            command_ready_set(false);

            (void)sd_cache_flush();
            power_off();                /* does not return */
        }

        /* Write-back flush for the SD cache.
         *
         * Runs only here, between commands, so it cannot land in the middle of
         * a transaction -- the loop is single-threaded and
         * service_command_request() completes its bulk phase before returning.
         *
         * Automatic flushing is gated on the SD driver's already-initialized
         * state.  It never starts card initialization or retries a failed
         * session; an explicit SD operation must recover it first.
         * COMMAND_READY is dropped because a flush can block for the length of
         * several card writes.  The Z80 holds /SIO1B_INT until
         * acknowledged, so a request arriving mid-flush is delayed rather than
         * lost; this only tells the host the truth about when to bother
         * asking.  Raised again unconditionally: leaving it low on a failed
         * flush would wedge the host waiting for a controller that is fine. */
        if (sd_cache_flush_due()) {
            command_ready_set(false);
            (void)sd_cache_tick();
            command_ready_set(true);
        } else {
            (void)sd_cache_tick();      /* keeps the interval anchored; no I/O */
        }

        /* USB host service.
         *
         * Here and nowhere else.  Enumeration is slow -- descriptor fetches,
         * hub port resets and mandated settling delays all run inside
         * tuh_task() -- and the Z80 will not wait that long for a reply.  This
         * is the same placement rule the SD cache flush follows above: idle
         * branch only, after any command in flight has fully completed. */
        hid_host_task();

        /* CTRL-ALT-ESC on the USB keyboard: reset the machine.
         *
         * The IOC drives the host reset lines, so it is the only thing that can
         * restart a wedged Z80 short of the power switch.  Acted on here, in
         * the idle branch after hid_host_task() has returned, for the same
         * reason the shutdown request and the cache flush are: any command in
         * flight has completed, so nothing is reset mid-transaction.
         *
         * The cache is flushed first.  This is a deliberate reset of a machine
         * the user is probably rescuing, and dropping dirty blocks on the floor
         * would turn a wedged session into a corrupt volume.  A failed flush
         * still resets -- the user asked for it, and refusing leaves them with
         * the power switch and the same dirty cache.
         *
         * handler_reset() asserts the host reset pair and then resets the PIC;
         * it does not return. */
        if (hid_reset_requested()) {
            command_ready_set(false);
            (void)sd_cache_flush();
            handler_reset();            /* does not return */
        }

        /* One auto-mount attempt, here and nowhere else.
         *
         * Same placement rule as the cache flush and hid_host_task() above:
         * idle branch only, after any command in flight has fully completed.
         * This background auto-mount does not add depth to a command dispatch.
         * FS2 command handlers also reach FatFs through dispatch; their
         * reachable call chains need independent stack analysis because
         * STVREN turns a hardware stack overflow into a device reset, and the
         * controller drives the host reset pair.
         *
         * Does nothing unless the build enables it; see vol_service(). */
        /* COMMAND_READY drops around a mount for the same reason it drops
         * around a cache flush: resolving an image reads directory sectors and
         * walks a cluster chain, and the host gates every IOCALL on that line.
         * The Z80 holds /SIO1B_INT until acknowledged, so a request arriving
         * mid-mount is delayed rather than lost -- this only tells the host the
         * truth about when to bother asking. */
        if (vol_service_pending()) {
            command_ready_set(false);
            vol_service();
            command_ready_set(true);
        } else {
            vol_service();          /* cheap no-op */
        }

        /* Once the controller has stayed up long enough to be considered
         * healthy, forget the reset count.  Placed after vol_service() so a
         * boot only counts as settled if it survived the risky path too. */
        boot_guard_settle();

        /* Empty unless CONTROLLER_LATCH_COUNTER_TEST is explicitly enabled. */
        controller_latch_tick();

        NOP();
    }
}
