/*
 * ports/linux_rp2350/linux_display.h — port-level display bridge.
 *
 * Implements ports/host_native/host_fb.h on top of drivers/glass_display
 * (the HDMI display, from one of its consoles) or drivers/x11_display, owns console mirroring and keysym-to-terminal injection, and exposes
 * window lifecycle helpers to linux_main.c.
 */

#ifndef LINUX_DISPLAY_H
#define LINUX_DISPLAY_H

#include <stdbool.h>

/* Choose the driver (the HDMI display when on one of its consoles, unless
 * x11_only), configure the X window's title and initial size, install the
 * port callbacks, and wire Draw.c's buffer transfer pointers. */
void linux_display_configure(const char * title, int width, int height, bool x11_only);

/* Switch display mode: 1 = native resolution (640x480 on the HDMI display,
 * 16 colours), 2 = half resolution (320x240, 256 colours on the HDMI
 * display) pixel-doubled 2x. */
void linux_display_set_mode(int mode);

/* True when the display is drawn on: the X window open and visible, or the
 * HDMI display taken. */
bool linux_display_shown(void);

/* Flush and present any pending drawing. */
void linux_display_present(void);

/* At the end of a script: keep the picture up until a key is pressed (in
 * the X window, on the HDMI display's keyboard, or on the terminal) or the
 * window is closed. */
void linux_display_hold(void);

/* From a fatal signal's handler: the HDMI display's console back to its
 * terminal (async-signal-safe). */
void linux_display_emergency_release(void);

#endif /* LINUX_DISPLAY_H */
