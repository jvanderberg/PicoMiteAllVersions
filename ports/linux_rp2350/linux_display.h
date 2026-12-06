/*
 * ports/linux_rp2350/linux_display.h — port-level X11 display bridge.
 *
 * Implements ports/host_native/host_fb.h on top of drivers/x11_display,
 * owns console mirroring and keysym-to-terminal injection, and exposes
 * window lifecycle helpers to linux_main.c.
 */

#ifndef LINUX_DISPLAY_H
#define LINUX_DISPLAY_H

#include <stdbool.h>

/* Configure window title and initial size, install port callbacks on
 * drivers/x11_display, and wire Draw.c's buffer transfer pointers. */
void linux_display_configure(const char * title, int width, int height);

/* Switch display mode: 1 = native resolution (640x480), 2 = half resolution
 * (320x240) pixel-doubled 2x into the same X window. */
void linux_display_set_mode(int mode);

/* True when the X window is open and visible. */
bool linux_display_shown(void);

/* Flush and present any pending drawing to the X window. */
void linux_display_present(void);

/* At the end of a script: keep the window visible until a key is pressed
 * (in the X window or on the terminal) or the window is closed. */
void linux_display_hold(void);

#endif /* LINUX_DISPLAY_H */
