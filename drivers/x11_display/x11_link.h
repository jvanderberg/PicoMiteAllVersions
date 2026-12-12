/*
 * drivers/x11_display/x11_link.h — the X server end of the X11 display:
 * one window, pixmaps, and drawing requests, over third_party/x11/x11.h.
 *
 * Nothing here knows about MMBasic (x11_display.c does), so MMBasic's
 * headers and x11.h never meet in one file.
 *
 * Colours are pixel values from xl_pixel(), or 0 and 1 on a bitmap. On the
 * board's HDMI display (crystalx at depth 4 or 2) a pixel is one of the
 * screen's 16 colours or 4 greys, the nearest to what was asked for.
 */

#ifndef X11_LINK_H
#define X11_LINK_H

#include <stdbool.h>
#include <stdint.h>

/* Something to draw on: the frame (what the window shows), a pixmap of the
 * screen's depth, or a 1-bit bitmap. */
typedef struct {
    uint32_t id;
    bool bitmap;
} xl_target;

/* Connect and open the window, w x h (the server may fit it to its
 * screen: see xl_width / xl_height). 0, or -1 with the reason on stderr. */
int xl_open(const char * title, int w, int h);
/* Still connected (false once the server has gone). */
bool xl_alive(void);
int xl_width(void);
int xl_height(void);

/* The window shown or hidden (its close button hides it). */
void xl_show(bool shown);
bool xl_shown(void);

/* The frame: what the window shows after xl_present(). */
xl_target xl_frame(void);

uint32_t xl_pixel(uint32_t rgb);
/* The colour a pixel value shows as, 0xRRGGBB. */
uint32_t xl_rgb(uint32_t pixel);

/* A pixmap w x h (bitmap: 1 bit deep); its contents start undefined. */
xl_target xl_pixmap(int w, int h, bool bitmap);
void xl_free(xl_target t);

/* Rectangles x, y, w, h; points x, y; segments x1, y1, x2, y2 (each a
 * 16-bit value). n is how many. */
void xl_fill_rects(xl_target t, uint32_t pixel, const int16_t * r, int n);
void xl_points(xl_target t, uint32_t pixel, const int16_t * p, int n);
void xl_segments(xl_target t, uint32_t pixel, const int16_t * s, int n);
/* A filled polygon of n points; convex lets the server take a faster way. */
void xl_fill_poly(xl_target t, uint32_t pixel, const int16_t * pts, int n, bool convex);
/* The ellipse in the box x, y, w, h: its outline line_width wide (0 is the
 * server's thinnest line), or filled. */
void xl_ellipse(xl_target t, uint32_t pixel, int x, int y, int w, int h, int line_width, bool fill);
/* Fill x, y, w, h where bitmap (placed at x, y) is set. */
void xl_stipple(xl_target t, uint32_t pixel, xl_target bitmap, int x, int y, int w, int h);
/* Copy w x h from (sx, sy) of src to (dx, dy) of dst; with a mask (id not
 * 0, the size of src), only where the mask is set. */
void xl_copy(xl_target src, xl_target dst, int sx, int sy, int w, int h, int dx, int dy,
             xl_target mask);
/* Set mask (a bitmap) where w x h of src is not pixel, clear it where it is:
 * what a copy of src through it leaves out is that one colour. */
void xl_mask_unlike(xl_target src, xl_target mask, uint32_t pixel, int w, int h);
/* Read w x h from (x, y) as 0xRRGGBB values, row by row. 0, or -1. */
int xl_read(xl_target t, int x, int y, int w, int h, uint32_t * rgb);
/* Write w x h at (x, y) from pixel values (xl_pixel), row by row. */
void xl_put(xl_target t, int x, int y, int w, int h, const uint32_t * pixels);

/* Show the frame and send everything. */
void xl_present(void);
/* The end of an animation frame (FASTGFX SWAP), on a server on this
 * machine (a Unix socket: crystalx on the board): waits until the server
 * has dealt with the frame before, then marks this one. One frame is in
 * flight at most, so a program can't run ahead of a server that shares
 * its CPU and bury it in frames it hasn't drawn. A server over the network
 * has its own CPU, and a wait there would cost every frame a round trip:
 * nothing is done. */
void xl_frame_fence(void);

/* What happened at the window. */
enum {
    XL_NONE,
    XL_KEY,   /* a key pressed */
    XL_CLOSE, /* its close button */
    XL_LOST,  /* the server has gone */
};
#define XL_MOD_SHIFT 1
#define XL_MOD_CTRL 4
#define XL_MOD_ALT 8
/* Keys: ASCII, or one of these (X keysyms). */
#define XL_KEY_BACKSPACE 0xff08
#define XL_KEY_TAB 0xff09
#define XL_KEY_RETURN 0xff0d
#define XL_KEY_ESCAPE 0xff1b
#define XL_KEY_HOME 0xff50
#define XL_KEY_LEFT 0xff51
#define XL_KEY_UP 0xff52
#define XL_KEY_RIGHT 0xff53
#define XL_KEY_DOWN 0xff54
#define XL_KEY_PAGE_UP 0xff55
#define XL_KEY_PAGE_DOWN 0xff56
#define XL_KEY_END 0xff57
#define XL_KEY_INSERT 0xff63
#define XL_KEY_KP_ENTER 0xff8d
#define XL_KEY_F1 0xffbe /* F2 to F12 follow */
#define XL_KEY_BACKTAB 0xfe20
#define XL_KEY_DELETE 0xffff
typedef struct {
    int type; /* XL_* */
    int key;
    int mods; /* XL_MOD_* */
} xl_event;
/* The next one, if any; never waits. */
bool xl_event_next(xl_event * e);

#endif /* X11_LINK_H */
