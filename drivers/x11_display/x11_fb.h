/*
 * drivers/x11_display/x11_fb.h — MMBasic's display as an X window: what a
 * port needs beyond host_fb.h, which x11_fb.c implements in place of
 * ports/host_native/host_fb.c.
 *
 * The window opens on the first drawing command, not before, so a program
 * that only prints never starts an X server.
 */

#ifndef X11_FB_H
#define X11_FB_H

#include <stdbool.h>

/* The window's title and size (before it opens; the server may fit it to
 * its screen). Also puts the shape and BLIT hooks, and the image and
 * SPRITE buffer functions, in Draw.c. */
void x11_fb_configure(const char * title, int width, int height);

/* The window is open and showing. */
bool x11_fb_shown(void);

/* Send everything drawn so far to the screen. */
void x11_fb_present(void);

/* At the end of a program: keep the window up until a key is pressed (in
 * it, or in the terminal) or it is closed. Returns at once if it isn't
 * showing. */
void x11_fb_hold(void);

#endif /* X11_FB_H */
