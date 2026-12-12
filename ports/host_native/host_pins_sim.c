/*
 * host_pins_sim.c — the pin table and pin hooks of a build with no pins.
 *
 * Desktop builds (host_native, host_wasm, mmbasic_ansi, mmbasic_stdio)
 * link this file: an empty PinDef[] / PINMAP[], a codemap() that maps
 * everything to slot 0, PIN()= as a no-op and nothing to reset in
 * ClearExternalIO(). A port with real pins (ports/linux_rp2350) links
 * its own pin_tables.c and pin hooks instead.
 */

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"

/* PinDef array */
const struct s_PinDef PinDef[NBRPINS + 1] = {{0}};

/* PINMAP */
#ifdef rp2350
const uint8_t PINMAP[48] = {0};
#else
const uint8_t PINMAP[30] = {0};
#endif

/* RP2350 chip-variant flag. On every device build PicoMite.c defines this
 * (true=RP2350A or RP2040, false=RP2350B); host has no chip so default to
 * the RP2040-equivalent value (true) — code paths that branch on this
 * pick the larger-pin-count behaviour, which is what RP2040 already used. */
bool rp2350a = true;

int codemap(int pin) {
    (void)pin;
    return 0;
}

void cmd_pin(void) {}

void ClearExternalIO(void) {}
