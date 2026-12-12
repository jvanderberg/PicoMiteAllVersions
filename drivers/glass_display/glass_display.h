/*
 * drivers/glass_display/glass_display.h — MMBasic display driver for the
 * HDMI display of rp2350-native-linux, drawn in directly through
 * /dev/glass (third_party/glass/glass.h), with no X server.
 *
 * The screen is the display's own framebuffer, in its SRAM: MODE 1 is
 * 640x480 with 4-bit pixels from the PicoMite's 16 colours (RGB121), MODE
 * 2 320x240 with 8-bit pixels from 256 (RGB332), doubled to fill the
 * screen. MMBasic draws into it as it would into a PicoMite VGA's
 * framebuffer, so the screen costs MMBasic no memory. FRAMEBUFFER F and L
 * and FASTGFX's back plane are buffers of the same format in MMBasic's
 * memory (150 KB each in MODE 1, 75 KB in MODE 2).
 *
 * The display is taken on the first drawing command, so console-only
 * programs never take it, and given back to the console's terminal
 * (glassterm) when MMBasic ends. Keys come from /dev/input and are handed
 * to the port as X keysyms (x11_link.h's XL_KEY_* and XL_MOD_*), so the
 * same translation serves both display drivers.
 *
 * The function set mirrors drivers/x11_display: the port picks one or the
 * other at start-up (glass_display_available()).
 */

#ifndef GLASS_DISPLAY_H
#define GLASS_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

#include "x11_display.h"

/* True when MMBasic runs on one of the display's consoles (/dev/ttyN, a
 * glassterm's terminal, or $GLASS_VT), /dev/glass is there and can show
 * 640x480 in 16 colours, and $DISPLAY is unset or that console's own. */
bool glass_display_available(void);

/* The port's callbacks: on_key (a keysym and XL_MOD_* as x11_display's) and
 * on_visibility (true when the display is taken; it is kept until MMBasic
 * exits, so false never comes).
 * on_close and on_resize are used as x11_display uses them. */
void glass_display_configure(const x11_display_callbacks_t * cbs);

/* MODE 1 (640x480, 16 colours) or MODE 2 (320x240, 256 colours). Resets
 * the planes and clears the screen to Option.DefaultBC. */
void glass_display_set_mode(int mode);

bool glass_display_shown(void);
void glass_display_present(void);
void glass_display_hold(bool (*should_stop)(void));
void glass_display_service(void);
int glass_display_width(void);
int glass_display_height(void);

/* Give the console back as it was, from a signal handler (async-signal
 * safe). */
void glass_display_emergency_release(void);

/* Drawing primitives and pixel readback: as x11_display's. */
void glass_display_put_pixel(int x, int y, int c);
void glass_display_draw_rectangle(int x1, int y1, int x2, int y2, int c);
void glass_display_draw_bitmap(int x1, int y1, int width, int height, int scale, int fc, int bc,
                               unsigned char * bitmap);
void glass_display_scroll_lcd(int lines);
void glass_display_read_buffer(int x1, int y1, int x2, int y2, unsigned char * c);
void glass_display_draw_buffer(int x1, int y1, int x2, int y2, unsigned char * c);
void glass_display_draw_buffer_fast(int x1, int y1, int x2, int y2, int blank, unsigned char * p);
void glass_display_read_buffer_fast(int x1, int y1, int x2, int y2, unsigned char * c);
uint32_t glass_display_get_pixel(int x, int y);
void glass_display_write_screenshot(const char * path);

/* FRAMEBUFFER / LAYER planes: as x11_display's. */
void glass_display_plane_reset(int colour);
void glass_display_plane_shutdown(void);
void glass_display_plane_clear_target(int colour);
void glass_display_plane_create(void);
void glass_display_plane_layer(int has_colour, int colour);
void glass_display_plane_write(char which);
void glass_display_plane_close(char which);
void glass_display_plane_merge(int has_colour, int colour, x11_display_merge_mode_t mode,
                               int has_rate, int rate_ms);
void glass_display_plane_sync(void);
void glass_display_plane_wait(void);
void glass_display_plane_copy(char from, char to);

/* FASTGFX back plane. */
unsigned char * glass_display_fastgfx_create(void);
void glass_display_fastgfx_swap(int active);
void glass_display_fastgfx_close(void);
void glass_display_fastgfx_release(void);

/* hal/hal_display_accel.h, for the port to call while this driver is the
 * display. Lines, circles and triangles are left to Draw.c (false). */
bool glass_display_accel_line(int x1, int y1, int x2, int y2, int w, int c);
bool glass_display_accel_circle(int x, int y, int radius, int w, int c, int fill, double aspect);
bool glass_display_accel_triangle(int x0, int y0, int x1, int y1, int x2, int y2, int c, int fill);
bool glass_display_accel_blit_move(int x1, int y1, int x2, int y2, int w, int h);
bool glass_display_accel_scroll_h(int pixels, int hres, int vres);
bool glass_display_accel_scroll_v(int lines, int hres, int vres);
int glass_display_accel_blit_framebuffer(char src, char dst, int x1, int y1, int x2, int y2, int w,
                                         int h, int blank);
bool glass_display_accel_takes_frame_rows(void);
bool glass_display_accel_copy_frame(unsigned char * s, int xstart, int xend, int ystart, int yend,
                                    int odd);

#endif /* GLASS_DISPLAY_H */
