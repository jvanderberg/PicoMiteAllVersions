/*
 * drivers/x11_display/x11_display.h — MMBasic display driver backed by an
 * X11 server.
 *
 * Keeps the screen in an X window and FRAMEBUFFER F / L / FASTGFX back
 * planes in server pixmaps, translating MMBasic drawing primitives and
 * hal_display_accel_* hooks (passed on by the port) into X requests via x11_link.
 *
 * The window opens lazily on the first drawing command so console-only
 * programs never connect to an X server. Port-specific concerns (terminal
 * escape-sequence injection, console mirroring, host_fb.h globals) live in
 * the port via callbacks.
 */

#ifndef X11_DISPLAY_H
#define X11_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    X11_DISPLAY_MERGE_NOW = 0,
    X11_DISPLAY_MERGE_REPEAT = 1,
    X11_DISPLAY_MERGE_ABORT = 2,
} x11_display_merge_mode_t;

typedef struct {
    /* Delivered when a key is pressed in the X window (X11 keysym + XL_MOD_*). */
    void (*on_key)(int keysym, int mods);
    /* Delivered when the window's close button is clicked (after hiding). */
    void (*on_close)(void);
    /* Delivered whenever the window becomes visible (true) or hidden/lost (false). */
    void (*on_visibility)(bool visible);
    /* Delivered if the server fits the window to a different size on open. */
    void (*on_resize)(int width, int height);
} x11_display_callbacks_t;

/* Set the window title, initial size, and port callbacks before the window opens. */
void x11_display_configure(const char * title, int width, int height,
                           const x11_display_callbacks_t * cbs);

/* Switch the integer pixel scale factor (1 = native window resolution, 2 = 2x
 * pixel-doubled into the same window). Resets secondary planes and clears the
 * screen to Option.DefaultBC. */
void x11_display_set_scale(int scale);
int x11_display_scale(void);

/* Window state and lifecycle. */
bool x11_display_shown(void);
void x11_display_present(void);
void x11_display_hold(bool (*should_stop)(void));
void x11_display_service(void);
int x11_display_width(void);
int x11_display_height(void);

/* Drawing primitives and pixel readback. */
void x11_display_put_pixel(int x, int y, int c);
void x11_display_draw_rectangle(int x1, int y1, int x2, int y2, int c);
void x11_display_draw_bitmap(int x1, int y1, int width, int height, int scale, int fc, int bc,
                             unsigned char * bitmap);
void x11_display_scroll_lcd(int lines);
void x11_display_read_buffer(int x1, int y1, int x2, int y2, unsigned char * c);
void x11_display_draw_buffer(int x1, int y1, int x2, int y2, unsigned char * c);
void x11_display_draw_buffer_fast(int x1, int y1, int x2, int y2, int blank, unsigned char * p);
void x11_display_read_buffer_fast(int x1, int y1, int x2, int y2, unsigned char * c);
uint32_t x11_display_get_pixel(int x, int y);
void x11_display_write_screenshot(const char * path);

/* FRAMEBUFFER / LAYER planes. */
void x11_display_plane_reset(int colour);
void x11_display_plane_shutdown(void);
void x11_display_plane_clear_target(int colour);
void x11_display_plane_create(void);
void x11_display_plane_layer(int has_colour, int colour);
void x11_display_plane_write(char which);
void x11_display_plane_close(char which);
void x11_display_plane_merge(int has_colour, int colour, x11_display_merge_mode_t mode,
                             int has_rate, int rate_ms);
void x11_display_plane_sync(void);
void x11_display_plane_wait(void);
void x11_display_plane_copy(char from, char to);

/* FASTGFX back plane. create() returns the backing token pointer stored in WriteBuf. */
unsigned char * x11_display_fastgfx_create(void);
void x11_display_fastgfx_swap(int active);
void x11_display_fastgfx_close(void);
void x11_display_fastgfx_release(void);

/* hal/hal_display_accel.h's hooks, which the port defines and passes on
 * to the driver in use. */
bool x11_display_accel_line(int x1, int y1, int x2, int y2, int w, int c);
bool x11_display_accel_circle(int x, int y, int radius, int w, int c, int fill, double aspect);
bool x11_display_accel_triangle(int x0, int y0, int x1, int y1, int x2, int y2, int c, int fill);
bool x11_display_accel_blit_move(int x1, int y1, int x2, int y2, int w, int h);
bool x11_display_accel_scroll_h(int pixels, int hres, int vres);
bool x11_display_accel_scroll_v(int lines, int hres, int vres);
int x11_display_accel_blit_framebuffer(char src, char dst, int x1, int y1, int x2, int y2, int w,
                                       int h, int blank);
bool x11_display_accel_takes_frame_rows(void);
bool x11_display_accel_copy_frame(unsigned char * s, int xstart, int xend, int ystart, int yend,
                                  int odd);

#endif /* X11_DISPLAY_H */
