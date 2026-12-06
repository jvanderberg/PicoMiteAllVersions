/*
 * ports/linux_rp2350/linux_io.h — the port's pin hooks (linux_io.c).
 */

#ifndef LINUX_RP2350_IO_H
#define LINUX_RP2350_IO_H

/* Stop every PWM output and release every GPIO line: at exit. */
void linux_io_shutdown(void);

#endif /* LINUX_RP2350_IO_H */
