/*
 * ports/linux_rp2350/pin_tables.c — PinDef[], PINMAP[] and codemap() for
 * the RP2350B under native Linux.
 *
 * The same 62-slot layout as the RP2350B PicoMites (ports/pico_rp2350/,
 * from ports/pico_sdk_common/pindef_blocks.h), so a program that names
 * pins by number or as GPn means the same pins here. The differences:
 *
 *   - GP0 (PSRAM), GP8-GP11 (SD card) and GP23/24/25/29 (Wi-Fi) belong
 *     to core 1 on this board and are UNUSED.
 *   - The ADC inputs are GP40-GP47 (channels 0-7), as on every RP2350B;
 *     GP26-GP28 are digital only.
 *   - GP40-GP47 are the ADC's alone: the board's device tree keeps them
 *     from gpiolib (gpio-reserved-ranges) and its PWM driver serves GPIOs
 *     below 40 only.
 *
 * Pins that a kernel driver holds at run time (I2C, SPI0, or an SD card
 * moved to other pins) are found at RUN and NEW and reserved, see
 * linux_io.c.
 *
 * These take the place of ports/host_native/host_pins_sim.c.
 */

#include <stdint.h>
#include <stdbool.h>

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"

/* RP2350B: 48 GPIOs. */
bool rp2350a = false;

const struct s_PinDef PinDef[NBRPINS + 1] = {
    {0, 99, "NULL", UNUSED, 99, 99},
    {1, 0, "RSVD", UNUSED, 99, 99}, /* GP0: core 1 (PSRAM) */
    {2, 1, "GP1", DIGITAL_IN | DIGITAL_OUT | UART0RX | I2C0SCL | PWM0B, 99, 128},
    {3, 99, "GND", UNUSED, 99, 99},
    {4, 2, "GP2", DIGITAL_IN | DIGITAL_OUT | SPI0SCK | I2C1SDA | PWM1A, 99, 1},
    {5, 3, "GP3", DIGITAL_IN | DIGITAL_OUT | SPI0TX | I2C1SCL | PWM1B, 99, 129},
    {6, 4, "GP4", DIGITAL_IN | DIGITAL_OUT | SPI0RX | UART1TX | I2C0SDA | PWM2A, 99, 2},
    {7, 5, "GP5", DIGITAL_IN | DIGITAL_OUT | UART1RX | I2C0SCL | PWM2B, 99, 130},
    {8, 99, "GND", UNUSED, 99, 99},
    {9, 6, "GP6", DIGITAL_IN | DIGITAL_OUT | SPI0SCK | I2C1SDA | PWM3A, 99, 3},
    {10, 7, "GP7", DIGITAL_IN | DIGITAL_OUT | SPI0TX | I2C1SCL | PWM3B, 99, 131},
    {11, 8, "RSVD", UNUSED, 99, 99}, /* GP8: core 1 (SD) */
    {12, 9, "RSVD", UNUSED, 99, 99}, /* GP9: core 1 (SD) */
    {13, 99, "GND", UNUSED, 99, 99},
    {14, 10, "RSVD", UNUSED, 99, 99}, /* GP10: core 1 (SD) */
    {15, 11, "RSVD", UNUSED, 99, 99}, /* GP11: core 1 (SD) */
    {16, 12, "GP12", DIGITAL_IN | DIGITAL_OUT | SPI1RX | UART0TX | I2C0SDA | PWM6A, 99, 6},
    {17, 13, "GP13", DIGITAL_IN | DIGITAL_OUT | UART0RX | I2C0SCL | PWM6B, 99, 134},
    {18, 99, "GND", UNUSED, 99, 99},
    {19, 14, "GP14", DIGITAL_IN | DIGITAL_OUT | SPI1SCK | I2C1SDA | PWM7A, 99, 7},
    {20, 15, "GP15", DIGITAL_IN | DIGITAL_OUT | SPI1TX | I2C1SCL | PWM7B, 99, 135},
    {21, 16, "GP16", DIGITAL_IN | DIGITAL_OUT | SPI0RX | UART0TX | I2C0SDA | PWM0A, 99, 0},
    {22, 17, "GP17", DIGITAL_IN | DIGITAL_OUT | UART0RX | I2C0SCL | PWM0B, 99, 128},
    {23, 99, "GND", UNUSED, 99, 99},
    {24, 18, "GP18", DIGITAL_IN | DIGITAL_OUT | SPI0SCK | I2C1SDA | PWM1A, 99, 1},
    {25, 19, "GP19", DIGITAL_IN | DIGITAL_OUT | SPI0TX | I2C1SCL | PWM1B, 99, 129},
    {26, 20, "GP20", DIGITAL_IN | DIGITAL_OUT | SPI0RX | UART1TX | I2C0SDA | PWM2A, 99, 2},
    {27, 21, "GP21", DIGITAL_IN | DIGITAL_OUT | UART1RX | I2C0SCL | PWM2B, 99, 130},
    {28, 99, "GND", UNUSED, 99, 99},
    {29, 22, "GP22", DIGITAL_IN | DIGITAL_OUT | SPI0SCK | I2C1SDA | PWM3A, 99, 3},
    {30, 99, "RUN", UNUSED, 99, 99},
    {31, 26, "GP26", DIGITAL_IN | DIGITAL_OUT | SPI1SCK | I2C1SDA | PWM5A, 99, 5},
    {32, 27, "GP27", DIGITAL_IN | DIGITAL_OUT | SPI1TX | I2C1SCL | PWM5B, 99, 133},
    {33, 99, "AGND", UNUSED, 99, 99},
    {34, 28, "GP28", DIGITAL_IN | DIGITAL_OUT | SPI1RX | UART0TX | I2C0SDA | PWM6A, 99, 6},
    {35, 99, "VREF", UNUSED, 99, 99},
    {36, 99, "3V3", UNUSED, 99, 99},
    {37, 99, "3V3E", UNUSED, 99, 99},
    {38, 99, "GND", UNUSED, 99, 99},
    {39, 99, "VSYS", UNUSED, 99, 99},
    {40, 99, "VBUS", UNUSED, 99, 99},
    {41, 23, "RSVD", UNUSED, 99, 99}, /* GP23: core 1 (WIFI) */
    {42, 24, "RSVD", UNUSED, 99, 99}, /* GP24: core 1 (WIFI) */
    {43, 25, "RSVD", UNUSED, 99, 99}, /* GP25: core 1 (WIFI) */
    {44, 29, "RSVD", UNUSED, 99, 99}, /* GP29: core 1 (WIFI) */
    {45, 30, "GP30", DIGITAL_IN | DIGITAL_OUT | SPI1SCK | I2C1SDA | PWM7A, 99, 7},
    {46, 31, "GP31", DIGITAL_IN | DIGITAL_OUT | SPI1TX | I2C1SCL | PWM7B, 99, 135},
    {47, 32, "GP32", DIGITAL_IN | DIGITAL_OUT | UART0TX | SPI0RX | I2C0SDA | PWM8A, 99, 8},
    {48, 33, "GP33", DIGITAL_IN | DIGITAL_OUT | UART0RX | I2C0SCL | PWM8B, 99, 136},
    {49, 34, "GP34", DIGITAL_IN | DIGITAL_OUT | SPI0SCK | I2C1SDA | PWM9A, 99, 9},
    {50, 35, "GP35", DIGITAL_IN | DIGITAL_OUT | SPI0TX | I2C1SCL | PWM9B, 99, 137},
    {51, 36, "GP36", DIGITAL_IN | DIGITAL_OUT | UART1TX | SPI0RX | I2C0SDA | PWM10A, 99, 10},
    {52, 37, "GP37", DIGITAL_IN | DIGITAL_OUT | UART1RX | I2C0SCL | PWM10B, 99, 138},
    {53, 38, "GP38", DIGITAL_IN | DIGITAL_OUT | SPI0SCK | I2C1SDA | PWM11A, 99, 11},
    {54, 39, "GP39", DIGITAL_IN | DIGITAL_OUT | SPI0TX | I2C1SCL | PWM11B, 99, 139},
    {55, 40, "GP40", ANALOG_IN, 0, 99},
    {56, 41, "GP41", ANALOG_IN, 1, 99},
    {57, 42, "GP42", ANALOG_IN, 2, 99},
    {58, 43, "GP43", ANALOG_IN, 3, 99},
    {59, 44, "GP44", ANALOG_IN, 4, 99},
    {60, 45, "GP45", ANALOG_IN, 5, 99},
    {61, 46, "GP46", ANALOG_IN, 6, 99},
    {62, 47, "GP47", ANALOG_IN, 7, 99},
};

const uint8_t PINMAP[48] = {
    1, 2, 4, 5, 6, 7, 9, 10, 11, 12,
    14, 15, 16, 17, 19, 20, 21, 22, 24, 25,
    26, 27, 29, 41, 42, 43, 31, 32, 34, 44,
    45, 46, 47, 48, 49, 50, 51, 52, 53, 54,
    55, 56, 57, 58, 59, 60, 61, 62};

int codemap(int pin) {
    if (pin > 47 || pin < 0) error("Invalid GPIO");
    return (int)PINMAP[pin];
}
