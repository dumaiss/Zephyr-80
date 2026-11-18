#ifndef RT_CLOCK_H
#define RT_CLOCK_H

/* ---------------------------------------------------------------------------
 * The RT clock: the host's real-time interrupt (CMD_RT_CLOCK).
 *
 * PWM1 pulses the Z80's /NMI (RF5, open drain, one microsecond low) at the
 * requested rate, timed in hardware, so the firmware's own load never moves
 * a tick.  The host's NMI handler then runs at once, whatever the host has
 * masked - including its SIO receive loops, which nothing else can
 * interrupt.  So every byte loop on both lanes calls RT_CLOCK_GAP() before
 * each byte, and the lanes stop for a window around each pulse: from the
 * guard before it (the host drains its three-byte receive FIFO before the
 * NMI takes it) to the gap after it (the handler's time), both timed by
 * PWM2's compare flags.  So the handler can never overrun the host's
 * receive FIFO nor let its transmitter run dry.
 *
 * Stopped (the reset state), /NMI stays high impedance as before.
 * ------------------------------------------------------------------------- */

#include <stdbool.h>
#include <stdint.h>
#include <xc.h>

#include "ioc_frame.h"

#define RT_CLOCK_HZ_MIN  1000u
#define RT_CLOCK_HZ_MAX  32000u

#define RT_CLOCK_GAP_DEFAULT_US    16u
#define RT_CLOCK_GUARD_DEFAULT_US  10u

void rt_clock_init(void);

/* Start the clock at `hz`, the lanes held from `guard_us` before each pulse
 * to `gap_us` after it, or stop it with 0.  False for a rate out of range or
 * a window that leaves the lanes no room (nothing changes). */
bool rt_clock_set(uint16_t hz, uint8_t gap_us, uint8_t guard_us);

/* The hold around a pulse; called by RT_CLOCK_GAP() only. */
void rt_clock_pause(void);

/* Before each lane byte: two flag tests while the window is open.  PWM2's
 * guard flag (P2) or PWM1's period flag (a pulse) means hold; both are set
 * in hardware whether or not their interrupts are enabled. */
#define RT_CLOCK_GAP()                                  \
    do {                                                \
        if (PWM2GIRbits.S1P2IF || PIR4bits.PWM1PIF)     \
            rt_clock_pause();                           \
    } while (0)

void handler_rt_clock(const IocFrame *request, IocFrame *reply);

#endif /* RT_CLOCK_H */
