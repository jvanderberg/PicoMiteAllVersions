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
 * Each output is exported, given its period, polarity and duty in
 * nanoseconds, and enabled (or left staged when delaystart is set until
 * hal_pwm_sync_commit() enables all staged channels). hal_pwm_stop()
 * disables and unexports both outputs.
 *
 * What sysfs can't do: phase-correct counting (the shared layer doubled
 * the frequency for it, so it is halved back here and the output is the
 * frequency asked for, edge-aligned), per-channel counter phase offsets in
 * PWM SYNC (channels are still disabled and re-enabled together by
 * hal_pwm_sync_channel / hal_pwm_sync_commit), and reading hardware
 * counters (hal_pwm_query returns -ENOTSUP).
 */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "hal/hal_pwm.h"
#include "linux_pwm.h"
#include "port_config.h"

#define LINUX_PWM_CHANNELS HAL_PORT_PWM_SLICE_COUNT
#define LINUX_PWM_MAX_GPIO HAL_PORT_GPIO_COUNT

typedef struct {
    int gpio[2]; /* A and B; -1 when unused */
    float duty_pct[2];
    int invert[2];
    uint64_t period_ns;
    int pending_enable;
} linux_pwm_slice_t;

typedef struct {
    volatile sig_atomic_t active; /* 1 while exported/managed by this process */
    char enable_path[160];
    char ch_str[12];
    size_t ch_len;
} linux_pwm_emerg_t;

static linux_pwm_slice_t slices[LINUX_PWM_CHANNELS];
static int slices_ready;

/* Precomputed sysfs paths for async-signal-safe teardown in fatal handlers. */
static char pwm_unexport_path[160];
static linux_pwm_emerg_t emerg[LINUX_PWM_MAX_GPIO];
static volatile sig_atomic_t emerg_ready;

static void slices_init(void) {
    if (slices_ready) return;
    for (int i = 0; i < LINUX_PWM_CHANNELS; i++) {
        slices[i].gpio[0] = slices[i].gpio[1] = -1;
        slices[i].period_ns = 0;
        slices[i].pending_enable = 0;
    }
    snprintf(pwm_unexport_path, sizeof pwm_unexport_path, "%s/unexport", HAL_PORT_LINUX_PWMCHIP);
    for (int g = 0; g < LINUX_PWM_MAX_GPIO; g++) {
        int ch = HAL_PORT_LINUX_PWM_CHANNEL(g);
        emerg[g].active = 0;
        snprintf(emerg[g].enable_path, sizeof emerg[g].enable_path, "%s/pwm%d/enable",
                 HAL_PORT_LINUX_PWMCHIP, ch);
        int n = snprintf(emerg[g].ch_str, sizeof emerg[g].ch_str, "%d", ch);
        emerg[g].ch_len = (n > 0 && (size_t)n < sizeof emerg[g].ch_str) ? (size_t)n : 0;
    }
    emerg_ready = 1;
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
    if (gpio < 0 || gpio >= LINUX_PWM_MAX_GPIO) return -EINVAL;
    snprintf(path, sizeof path, "%s/pwm%d", HAL_PORT_LINUX_PWMCHIP, HAL_PORT_LINUX_PWM_CHANNEL(gpio));
    if (stat(path, &st) == 0) {
        emerg[gpio].active = 1;
        return 0;
    }
    emerg[gpio].active = 1;
    snprintf(path, sizeof path, "%s/export", HAL_PORT_LINUX_PWMCHIP);
    snprintf(buf, sizeof buf, "%d", HAL_PORT_LINUX_PWM_CHANNEL(gpio));
    int rc = sysfs_write(path, buf);
    if (rc != 0) emerg[gpio].active = 0;
    return rc;
}

static void out_unexport(int gpio) {
    char path[160], buf[12];
    if (gpio < 0 || gpio >= LINUX_PWM_MAX_GPIO) return;
    out_write(gpio, "enable", "0");
    snprintf(path, sizeof path, "%s/unexport", HAL_PORT_LINUX_PWMCHIP);
    snprintf(buf, sizeof buf, "%d", HAL_PORT_LINUX_PWM_CHANNEL(gpio));
    sysfs_write(path, buf);
    emerg[gpio].active = 0;
}

static uint64_t duty_ns(uint64_t period, float duty_pct) {
    if (!(duty_pct > 0.0f)) return 0; /* <= 0 or NaN */
    if (duty_pct >= 100.0f) return period;
    uint64_t d = (uint64_t)((double)period * (double)duty_pct / 100.0 + 0.5);
    return d > period ? period : d;
}

/* Configure one output, and enable it unless deferred. Duty goes to 0 first
 * so a shorter period is never refused for being below the old duty. */
static int out_configure(int gpio, uint64_t period, float duty_pct, int invert, int enable) {
    int rc = out_export(gpio);
    if (rc != 0) return rc;
    if ((rc = out_write(gpio, "enable", "0")) != 0) return rc;
    if ((rc = out_write(gpio, "duty_cycle", "0")) != 0) return rc;
    if ((rc = out_write_u64(gpio, "period", period)) != 0) return rc;
    if ((rc = out_write(gpio, "polarity", invert ? "inversed" : "normal")) != 0) return rc;
    if ((rc = out_write_u64(gpio, "duty_cycle", duty_ns(period, duty_pct))) != 0) return rc;
    if (enable) {
        if ((rc = out_write(gpio, "enable", "1")) != 0) return rc;
    }
    return 0;
}

static int slice_has_gpio(const linux_pwm_slice_t * s, int gpio) {
    return gpio >= 0 && (s->gpio[0] == gpio || s->gpio[1] == gpio);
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
    slices_init();
    if (channel < 0 || channel >= LINUX_PWM_CHANNELS || !(frequency > 0.0f)) return -EINVAL;
    if (has_a && (gpio_a < 0 || gpio_a >= LINUX_PWM_MAX_GPIO)) return -EINVAL;
    if (has_b && (gpio_b < 0 || gpio_b >= LINUX_PWM_MAX_GPIO)) return -EINVAL;

    double freq = phase_correct ? (double)frequency / 2.0 : (double)frequency;
    double period_f = 1e9 / freq + 0.5;
    if (!(period_f >= 1.0) || period_f > (double)UINT64_MAX) return -EINVAL;
    uint64_t period = (uint64_t)period_f;

    linux_pwm_slice_t * s = &slices[channel];
    linux_pwm_slice_t old = *s;
    linux_pwm_slice_t next = old;

    if (has_a) {
        next.gpio[0] = gpio_a;
        next.duty_pct[0] = duty_a;
        next.invert[0] = (invert & 1) != 0;
    }
    if (has_b) {
        next.gpio[1] = gpio_b;
        next.duty_pct[1] = duty_b;
        next.invert[1] = (invert & 2) != 0;
    }
    next.period_ns = period;
    next.pending_enable = (delaystart != 0 && (next.gpio[0] >= 0 || next.gpio[1] >= 0)) ? 1 : 0;

    /* A slice's outputs share its counter, and the driver won't change
     * the period while another of them runs: disable active outputs first. */
    for (int w = 0; w < 2; w++)
        if (old.gpio[w] >= 0) out_write(old.gpio[w], "enable", "0");

    int rc = 0;
    int configured[2] = {0, 0};
    for (int w = 0; w < 2; w++) {
        if (next.gpio[w] < 0) continue;
        rc = out_configure(next.gpio[w], period, next.duty_pct[w], next.invert[w], !delaystart);
        if (rc != 0) break;
        configured[w] = 1;
    }

    if (rc != 0) {
        /* Roll back any newly exported outputs and restore previous state. */
        for (int w = 0; w < 2; w++) {
            if (next.gpio[w] >= 0 && !slice_has_gpio(&old, next.gpio[w])) {
                if (configured[w] || emerg[next.gpio[w]].active) out_unexport(next.gpio[w]);
            }
        }
        if (old.period_ns > 0) {
            for (int w = 0; w < 2; w++) {
                if (old.gpio[w] >= 0) {
                    out_configure(old.gpio[w], old.period_ns, old.duty_pct[w],
                                  old.invert[w], !old.pending_enable);
                }
            }
        }
        return rc;
    }

    /* Unexport any old output whose GPIO was replaced by a different one. */
    for (int w = 0; w < 2; w++) {
        if (old.gpio[w] >= 0 && !slice_has_gpio(&next, old.gpio[w]))
            out_unexport(old.gpio[w]);
    }

    *s = next;
    return 0;
}

int hal_pwm_set_duty(int channel, int which, float duty_pct) {
    slices_init();
    if (channel < 0 || channel >= LINUX_PWM_CHANNELS || which < 0 || which > 1) return -EINVAL;
    linux_pwm_slice_t * s = &slices[channel];
    if (s->gpio[which] < 0) return -ENODEV;
    int rc = out_write_u64(s->gpio[which], "duty_cycle", duty_ns(s->period_ns, duty_pct));
    if (rc == 0) s->duty_pct[which] = duty_pct;
    return rc;
}

void hal_pwm_sync_channel(int channel, float duty_pct) {
    (void)duty_pct; /* sysfs does not expose counter phase offsets */
    slices_init();
    if (channel < 0 || channel >= LINUX_PWM_CHANNELS) return;
    linux_pwm_slice_t * s = &slices[channel];
    if (s->gpio[0] < 0 && s->gpio[1] < 0) return;
    for (int w = 0; w < 2; w++)
        if (s->gpio[w] >= 0) out_write(s->gpio[w], "enable", "0");
    s->pending_enable = 1;
}

void hal_pwm_sync_commit(void) {
    slices_init();
    for (int i = 0; i < LINUX_PWM_CHANNELS; i++) {
        linux_pwm_slice_t * s = &slices[i];
        if (!s->pending_enable) continue;
        for (int w = 0; w < 2; w++)
            if (s->gpio[w] >= 0) out_write(s->gpio[w], "enable", "1");
        s->pending_enable = 0;
    }
}

int hal_pwm_query(int channel, uint32_t * top, uint32_t * level_a, uint32_t * level_b) {
    (void)top;
    (void)level_a;
    (void)level_b;
    if (channel < 0 || channel >= LINUX_PWM_CHANNELS) return -EINVAL;
    return -ENOTSUP;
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
    s->pending_enable = 0;
}

static void raw_write_file(const char * path, const char * buf, size_t len) {
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return;
    ssize_t ignored = write(fd, buf, len);
    (void)ignored;
    close(fd);
}

void linux_pwm_emergency_stop(void) {
    if (!emerg_ready) return;
    for (int g = 0; g < LINUX_PWM_MAX_GPIO; g++) {
        if (!emerg[g].active) continue;
        emerg[g].active = 0;
        raw_write_file(emerg[g].enable_path, "0", 1);
        if (emerg[g].ch_len > 0)
            raw_write_file(pwm_unexport_path, emerg[g].ch_str, emerg[g].ch_len);
    }
}
