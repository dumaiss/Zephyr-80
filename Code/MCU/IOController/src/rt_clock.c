/* ---------------------------------------------------------------------------
 * The RT clock (rt_clock.h): PWM1 -> RF5 (/NMI), open drain.
 *
 * PWM1 runs left aligned from FOSC (64 MHz): the period register holds
 * FOSC / rate - 1 (3,999 for 16 kHz; 63,999 for the 1 kHz floor) and
 * parameter 1 the pulse, 64 counts = 1 us.  PWM2 runs the same period in
 * phase, with no pin: its two compare flags time the lanes' hold around
 * each pulse in hardware (rt_clock.h).  POL1 inverts the output, so the
 * pin is low for the pulse and released for the rest of the period; with
 * open drain on RF5 "released" is the board's pull-up, the same idle level
 * /NMI has always had.  The Z80's NMI is edge triggered: one falling edge
 * per period.
 *
 * DS40002213 31.9.2: PWM1CLK = 00010b is FOSC.  On the board the period is
 * 62.5 us at 16 kHz with a 1 us low pulse.
 * ------------------------------------------------------------------------- */

#include "rt_clock.h"

#include <string.h>

#include "config.h"

#define RT_CLOCK_FOSC        64000000UL
#define RT_CLOCK_COUNTS_US   64u          /* PWM counts per microsecond */
#define RT_CLOCK_PULSE       64u          /* counts: 1 us at FOSC */
#define RT_CLOCK_PPS_PWM11   0x18u        /* RxyPPS code of PWM1 output 1 */
#define RT_CLOCK_CLK_FOSC    0x02u        /* PWMxCLK CLK[4:0] = 00010: FOSC
                                             * (00001 is PWMIN1PPS, a pin) */
#define RT_CLOCK_EN_BOTH     0x03u        /* PWMEN: PWM1 and PWM2 at once */

static void rt_clock_release_pin(void)
{
    RF5PPS        = 0x00u;                /* back to LATF5 */
    HOST_NMI_LAT  = HOST_NMI_IDLE;
    HOST_NMI_TRIS = 1;                    /* high impedance, as at reset */
    ODCONFbits.ODCF5 = 0;
}

static void rt_clock_stop(void)
{
    PWMEN   = 0x00u;
    PWM1CON = 0x00u;
    PWM2CON = 0x00u;
    PWM2GIR = 0x00u;
    PIR4bits.PWM1PIF = 0;
}

void rt_clock_init(void)
{
    rt_clock_stop();
}

/* One PWM's time base: FOSC, 1:1, left aligned, never interrupting. */
static void rt_clock_base(volatile uint8_t *clk, volatile uint8_t *cpre,
                          volatile uint8_t *pipos, volatile uint8_t *cfg,
                          volatile uint8_t *gie)
{
    *clk   = RT_CLOCK_CLK_FOSC;
    *cpre  = 0x00u;
    *pipos = 0x00u;
    *cfg   = 0x00u;
    *gie   = 0x00u;
}

bool rt_clock_set(uint16_t hz, uint8_t gap_us, uint8_t guard_us)
{
    uint16_t period;

    if (hz == 0u) {
        rt_clock_stop();
        rt_clock_release_pin();
        return true;
    }
    if (hz < RT_CLOCK_HZ_MIN || hz > RT_CLOCK_HZ_MAX)
        return false;
    period = (uint16_t)(RT_CLOCK_FOSC / hz - 1u);
    /* The lanes' window between the gap and the guard must stay open. */
    if ((uint32_t)(gap_us + guard_us + 4u) * RT_CLOCK_COUNTS_US >= period)
        return false;

    rt_clock_stop();

    /* PWM1: the pulse on /NMI. */
    rt_clock_base(&PWM1CLK, &PWM1CPRE, &PWM1PIPOS, &PWM1S1CFG, &PWM1GIE);
    PWM1PR    = period;
    PWM1S1CFGbits.POL1 = 1;               /* low for the pulse */
    PWM1S1P1  = RT_CLOCK_PULSE;
    PIE4bits.PWM1PIE = 0;

    /* PWM2: its silent twin, in phase.  P1's flag marks the gap's end
     * (the pulse + gap), P2's the guard's start (the next pulse - guard). */
    rt_clock_base(&PWM2CLK, &PWM2CPRE, &PWM2PIPOS, &PWM2S1CFG, &PWM2GIE);
    PWM2PR    = period;
    PWM2S1P1  = (uint16_t)gap_us * RT_CLOCK_COUNTS_US;
    PWM2S1P2  = (uint16_t)(period + 1u - (uint16_t)guard_us * RT_CLOCK_COUNTS_US);

    HOST_NMI_LAT     = HOST_NMI_IDLE;
    ODCONFbits.ODCF5 = 1;                 /* never drive /NMI high */
    RF5PPS           = RT_CLOCK_PPS_PWM11;
    HOST_NMI_TRIS    = 0;

    PWM1CONbits.LD = 1;
    PWM2CONbits.LD = 1;
    PWM2GIR = 0x00u;
    PIR4bits.PWM1PIF = 0;
    PWMEN = RT_CLOCK_EN_BOTH;             /* one write: the two in phase */
    return true;
}

void rt_clock_pause(void)
{
    /* Called at the guard (before a pulse) or after one: hold the lane until
     * the next gap end - after the coming pulse in the first case, after the
     * one just past in the second (a whole period later when that gap had
     * already ended, as when a transfer starts on stale flags). */
    PWM2GIR = 0x00u;
    while (!PWM2GIRbits.S1P1IF) {
        if (!PWM1CONbits.EN)
            break;
    }
    PWM2GIR = 0x00u;
    PIR4bits.PWM1PIF = 0;
}

/* CMD_RT_CLOCK: DATA = rate Hz (u16 LE, 0 stops), the gap (us after each
 * pulse before the lanes resume; 0 = RT_CLOCK_GAP_DEFAULT_US) and the guard
 * (us before each pulse the lanes stop; 0 or absent = the default).  The
 * reply's DATA echoes the rate in force; a rate out of range or a window
 * that does not fit the period is IOC_STATUS_ERROR and changes nothing. */
void handler_rt_clock(const IocFrame *request, IocFrame *reply)
{
    uint8_t len = request->bytes[IOC_OFF_LEN];
    uint16_t hz = 0u;
    uint8_t gap = 0u;
    uint8_t guard = 0u;
    bool ok;

    if (len >= 2u)
        hz = (uint16_t)(request->bytes[IOC_OFF_PAYLOAD] |
                        ((uint16_t)request->bytes[IOC_OFF_PAYLOAD + 1u] << 8));
    if (len >= 3u)
        gap = request->bytes[IOC_OFF_PAYLOAD + 2u];
    if (len >= 4u)
        guard = request->bytes[IOC_OFF_PAYLOAD + 3u];
    ok = rt_clock_set(hz, gap != 0u ? gap : RT_CLOCK_GAP_DEFAULT_US,
                      guard != 0u ? guard : RT_CLOCK_GUARD_DEFAULT_US);

    memset(reply->bytes, 0, IOC_FRAME_SIZE);
    reply->bytes[IOC_OFF_CLASS]  = RSP_RT_CLOCK;
    reply->bytes[IOC_OFF_SEQ]    = request->bytes[IOC_OFF_SEQ];
    reply->bytes[IOC_OFF_STATUS] = ok ? IOC_STATUS_OK : IOC_STATUS_ERROR;
    if (ok) {
        reply->bytes[IOC_OFF_LEN] = 2u;
        reply->bytes[IOC_OFF_PAYLOAD]      = (uint8_t)hz;
        reply->bytes[IOC_OFF_PAYLOAD + 1u] = (uint8_t)(hz >> 8);
    }
}
