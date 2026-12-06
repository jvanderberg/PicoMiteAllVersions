/*
 * drivers/linux_gpio/hal_pin_linux.c — hal/hal_pin.h on Linux user space.
 *
 * Digital pins go through the GPIO character device (uAPI v2): each pin
 * BASIC configures is a one-line request on the chip, made when the pin
 * is first set up and reconfigured in place after that. Its file
 * descriptor is the pin's ownership: closing it gives the line back.
 * Analog reads go through the IIO ADC's sysfs files.
 *
 * The port names its devices in port_config.h:
 *   HAL_PORT_LINUX_GPIOCHIP        the chip, e.g. "/dev/gpiochip0"; line N
 *                                  is GPIO N
 *   HAL_PORT_LINUX_ADC_IIO_NAME    the IIO device's name, e.g. "rp2350-adc";
 *                                  channel N is in_voltageN_raw
 *   HAL_PORT_LINUX_ADC_TEMP_CHANNEL the channel number core selects for the
 *                                  temperature sensor; read from in_temp_raw
 *
 * Linux has no say over drive strength, slew or hysteresis, so those are
 * no-ops; the pad keeps what the kernel set. A pull matters only while
 * the pin is an input, so it is applied then: hal_pin_write on an output
 * is one ioctl.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <linux/gpio.h>

#include "hal/hal_pin.h"
#include "linux_gpio.h"
#include "port_config.h"

#define LINUX_GPIO_MAX 64

typedef struct {
    int fd; /* line request, -1 when not held */
    hal_pin_dir_t dir;
    hal_pin_pull_t pull;
    bool latch; /* the output value, kept while an input too */
    bool open_drain;
} linux_pin_t;

static linux_pin_t pins[LINUX_GPIO_MAX];
static volatile sig_atomic_t pin_fds[LINUX_GPIO_MAX];
static volatile sig_atomic_t pin_fds_ready;
static bool pins_ready;
static int chip_fd = -1;

static void pins_init(void) {
    if (pins_ready) return;
    for (int i = 0; i < LINUX_GPIO_MAX; i++) {
        pins[i].fd = -1;
        pins[i].dir = HAL_PIN_DIR_IN;
        pins[i].pull = HAL_PIN_PULL_NONE;
        pins[i].latch = false;
        pins[i].open_drain = false;
        pin_fds[i] = -1;
    }
    pin_fds_ready = 1;
    pins_ready = true;
}

/* Opened once: a chip that isn't there now won't appear later. */
static int chip(void) {
    static bool tried;
    if (!tried) {
        tried = true;
        chip_fd = open(HAL_PORT_LINUX_GPIOCHIP, O_RDWR | O_CLOEXEC);
    }
    return chip_fd;
}

static linux_pin_t * pin(uint32_t gpio) {
    pins_init();
    return gpio < LINUX_GPIO_MAX ? &pins[gpio] : NULL;
}

static uint64_t line_flags(const linux_pin_t * p) {
    if (p->dir == HAL_PIN_DIR_OUT)
        return GPIO_V2_LINE_FLAG_OUTPUT | (p->open_drain ? GPIO_V2_LINE_FLAG_OPEN_DRAIN : 0);
    uint64_t f = GPIO_V2_LINE_FLAG_INPUT;
    if (p->pull == HAL_PIN_PULL_UP)
        f |= GPIO_V2_LINE_FLAG_BIAS_PULL_UP;
    else if (p->pull == HAL_PIN_PULL_DOWN)
        f |= GPIO_V2_LINE_FLAG_BIAS_PULL_DOWN;
    else
        f |= GPIO_V2_LINE_FLAG_BIAS_DISABLED;
    return f;
}

static void line_config(const linux_pin_t * p, struct gpio_v2_line_config * cfg) {
    memset(cfg, 0, sizeof *cfg);
    cfg->flags = line_flags(p);
    if (p->dir == HAL_PIN_DIR_OUT) {
        cfg->num_attrs = 1;
        cfg->attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
        cfg->attrs[0].attr.values = p->latch ? 1 : 0;
        cfg->attrs[0].mask = 1;
    }
}

/* Request the line, or reconfigure the one held, to match the state. */
static void apply(uint32_t gpio) {
    linux_pin_t * p = pin(gpio);
    if (!p) return;
    if (p->fd >= 0) {
        struct gpio_v2_line_config cfg;
        line_config(p, &cfg);
        ioctl(p->fd, GPIO_V2_LINE_SET_CONFIG_IOCTL, &cfg);
        return;
    }
    if (chip() < 0) return;
    struct gpio_v2_line_request req;
    memset(&req, 0, sizeof req);
    req.offsets[0] = gpio;
    req.num_lines = 1;
    snprintf(req.consumer, sizeof req.consumer, "mmbasic");
    line_config(p, &req.config);
    if (ioctl(chip(), GPIO_V2_GET_LINE_IOCTL, &req) == 0) {
        p->fd = req.fd;
        pin_fds[gpio] = req.fd;
    }
}

static void release(uint32_t gpio) {
    linux_pin_t * p = pin(gpio);
    if (!p) return;
    if (p->fd >= 0) {
        int fd = p->fd;
        /* Leave it as reset does: an input with no pull, not still
         * driving what the program last wrote. */
        p->dir = HAL_PIN_DIR_IN;
        p->pull = HAL_PIN_PULL_NONE;
        p->open_drain = false;
        struct gpio_v2_line_config cfg;
        line_config(p, &cfg);
        ioctl(fd, GPIO_V2_LINE_SET_CONFIG_IOCTL, &cfg);
        p->fd = -1;
        pin_fds[gpio] = -1;
        close(fd);
    }
    p->dir = HAL_PIN_DIR_IN;
    p->pull = HAL_PIN_PULL_NONE;
    p->latch = false;
    p->open_drain = false;
}

/* --------------------------------------------------------------------- */

bool linux_gpio_line_busy(uint32_t gpio) {
    linux_pin_t * p = pin(gpio);
    if (!p) return true;
    if (p->fd >= 0) return false; /* ours */
    if (chip() < 0) return true;
    struct gpio_v2_line_info info;
    memset(&info, 0, sizeof info);
    info.offset = gpio;
    if (ioctl(chip(), GPIO_V2_GET_LINEINFO_IOCTL, &info) != 0) return true;
    return (info.flags & GPIO_V2_LINE_FLAG_USED) != 0;
}

void linux_gpio_release_all(void) {
    pins_init();
    for (uint32_t i = 0; i < LINUX_GPIO_MAX; i++) release(i);
}

void linux_gpio_emergency_release(void) {
    if (!pin_fds_ready) return;
    struct gpio_v2_line_config cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.flags = GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_BIAS_DISABLED;
    for (int i = 0; i < LINUX_GPIO_MAX; i++) {
        int fd = (int)pin_fds[i];
        if (fd < 0) continue;
        pin_fds[i] = -1;
        ioctl(fd, GPIO_V2_LINE_SET_CONFIG_IOCTL, &cfg);
        close(fd);
    }
}

/* --------------------------------------------------------------------- */
/* Digital I/O                                                           */
/* --------------------------------------------------------------------- */

void hal_pin_set_mode(uint32_t gpio, hal_pin_mode_t mode) {
    linux_pin_t * p = pin(gpio);
    if (!p) return;
    switch (mode) {
    case HAL_PIN_MODE_INPUT:
    case HAL_PIN_MODE_INPUT_PULLUP:
    case HAL_PIN_MODE_INPUT_PULLDOWN:
        p->dir = HAL_PIN_DIR_IN;
        p->open_drain = false;
        p->pull = mode == HAL_PIN_MODE_INPUT_PULLUP     ? HAL_PIN_PULL_UP
                  : mode == HAL_PIN_MODE_INPUT_PULLDOWN ? HAL_PIN_PULL_DOWN
                                                        : HAL_PIN_PULL_NONE;
        apply(gpio);
        break;
    case HAL_PIN_MODE_OUTPUT:
    case HAL_PIN_MODE_OPEN_DRAIN:
        p->dir = HAL_PIN_DIR_OUT;
        p->open_drain = mode == HAL_PIN_MODE_OPEN_DRAIN;
        apply(gpio);
        break;
    case HAL_PIN_MODE_DISABLED:
    case HAL_PIN_MODE_ANALOG:
    case HAL_PIN_MODE_PWM:
        /* Another driver (the ADC, the PWM) has the pad: let the line go. */
        release(gpio);
        break;
    }
}

bool hal_pin_read(uint32_t gpio) {
    linux_pin_t * p = pin(gpio);
    if (!p) return false;
    if (p->fd < 0) apply(gpio);
    if (p->fd < 0) return false;
    struct gpio_v2_line_values v = {.bits = 0, .mask = 1};
    if (ioctl(p->fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &v) != 0) return false;
    return (v.bits & 1) != 0;
}

void hal_pin_write(uint32_t gpio, bool high) {
    linux_pin_t * p = pin(gpio);
    if (!p) return;
    p->latch = high;
    if (p->dir != HAL_PIN_DIR_OUT) return; /* taken when it becomes an output */
    if (p->fd < 0) {
        apply(gpio);
        return;
    }
    struct gpio_v2_line_values v = {.bits = high ? 1 : 0, .mask = 1};
    ioctl(p->fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &v);
}

void hal_pin_toggle(uint32_t gpio) {
    linux_pin_t * p = pin(gpio);
    if (p) hal_pin_write(gpio, !p->latch);
}

bool hal_pin_read_output_latch(uint32_t gpio) {
    linux_pin_t * p = pin(gpio);
    return p ? p->latch : false;
}

void hal_pin_set_drive_mA(uint32_t gpio, uint8_t mA) {
    (void)gpio;
    (void)mA;
}

void hal_pin_set_pulls(uint32_t gpio, hal_pin_pull_t pull) {
    linux_pin_t * p = pin(gpio);
    if (!p || p->pull == pull) return;
    p->pull = pull;
    if (p->dir == HAL_PIN_DIR_IN && p->fd >= 0) apply(gpio);
}

void hal_pin_set_dir(uint32_t gpio, hal_pin_dir_t dir) {
    linux_pin_t * p = pin(gpio);
    if (!p) return;
    if (p->dir == dir && p->fd >= 0) return;
    p->dir = dir;
    apply(gpio);
}

void hal_pin_set_input_enabled(uint32_t gpio, bool enabled) {
    (void)gpio;
    (void)enabled;
}

void hal_pin_pulldown_reset(int gpio) {
    (void)gpio;
}

void hal_pin_select_digital(uint32_t gpio) {
    (void)gpio;
}

void hal_pin_set_input_hysteresis(uint32_t gpio, bool enabled) {
    (void)gpio;
    (void)enabled;
}

void hal_pin_set_slew_fast(uint32_t gpio, bool fast) {
    (void)gpio;
    (void)fast;
}

/* Edge interrupts would need the line's event fd polled; not yet. */
void hal_pin_irq_set_edge(uint32_t gpio, uint32_t edge_mask, bool enabled) {
    (void)gpio;
    (void)edge_mask;
    (void)enabled;
}

/* As at reset: an input with no pull. */
void hal_pin_init_digital(uint32_t gpio) {
    linux_pin_t * p = pin(gpio);
    if (!p) return;
    p->dir = HAL_PIN_DIR_IN;
    p->pull = HAL_PIN_PULL_NONE;
    p->open_drain = false;
    p->latch = false;
    apply(gpio);
}

void hal_pin_deinit(uint32_t gpio) {
    release(gpio);
}

void hal_pin_set_function(uint32_t gpio, hal_pin_func_t func) {
    /* The PWM driver (sysfs) claims the pad itself and refuses a line
     * held here, so let it go; plain digital needs nothing. */
    if (func != HAL_PIN_FUNC_SIO) release(gpio);
}

uint64_t hal_pin_bank_read_all(void) {
    uint64_t m = 0;
    pins_init();
    for (uint32_t i = 0; i < LINUX_GPIO_MAX; i++)
        if (pins[i].fd >= 0 && hal_pin_read(i)) m |= 1ULL << i;
    return m;
}

uint64_t hal_pin_bank_read_out_latch(void) {
    uint64_t m = 0;
    pins_init();
    for (uint32_t i = 0; i < LINUX_GPIO_MAX; i++)
        if (pins[i].latch) m |= 1ULL << i;
    return m;
}

void hal_pin_bank_set_mask(uint64_t mask) {
    for (uint32_t i = 0; i < LINUX_GPIO_MAX; i++)
        if (mask & (1ULL << i)) hal_pin_write(i, true);
}

void hal_pin_bank_clr_mask(uint64_t mask) {
    for (uint32_t i = 0; i < LINUX_GPIO_MAX; i++)
        if (mask & (1ULL << i)) hal_pin_write(i, false);
}

void hal_pin_bank_xor_mask(uint64_t mask) {
    for (uint32_t i = 0; i < LINUX_GPIO_MAX; i++)
        if (mask & (1ULL << i)) hal_pin_toggle(i);
}

/* The boot button is the flash's chip select, which Linux runs from. */
bool hal_pin_bootsel_pressed(void) {
    return false;
}

/* --------------------------------------------------------------------- */
/* ADC (IIO)                                                             */
/* --------------------------------------------------------------------- */

/* "/sys/bus/iio/devices/" and a name of up to NAME_MAX (255) */
static char adc_dir[288];
static int adc_channel;
static bool adc_temp;

/* Find the IIO device by name, once. */
void hal_pin_adc_init(void) {
    if (adc_dir[0]) return;
    DIR * d = opendir("/sys/bus/iio/devices");
    if (!d) return;
    struct dirent * e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char path[300], name[64] = "";
        snprintf(path, sizeof path, "/sys/bus/iio/devices/%s/name", e->d_name);
        FILE * f = fopen(path, "r");
        if (!f) continue;
        if (fgets(name, sizeof name, f)) name[strcspn(name, "\n")] = 0;
        fclose(f);
        if (strcmp(name, HAL_PORT_LINUX_ADC_IIO_NAME) == 0) {
            snprintf(adc_dir, sizeof adc_dir, "/sys/bus/iio/devices/%s", e->d_name);
            break;
        }
    }
    closedir(d);
}

void hal_pin_adc_select(uint32_t adc_channel_nbr) {
    adc_channel = (int)adc_channel_nbr;
}

void hal_pin_adc_set_temp_sensor(bool enabled) {
    adc_temp = enabled;
}

int hal_pin_adc_validate(int pin_nbr) {
    (void)pin_nbr; /* PinDef[]'s ANALOG_IN flags already say which pins */
    return 0;
}

uint16_t hal_pin_adc_read(void) {
    hal_pin_adc_init();
    if (!adc_dir[0]) return 0;
    char path[320], buf[16];
    if (adc_temp && adc_channel == HAL_PORT_LINUX_ADC_TEMP_CHANNEL)
        snprintf(path, sizeof path, "%s/in_temp_raw", adc_dir);
    else
        snprintf(path, sizeof path, "%s/in_voltage%d_raw", adc_dir, adc_channel);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return 0;
    buf[n] = 0;
    int v = 0;
    for (char * c = buf; *c >= '0' && *c <= '9'; c++) v = v * 10 + (*c - '0');
    return (uint16_t)(v > 4095 ? 4095 : v);
}
