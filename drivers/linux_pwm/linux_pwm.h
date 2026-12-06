/*
 * drivers/linux_pwm/linux_pwm.h — what hal_pwm_linux.c offers its port
 * beyond hal/hal_pwm.h.
 */

#ifndef LINUX_PWM_H
#define LINUX_PWM_H

/* Async-signal-safe emergency teardown: disables and unexports every
 * active PWM output using precomputed sysfs paths and raw open/write/close.
 * Safe to call from a fatal signal handler after hal_pwm_init(). */
void linux_pwm_emergency_stop(void);

#endif /* LINUX_PWM_H */
