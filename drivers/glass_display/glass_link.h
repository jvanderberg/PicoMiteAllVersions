/*
 * drivers/glass_display/glass_link.h — the HDMI display's end of the glass
 * display: /dev/glass, the console and the input devices, over
 * third_party/glass/glass.h.
 *
 * Nothing here knows about MMBasic (glass_display.c does), so MMBasic's
 * headers and glass.h's POSIX ones never meet in one file.
 */

#ifndef GLASS_LINK_H
#define GLASS_LINK_H

#include <stdbool.h>
#include <stdint.h>

/* The display's formats. */
typedef enum {
    GL_640x480x4, /* 4-bit pixels, the leftmost in a byte's top half */
    GL_320x240x8, /* 8-bit pixels, doubled to fill the screen */
} gl_format;

/* On one of the display's consoles, with /dev/glass there and able to
 * show GL_640x480x4, and $DISPLAY unset or that console's own (:N). */
bool gl_available(void);
/* The display and the console taken, in format f. MMBasic's signal handlers
 * are left alone. 0, or -1 with the reason on stderr. */
int gl_open(gl_format f);
/* The display in format f from its next frame. 0, or -1 (as it was). */
int gl_reformat(gl_format f);
/* Where to draw: what is shown, or the picture kept while another console
 * is on view. Changes at a switch: fetch it again after gl_present(). */
uint8_t * gl_canvas(void);
/* The palette given last, and the console's switches. */
void gl_present(void);
/* r, g, b (0-255) for each of 16 colours (GL_640x480x4) or 256. */
void gl_palette(const uint8_t * rgb);
/* The next input event (linux/input.h's type, code, value): true, or false
 * when none is waiting. */
bool gl_event(int * type, int * code, int * value);
/* This console is on view (the display is drawn on). */
bool gl_active(void);
/* The console back to its terminal. Safe in a signal handler. */
void gl_restore(void);

#endif /* GLASS_LINK_H */
