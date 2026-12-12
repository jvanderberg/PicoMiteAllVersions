/*
 * ports/linux_rp2350/port_config.h — port config for MMBasic as a program
 * on native RP2350 Linux (github.com/jvanderberg/rp2350-native-linux).
 *
 * Starts from ports/host_native/port_config.h (no flash, no PIO, no
 * display hardware) and changes what differs on this board:
 *
 *   - The chip is an RP2350B: 48 GPIOs, 12 PWM slices, 8 ADC inputs
 *     (GP40-GP47), and the 62-slot PinDef[] of the RP2350B PicoMites.
 *   - Memory. An ATRANS process has at most 4 MiB of data, and every
 *     process on the board shares one 5 MiB pool, so the static buffers
 *     are sized for that: a 512 KB BASIC heap, programs up to 128 KB
 *     (the program buffer and the three FLASH slots are MAX_PROG_SIZE
 *     each).
 *
 * The Makefile orders -I$(PORT_DIR) before -I$(HOST_DIR) so this file
 * wins.
 */

#ifndef MMBASIC_LINUX_RP2350_PORT_CONFIG_H
#define MMBASIC_LINUX_RP2350_PORT_CONFIG_H

#include "../host_native/port_config.h"

#undef HAL_PORT_PWM_SLICE_COUNT
#define HAL_PORT_PWM_SLICE_COUNT 12
#undef HAL_PORT_GPIO_COUNT
#define HAL_PORT_GPIO_COUNT 48
#undef HAL_PORT_NBR_PINS
#define HAL_PORT_NBR_PINS 62
#undef HAL_PORT_ADC_CHANNEL_MAX
#define HAL_PORT_ADC_CHANNEL_MAX 8

#undef HAL_PORT_HEAP_MEMORY_SIZE
#define HAL_PORT_HEAP_MEMORY_SIZE (512 * 1024)
#define MAX_PROG_SIZE (128 * 1024)

#undef HAL_PORT_DEVICE_NAME
#define HAL_PORT_DEVICE_NAME "RP2350 Linux"

#undef MMBASIC_BANNER_NAME
#define MMBASIC_BANNER_NAME "MMBasic Anywhere (RP2350 Linux)"
#undef MMBASIC_BANNER_TRAILER
#define MMBASIC_BANNER_TRAILER "QUIT or Ctrl-D to exit.\r\n\r\n"

/* Real entropy: seed RANDOMIZE's default from the clock like a device. */
#undef HAL_PORT_RANDOMIZE_DEFAULT_SEED
#define HAL_PORT_RANDOMIZE_DEFAULT_SEED() ((int64_t)time(NULL))

/* The board's Linux devices (drivers/linux_gpio, drivers/linux_pwm).
 * gpiochip0's line N is GPN; pwmchip0's channel N drives GPN (GP0-GP39);
 * rp2350-adc's in_voltage0..7 are GP40-GP47 and in_temp the sensor,
 * which core selects as channel 8. */
#define HAL_PORT_LINUX_GPIOCHIP "/dev/gpiochip0"
#define HAL_PORT_LINUX_ADC_IIO_NAME "rp2350-adc"
#define HAL_PORT_LINUX_ADC_TEMP_CHANNEL 8
#define HAL_PORT_LINUX_PWMCHIP "/sys/class/pwm/pwmchip0"
#define HAL_PORT_LINUX_PWM_CHANNEL(gpio) (gpio)
#define HAL_PORT_LINUX_SOUND_DEV "/dev/sound"

/* No supply-rail ADC (GP29 is the Wi-Fi clock): slot 0, the NULL row, so
 * MM.SUPPLY reports -1. */
#undef HAL_PORT_SUPPLY_ADC_PIN
#define HAL_PORT_SUPPLY_ADC_PIN 0

#endif /* MMBASIC_LINUX_RP2350_PORT_CONFIG_H */
