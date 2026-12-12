/*
 * ports/linux_rp2350/linux_io.h — the port's pin hooks (linux_io.c).
 */

#ifndef LINUX_RP2350_IO_H
#define LINUX_RP2350_IO_H

/* Precompute hardware teardown tables before installing signal handlers. */
void linux_io_init(void);

/* Stop every PWM output and release every GPIO line: at normal exit. */
void linux_io_shutdown(void);

/* Async-signal-safe teardown for fatal signal handlers. */
void linux_io_emergency_shutdown(void);

#endif /* LINUX_RP2350_IO_H */
