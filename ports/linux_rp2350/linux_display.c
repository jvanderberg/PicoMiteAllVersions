/*
 * ports/linux_rp2350/linux_display.c — port-level bridge between
 * ports/host_native's host_fb.h / host_terminal.h conventions and the
 * portable drivers/x11_display driver.
 *
 * Owns:
 *   - host_fb.h global state and forwarding entry points
 *   - Draw.c buffer-transfer pointer wiring (DrawBuffer, DrawBLITBuffer,
 *     ReadBLITBuffer, DrawBufferFast, ReadBufferFast)
 *   - console mirroring into the X window (Option.DISPLAY_CONSOLE /
 *     OptionConsole + host_options_snapshot)
 *   - X11 keysym → VT100 escape-sequence translation and injection into
 *     host_terminal, plus BreakKey injection on window close
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "bytecode.h"
#include "host_fb.h"
#include "host_terminal.h"

#include "x11_display.h"
#include "x11_link.h"
#include "linux_display.h"

extern unsigned char OptionConsole;
extern void host_options_snapshot(void);

/* host_fb.h state. host_framebuffer stays NULL: pixels live in the X server. */
uint32_t * host_framebuffer = NULL;
uint32_t * host_fastgfx_back = NULL;
int host_fb_width = 640;
int host_fb_height = 480;
volatile uint32_t host_fb_generation = 0;
volatile uint32_t host_fb_config_generation = 0;

/* ------------------------------------------------------------------ */
/* Callbacks from drivers/x11_display                                  */
/* ------------------------------------------------------------------ */

static void mirror_console(bool on) {
    if (on) {
        Option.DISPLAY_CONSOLE = 1;
        OptionConsole |= 2;
    } else {
        Option.DISPLAY_CONSOLE = 0;
        OptionConsole &= (unsigned char)~2;
    }
    /* error() reloads Option from the snapshot */
    host_options_snapshot();
}

static void on_resize(int width, int height) {
    host_fb_width = width;
    host_fb_height = height;
    HRes = (short)width;
    VRes = (short)height;
    host_fb_config_generation++;
}

static void inject(const char * s) {
    host_terminal_inject(s, (int)strlen(s));
}

/* Translate an X keysym into the terminal sequence runtime_console_escdecode.c reads. */
static void on_key(int k, int mods) {
    static const char * const fkeys[12] = {
        "\033OP",
        "\033OQ",
        "\033OR",
        "\033OS",
        "\033[15~",
        "\033[17~",
        "\033[18~",
        "\033[19~",
        "\033[20~",
        "\033[21~",
        "\033[23~",
        "\033[24~",
    };
    switch (k) {
    case XL_KEY_UP:
        inject("\033[A");
        return;
    case XL_KEY_DOWN:
        inject("\033[B");
        return;
    case XL_KEY_RIGHT:
        inject("\033[C");
        return;
    case XL_KEY_LEFT:
        inject("\033[D");
        return;
    case XL_KEY_HOME:
        inject("\033[H");
        return;
    case XL_KEY_END:
        inject("\033[F");
        return;
    case XL_KEY_INSERT:
        inject("\033[2~");
        return;
    case XL_KEY_DELETE:
        inject("\033[3~");
        return;
    case XL_KEY_PAGE_UP:
        inject("\033[5~");
        return;
    case XL_KEY_PAGE_DOWN:
        inject("\033[6~");
        return;
    case XL_KEY_TAB:
        inject(mods & XL_MOD_SHIFT ? "\033[Z" : "\t");
        return;
    case XL_KEY_BACKTAB:
        inject("\033[Z");
        return;
    case XL_KEY_BACKSPACE:
        inject("\b");
        return;
    case XL_KEY_RETURN:
    case XL_KEY_KP_ENTER:
        inject("\r");
        return;
    case XL_KEY_ESCAPE:
        inject("\033");
        return;
    default:
        break;
    }
    if (k >= XL_KEY_F1 && k < XL_KEY_F1 + 12) {
        inject(fkeys[k - XL_KEY_F1]);
    } else if (k > 0 && k < 0x7f) {
        char b[2] = {(char)k, 0};
        if ((mods & XL_MOD_CTRL) && ((k >= '@' && k <= '_') || (k >= 'a' && k <= 'z')))
            b[0] = (char)(k & 0x1f);
        host_terminal_inject(b, 1);
    }
}

static void on_close(void) {
    /* break the program, as Ctrl-C would */
    char b = (char)BreakKey;
    host_terminal_inject(&b, 1);
}

static bool terminal_key_pressed(void) {
    return host_raw_mode_is_active() && host_read_byte_nonblock() >= 0;
}

/* ------------------------------------------------------------------ */
/* host_fb.h implementation                                            */
/* ------------------------------------------------------------------ */

void host_fb_put_pixel(int x, int y, int c) {
    x11_display_put_pixel(x, y, c);
}

void host_fb_draw_rectangle(int x1, int y1, int x2, int y2, int c) {
    x11_display_draw_rectangle(x1, y1, x2, y2, c);
}

void host_fb_fill_rect(int x1, int y1, int x2, int y2, int c) {
    x11_display_draw_rectangle(x1, y1, x2, y2, c);
}

void host_fb_draw_bitmap(int x1, int y1, int width, int height, int scale, int fc, int bc,
                         unsigned char * bitmap) {
    x11_display_draw_bitmap(x1, y1, width, height, scale, fc, bc, bitmap);
}

void host_fb_scroll_lcd(int lines) {
    x11_display_scroll_lcd(lines);
}

void host_fb_read_buffer(int x1, int y1, int x2, int y2, unsigned char * c) {
    x11_display_read_buffer(x1, y1, x2, y2, c);
}

uint32_t host_runtime_get_pixel(int x, int y) {
    return x11_display_get_pixel(x, y);
}

void host_framebuffer_reset_runtime(int colour) {
    x11_display_plane_reset(colour);
}

void host_framebuffer_shutdown_runtime(void) {
    x11_display_plane_shutdown();
}

void host_framebuffer_clear_target(int colour) {
    x11_display_plane_clear_target(colour);
}

void host_framebuffer_create(void) {
    x11_display_plane_create();
}

void host_framebuffer_layer(int has_colour, int colour) {
    x11_display_plane_layer(has_colour, colour);
}

void host_framebuffer_write(char which) {
    x11_display_plane_write(which);
}

void host_framebuffer_close(char which) {
    if (which == 0 || which == BC_FB_TARGET_DEFAULT) which = 'A';
    x11_display_plane_close(which);
}

void host_framebuffer_merge(int has_colour, int colour, int mode, int has_rate, int rate_ms) {
    x11_display_merge_mode_t xmode;
    switch (mode) {
    case BC_FB_MERGE_MODE_NOW:
    case BC_FB_MERGE_MODE_B:
        xmode = X11_DISPLAY_MERGE_NOW;
        break;
    case BC_FB_MERGE_MODE_R:
        xmode = X11_DISPLAY_MERGE_REPEAT;
        break;
    case BC_FB_MERGE_MODE_A:
        xmode = X11_DISPLAY_MERGE_ABORT;
        break;
    default:
        error("Syntax");
        return;
    }
    x11_display_plane_merge(has_colour, colour, xmode, has_rate, rate_ms);
}

void host_framebuffer_sync(void) {
    x11_display_plane_sync();
}

void host_framebuffer_wait(void) {
    x11_display_plane_wait();
}

void host_framebuffer_copy(char from, char to, int background) {
    (void)background;
    x11_display_plane_copy(from, to);
}

void host_framebuffer_service(void) {
    x11_display_service();
}

void host_fb_fastgfx_create(void) {
    host_fastgfx_back = (uint32_t *)(void *)x11_display_fastgfx_create();
}

void host_fb_fastgfx_swap(int active) {
    x11_display_fastgfx_swap(active);
}

void host_fb_fastgfx_close(void) {
    x11_display_fastgfx_close();
    host_fastgfx_back = NULL;
}

void host_fb_fastgfx_release(void) {
    x11_display_fastgfx_release();
    host_fastgfx_back = NULL;
}

void host_fb_write_screenshot(const char * path) {
    x11_display_write_screenshot(path);
}

int host_runtime_width(void) {
    return host_fb_width;
}

int host_runtime_height(void) {
    return host_fb_height;
}

/* ------------------------------------------------------------------ */
/* linux_display.h                                                     */
/* ------------------------------------------------------------------ */

void linux_display_configure(const char * title, int width, int height) {
    static const x11_display_callbacks_t cbs = {
        .on_key = on_key,
        .on_close = on_close,
        .on_visibility = mirror_console,
        .on_resize = on_resize,
    };
    if (width > 0 && height > 0) {
        host_fb_width = width;
        host_fb_height = height;
    }
    x11_display_configure(title, width, height, &cbs);
    DrawBuffer = x11_display_draw_buffer;
    DrawBLITBuffer = x11_display_draw_buffer;
    ReadBLITBuffer = x11_display_read_buffer;
    DrawBufferFast = x11_display_draw_buffer_fast;
    ReadBufferFast = x11_display_read_buffer_fast;
}

void linux_display_set_mode(int mode) {
    bc_fastgfx_reset();
    x11_display_set_scale(mode == 2 ? 2 : 1);
}

bool linux_display_shown(void) {
    return x11_display_shown();
}

void linux_display_present(void) {
    x11_display_present();
}

void linux_display_hold(void) {
    x11_display_hold(terminal_key_pressed);
}
