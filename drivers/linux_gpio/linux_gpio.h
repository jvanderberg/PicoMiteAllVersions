/*
 * drivers/linux_gpio/linux_gpio.h — what hal_pin_linux.c offers its port
 * beyond hal/hal_pin.h.
 *
 * The hal_pin entry points can't fail (they return void), and a HAL never
 * raises a BASIC error. On Linux a line can be held by a kernel driver
 * (an I2C or SPI controller, an SD card) or by another program, so the
 * port asks first: linux_gpio_line_busy() before letting BASIC have a pin,
 * and reserves the busy ones.
 */

#ifndef LINUX_GPIO_H
#define LINUX_GPIO_H

#include <stdbool.h>
#include <stdint.h>

/* True if someone other than this program holds the line (the kernel's
 * gpiolib says it is used), or the chip can't be opened. */
bool linux_gpio_line_busy(uint32_t gpio);

/* Every line this program holds back to an input with no pull, and
 * released, as at reset. */
void linux_gpio_release_all(void);

/* Async-signal-safe teardown for fatal signal handlers: sets every held
 * line to input with bias disabled and closes its fd using only ioctl()
 * and close(). */
void linux_gpio_emergency_release(void);

#endif /* LINUX_GPIO_H */
