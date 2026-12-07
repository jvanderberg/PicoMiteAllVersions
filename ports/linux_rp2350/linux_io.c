/*
 * ports/linux_rp2350/linux_io.c — the port's pin hooks, in place of
 * ports/host_native/host_pins_sim.c.
 *
 * SETPIN, PIN() and PWM run the shared device code (runtime/vm/
 * vm_sys_pin.c, vm_sys_pwm.c) on the Linux drivers (drivers/linux_gpio,
 * drivers/linux_pwm). What is here:
 *
 *   - PIN(n) = v for the interpreter (the VM calls vm_sys_pin_write
 *     itself);
 *   - ClearExternalIO(), at RUN, NEW and the program's end: every pin
 *     back to an input, released, and every PWM output stopped, as a
 *     device does at reset. Then each pin a kernel driver or another
 *     program holds (the I2C and SPI pins, an SD card moved to other
 *     pins) is reserved, so SETPIN says "Pin in use" instead of the
 *     driver failing quietly;
 *   - linux_io_shutdown(), the same at exit, so a PWM output doesn't run
 *     on after the program has gone.
 */

#include <ctype.h>

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "hal/hal_audio_control.h"
#include "hal/hal_pwm.h"
#include "vm_sys_pin.h"
#include "linux_audio.h"
#include "linux_gpio.h"
#include "linux_pwm.h"
#include "linux_io.h"

/* Pins PIN()= made outputs without a SETPIN (the device keeps this in
 * External.c, which this port doesn't link). */
uint32_t pinmask = 0;

static int parse_pin(unsigned char * p) {
    skipspace(p);
    if (toupper(p[0]) == 'G' && toupper(p[1]) == 'P' && isdigit(p[2]))
        return codemap(getinteger(p + 2));
    return getinteger(p);
}

/* PIN(n) = v: n, the closing bracket, then the value after the '='. */
void cmd_pin(void) {
    int pin = parse_pin(cmdline);
    while (*cmdline && tokenfunction(*cmdline) != op_equal) cmdline++;
    if (!*cmdline) error("Invalid syntax");
    cmdline++;
    if (!*cmdline) error("Invalid syntax");
    vm_sys_pin_write(pin, getinteger(cmdline));
}

static void release_hardware(void) {
    for (int ch = 0; ch < hal_pwm_channels(); ch++) hal_pwm_stop(ch);
    linux_gpio_release_all();
}

void ClearExternalIO(void) {
    release_hardware();
    vm_sys_pin_reset();
    pinmask = 0;
    for (int i = 1; i <= NBRPINS; i++) {
        if (PinDef[i].mode & UNUSED) {
            ExtCurrentConfig[i] = EXT_NOT_CONFIG;
            continue;
        }
        /* The ADC inputs aren't gpiolib's (it reports them as used), and
         * the ADC driver has them all along. */
        if (PinDef[i].mode & ANALOG_IN) {
            ExtCurrentConfig[i] = EXT_NOT_CONFIG;
            continue;
        }
        ExtCurrentConfig[i] = linux_gpio_line_busy(PinDef[i].GPno) ? EXT_BOOT_RESERVED : EXT_NOT_CONFIG;
    }
}

void linux_io_init(void) {
    hal_pwm_init();
    hal_audio_init();
}

void linux_io_shutdown(void) {
    linux_audio_shutdown();
    release_hardware();
}

void linux_io_emergency_shutdown(void) {
    linux_audio_emergency_shutdown();
    linux_pwm_emergency_stop();
    linux_gpio_emergency_release();
}
