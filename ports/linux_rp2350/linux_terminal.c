/*
 * ports/linux_rp2350/linux_terminal.c — the terminal's size, and leaving
 * the hardware as it was when the program is killed.
 *
 * Kept apart from the MMBasic headers so the POSIX ones can be included
 * as they are.
 */

#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "linux_io.h"
#include "linux_terminal.h"

volatile sig_atomic_t linux_terminal_resized = 0;

static void on_winch(int sig) {
    (void)sig;
    linux_terminal_resized = 1;
}

void linux_terminal_watch_size(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_winch;
    sa.sa_flags = SA_RESTART;
    sigaction(SIGWINCH, &sa, NULL);
}

int linux_terminal_size(int * rows, int * cols) {
    struct winsize ws;
    linux_terminal_resized = 0;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) != 0) return -1;
    if (ws.ws_row == 0 || ws.ws_col == 0) return -1;
    *rows = ws.ws_row;
    *cols = ws.ws_col;
    return 0;
}

/* A hang-up (the ssh session closed) or a kill: stop the PWM and let the
 * pins go, then hand the signal on to the handler that was there, which
 * restores the terminal and dies of it (host_terminal.c). */
static const int fatal_signals[] = {SIGHUP, SIGTERM, SIGINT, SIGQUIT, SIGPIPE};
static void (*previous[sizeof fatal_signals / sizeof fatal_signals[0]])(int);

static void on_fatal(int sig) {
    linux_io_shutdown();
    for (size_t i = 0; i < sizeof fatal_signals / sizeof fatal_signals[0]; i++) {
        if (fatal_signals[i] != sig) continue;
        if (previous[i] != SIG_DFL && previous[i] != SIG_IGN && previous[i] != SIG_ERR) {
            previous[i](sig);
            return;
        }
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

static void at_exit(void) {
    linux_io_shutdown();
}

void linux_terminal_release_on_exit(void) {
    atexit(at_exit);
    for (size_t i = 0; i < sizeof fatal_signals / sizeof fatal_signals[0]; i++)
        previous[i] = signal(fatal_signals[i], on_fatal);
}
