/*
 * ports/linux_rp2350/linux_terminal.h — linux_terminal.c.
 */

#ifndef LINUX_RP2350_TERMINAL_H
#define LINUX_RP2350_TERMINAL_H

#include <signal.h>

/* Set by SIGWINCH; cleared by linux_terminal_size(). */
extern volatile sig_atomic_t linux_terminal_resized;

void linux_terminal_watch_size(void);

/* The terminal's size in cells: 0, or -1 when stdout isn't a terminal. */
int linux_terminal_size(int * rows, int * cols);

/* Stop the PWM and release the pins at exit and on a fatal signal. Call
 * after host_raw_mode_enter(), whose own signal handlers it chains to. */
void linux_terminal_release_on_exit(void);

#endif /* LINUX_RP2350_TERMINAL_H */
