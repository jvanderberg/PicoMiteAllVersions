/*
 * drivers/linux_pwm/hal_pwm_linux.c — hal/hal_pwm.h on the Linux PWM
 * sysfs interface.
 *
 * MMBasic's PWM channel is the chip's slice, with an A and a B output
 * that share its frequency. The port names the PWM chip and how a GPIO
 * maps to the chip's channel in port_config.h:
 *   HAL_PORT_LINUX_PWMCHIP            e.g. "/sys/class/pwm/pwmchip0"
 *   HAL_PORT_LINUX_PWM_CHANNEL(gpio)  the sysfs channel driving that GPIO
 *
 * Each output is exported, given its period and duty in nanoseconds and
 * a polarity, and enabled; hal_pwm_stop disables and unexports both.
 *
 * What sysfs can't do: phase-correct counting (the shared layer doubled
 * the frequency for it, so it is halved back here and the output is the
 * frequency asked for, edge-aligned), a delayed start, PWM SYNC's counter
 * offsets (hal_pwm_sync_channel is a no-op) and reading the counters
 * (hal_pwm_query returns -1).
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "hal/hal_pwm.h"
#include "port_config.h"

#define LINUX_PWM_CHANNELS HAL_PORT_PWM_SLICE_COUNT

typedef struct {
    int gpio[2]; /* A and B; -1 when unused */
    float duty_pct[2];
    int invert[2];
    uint64_t period_ns;
} linux_pwm_slice_t;

static linux_pwm_slice_t slices[LINUX_PWM_CHANNELS];
static int slices_ready;

static void slices_init(void) {
    if (slices_ready) return;
    for (int i = 0; i < LINUX_PWM_CHANNELS; i++) {
        slices[i].gpio[0] = slices[i].gpio[1] = -1;
        slices[i].period_ns = 0;
    }
    slices_ready = 1;
}

static int sysfs_write(const char * path, const char * value) {
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    ssize_t n = write(fd, value, strlen(value));
    int err = n < 0 ? -errno : 0;
    close(fd);
    return err;
}

static int out_write(int gpio, const char * attr, const char * value) {
    char path[160];
    snprintf(path, sizeof path, "%s/pwm%d/%s", HAL_PORT_LINUX_PWMCHIP,
             HAL_PORT_LINUX_PWM_CHANNEL(gpio), attr);
    return sysfs_write(path, value);
}

static int out_write_u64(int gpio, const char * attr, uint64_t v) {
    char buf[24];
    snprintf(buf, sizeof buf, "%llu", (unsigned long long)v);
    return out_write(gpio, attr, buf);
}

static int out_export(int gpio) {
    char path[160], buf[12];
    struct stat st;
    snprintf(path, sizeof path, "%s/pwm%d", HAL_PORT_LINUX_PWMCHIP, HAL_PORT_LINUX_PWM_CHANNEL(gpio));
    if (stat(path, &st) == 0) return 0;
    snprintf(path, sizeof path, "%s/export", HAL_PORT_LINUX_PWMCHIP);
    snprintf(buf, sizeof buf, "%d", HAL_PORT_LINUX_PWM_CHANNEL(gpio));
    return sysfs_write(path, buf);
}

static void out_unexport(int gpio) {
    char path[160], buf[12];
    out_write(gpio, "enable", "0");
    snprintf(path, sizeof path, "%s/unexport", HAL_PORT_LINUX_PWMCHIP);
    snprintf(buf, sizeof buf, "%d", HAL_PORT_LINUX_PWM_CHANNEL(gpio));
    sysfs_write(path, buf);
}

static uint64_t duty_ns(uint64_t period, float duty_pct) {
    if (duty_pct <= 0.0f) return 0;
    if (duty_pct >= 100.0f) return period;
    return (uint64_t)((float)period * duty_pct / 100.0f + 0.5f);
}

/* Start (or retune) one output. The duty goes to 0 first so a shorter
 * period is never refused for being below the old duty. */
static int out_start(int gpio, uint64_t period, float duty_pct, int invert) {
    int rc = out_export(gpio);
    if (rc) return rc;
    out_write(gpio, "enable", "0");
    out_write(gpio, "duty_cycle", "0");
    if ((rc = out_write_u64(gpio, "period", period)) != 0) return rc;
    out_write(gpio, "polarity", invert ? "inversed" : "normal");
    if ((rc = out_write_u64(gpio, "duty_cycle", duty_ns(period, duty_pct))) != 0) return rc;
    return out_write(gpio, "enable", "1");
}

int hal_pwm_init(void) {
    slices_init();
    return 0;
}

int hal_pwm_channels(void) {
    return LINUX_PWM_CHANNELS;
}

int hal_pwm_configure_pair(int channel, float frequency,
                           int has_a, int gpio_a, float duty_a,
                           int has_b, int gpio_b, float duty_b,
                           int invert, int phase_correct, int delaystart) {
    (void)delaystart;
    slices_init();
    if (channel < 0 || channel >= LINUX_PWM_CHANNELS || frequency <= 0.0f) return -EINVAL;
    if (phase_correct) frequency /= 2.0f;
    uint64_t period = (uint64_t)(1e9f / frequency + 0.5f);
    if (period == 0) return -EINVAL;
    linux_pwm_slice_t * s = &slices[channel];
    if (has_a) {
        s->gpio[0] = gpio_a;
        s->duty_pct[0] = duty_a;
        s->invert[0] = (invert & 1) != 0;
    }
    if (has_b) {
        s->gpio[1] = gpio_b;
        s->duty_pct[1] = duty_b;
        s->invert[1] = (invert & 2) != 0;
    }
    /* A slice's outputs share its counter, and the driver won't change
     * the period while another of them runs: stop both, then start both
     * (one not named this time keeps its duty at the new period). */
    for (int w = 0; w < 2; w++)
        if (s->gpio[w] >= 0) out_write(s->gpio[w], "enable", "0");
    s->period_ns = period;
    for (int w = 0; w < 2; w++)
        if (s->gpio[w] >= 0 && out_start(s->gpio[w], period, s->duty_pct[w], s->invert[w]) != 0)
            return -EIO;
    return 0;
}

int hal_pwm_set_duty(int channel, int which, float duty_pct) {
    slices_init();
    if (channel < 0 || channel >= LINUX_PWM_CHANNELS || which < 0 || which > 1) return -EINVAL;
    linux_pwm_slice_t * s = &slices[channel];
    if (s->gpio[which] < 0) return -ENODEV;
    s->duty_pct[which] = duty_pct;
    return out_write_u64(s->gpio[which], "duty_cycle", duty_ns(s->period_ns, duty_pct));
}

void hal_pwm_sync_channel(int channel, float duty_pct) {
    (void)channel;
    (void)duty_pct;
}

void hal_pwm_sync_commit(void) {
}

int hal_pwm_query(int channel, uint32_t * top, uint32_t * level_a, uint32_t * level_b) {
    (void)channel;
    (void)top;
    (void)level_a;
    (void)level_b;
    return -1;
}

void hal_pwm_stop(int channel) {
    slices_init();
    if (channel < 0 || channel >= LINUX_PWM_CHANNELS) return;
    linux_pwm_slice_t * s = &slices[channel];
    for (int w = 0; w < 2; w++) {
        if (s->gpio[w] >= 0) out_unexport(s->gpio[w]);
        s->gpio[w] = -1;
    }
    s->period_ns = 0;
}
