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

#include "linux_display.h"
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

/* A hang-up (the ssh session closed) or a kill: give the HDMI display's
 * console back, stop the PWM and let the pins go via the async-signal-safe
 * path, then hand the signal on to the
 * previous handler (host_terminal.c restores the terminal and dies of it). */
static const int fatal_signals[] = {SIGHUP, SIGTERM, SIGINT, SIGQUIT, SIGPIPE,
                                    SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};
static struct sigaction previous[sizeof fatal_signals / sizeof fatal_signals[0]];
static volatile sig_atomic_t in_fatal = 0;

static void on_fatal(int sig) {
    if (in_fatal) _exit(128 + sig);
    in_fatal = 1;
    linux_display_emergency_release();
    linux_io_emergency_shutdown();
    for (size_t i = 0; i < sizeof fatal_signals / sizeof fatal_signals[0]; i++) {
        if (fatal_signals[i] != sig) continue;
        if (previous[i].sa_handler != SIG_DFL &&
            previous[i].sa_handler != SIG_IGN &&
            !(previous[i].sa_flags & SA_SIGINFO)) {
            previous[i].sa_handler(sig);
            _exit(128 + sig);
        }
        break;
    }
    struct sigaction dfl;
    memset(&dfl, 0, sizeof dfl);
    dfl.sa_handler = SIG_DFL;
    sigaction(sig, &dfl, NULL);
    raise(sig);
    _exit(128 + sig);
}

static void at_exit(void) {
    linux_io_shutdown();
}

void linux_terminal_release_on_exit(void) {
    atexit(at_exit);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_fatal;
    for (size_t i = 0; i < sizeof fatal_signals / sizeof fatal_signals[0]; i++)
        sigaction(fatal_signals[i], &sa, &previous[i]);
}
