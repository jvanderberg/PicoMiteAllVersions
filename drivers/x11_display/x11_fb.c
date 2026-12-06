/*
 * drivers/x11_display/x11_fb.c — MMBasic's display in an X window.
 *
 * In place of ports/host_native/host_fb.c, which keeps the picture in this
 * process's memory, this keeps it in the X server: the screen is the
 * window, FRAMEBUFFER F and L and FASTGFX's back plane are pixmaps, and
 * the drawing commands become X requests (x11_link.c makes them):
 *
 *   rectangles, and runs of pixels   PolyFillRectangle, gathered up
 *   lines, circles, triangles        PolySegment, FillPoly, PolyArc (the
 *                                    shape hooks in Draw.c)
 *   text                             each glyph a bitmap, cached in the
 *                                    server, drawn as a stipple
 *   scrolling, FRAMEBUFFER COPY,     CopyArea
 *   FASTGFX SWAP
 *   FRAMEBUFFER MERGE                CopyArea through a mask of where the
 *                                    layer isn't its transparent colour
 *
 * so a frame costs a few hundred bytes of requests, not its pixels. On the
 * board the server is crystalx on the HDMI display (16 colours, or 4
 * greys): every colour is drawn as the nearest it has.
 *
 * The window opens on the first drawing command. While it is open the
 * console is shown in it too (OPTION CONSOLE BOTH), as on a PicoMite with
 * a screen. Its close button hides it and breaks the program (as Ctrl-C);
 * the next drawing command shows it again. Keys typed in it reach the
 * console as the terminal would send them.
 *
 * MMBasic's 4-bit framebuffer code (BLIT FRAMEBUFFER, and BLIT and SPRITE
 * paths that use WriteBuf as memory) still sees FrameBuf, LayerBuf and
 * WriteBuf as buffers of HRes * VRes / 2 bytes, so each plane has one,
 * which nothing shows.
 */

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "bytecode.h"
#include "host_fb.h"
#include "host_terminal.h"
#include "host_time.h"

#include "x11_fb.h"
#include "x11_link.h"

extern unsigned char * DisplayBuf;
extern unsigned char OptionConsole;
extern void host_options_snapshot(void);

/* host_fb.h's state. host_framebuffer stays NULL: no pixels here. */
uint32_t * host_framebuffer = NULL;
uint32_t * host_fastgfx_back = NULL;
int host_fb_width = 640;
int host_fb_height = 480;
volatile uint32_t host_fb_generation = 0;
volatile uint32_t host_fb_config_generation = 0;

/* How long the screen may lag the drawing, and how often to look for
 * keys: a frame at 50 a second. */
#define PRESENT_US 20000
#define POLL_US 10000

static const char * title = "MMBasic";
enum window_state {
    WIN_NONE, /* not opened yet */
    WIN_OPEN,
    WIN_LOST, /* the server has gone */
};
static enum window_state win;
/* The screen's colour until the window opens (CLS before it does). */
static uint32_t start_colour;
static bool dirty; /* the screen has changed since it was last presented */
static uint64_t last_present_us, last_poll_us;

/* A drawing target besides the screen: its pixmap, and the memory that
 * stands for it in FrameBuf / LayerBuf / WriteBuf. */
typedef struct {
    xl_target pm;
    unsigned char * token;
} plane;
static plane frame_plane, layer_plane, fast_plane;
static xl_target layer_mask; /* where the layer is not transparent */
static uint32_t layer_transparent;
static uint64_t next_merge_us;
/* DisplayBuf: the screen. */
static unsigned char display_token[4];

static void present(void);

/* ------------------------------------------------------------------ */
/* The window                                                          */
/* ------------------------------------------------------------------ */

/* The console in the window too, or not. */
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

/* Rectangles waiting to be sent: all one colour, on one target. */
#define MAX_RECTS 256
static int16_t rects[MAX_RECTS * 4];
static int nrects;
static xl_target rect_target;
static uint32_t rect_pixel;

static void flush(void) {
    if (nrects == 0) return;
    xl_fill_rects(rect_target, rect_pixel, rects, nrects);
    nrects = 0;
}

static void lost(void) {
    win = WIN_LOST;
    nrects = 0;
    mirror_console(false);
}

static bool open_window(void) {
    if (xl_open(title, host_fb_width, host_fb_height) != 0) return false;
    win = WIN_OPEN;
    if (xl_width() != host_fb_width || xl_height() != host_fb_height) {
        host_fb_width = xl_width();
        host_fb_height = xl_height();
        HRes = (short)host_fb_width;
        VRes = (short)host_fb_height;
        host_fb_config_generation++;
    }
    if (start_colour != 0) {
        int16_t all[4] = {0, 0, (int16_t)host_fb_width, (int16_t)host_fb_height};
        xl_fill_rects(xl_frame(), xl_pixel(start_colour), all, 1);
    }
    mirror_console(true);
    dirty = true;
    present();
    return true;
}

/* Connected, with the window showing (show: or hidden, if it is). Raises
 * an MMBasic error when there is no X server. */
static void ready_to(bool show) {
    if (win == WIN_OPEN && !xl_alive()) lost();
    if (win == WIN_LOST) error("The X display has gone");
    if (win == WIN_NONE && !open_window())
        error("Cannot open the X display: set DISPLAY, or run on the board's HDMI console");
    if (show && !xl_shown()) {
        xl_show(true);
        mirror_console(true);
    }
}

static void ready(void) {
    ready_to(true);
}

static void present(void) {
    if (win != WIN_OPEN) return;
    flush();
    xl_present();
    dirty = false;
    last_present_us = host_now_us();
}

/* ------------------------------------------------------------------ */
/* Targets and colours                                                 */
/* ------------------------------------------------------------------ */

static void bind_display(void) {
    DisplayBuf = display_token;
    if (FrameBuf == NULL) FrameBuf = DisplayBuf;
    if (LayerBuf == NULL) LayerBuf = DisplayBuf;
}

static xl_target target_of(const unsigned char * buf) {
    if (buf != NULL && buf != DisplayBuf) {
        if (buf == frame_plane.token) return frame_plane.pm;
        if (buf == layer_plane.token) return layer_plane.pm;
        if (buf == fast_plane.token) return fast_plane.pm;
    }
    return xl_frame();
}

/* Where drawing goes: WriteBuf's target. */
static xl_target current(void) {
    bind_display();
    return target_of(WriteBuf);
}

static bool is_screen(xl_target t) {
    return t.id == xl_frame().id;
}

static void touched(xl_target t) {
    if (is_screen(t)) dirty = true;
}

static uint32_t pixel(int c) {
    return xl_pixel((uint32_t)c & 0xFFFFFFu);
}

/* X's coordinates are 16 bits. */
static int16_t c16(MMFLOAT v) {
    if (v < -16000) return -16000;
    if (v > 16000) return 16000;
    return (int16_t)floor(v + 0.5);
}

static void queue_rect(xl_target t, uint32_t p, int x, int y, int w, int h) {
    int16_t * r;
    if (nrects > 0 && (t.id != rect_target.id || p != rect_pixel)) flush();
    if (nrects > 0) {
        /* the next pixel of a row: make the last rectangle longer */
        r = &rects[(nrects - 1) * 4];
        if (h == 1 && r[3] == 1 && r[1] == y && r[0] + r[2] == x && r[2] + w < 16000) {
            r[2] = (int16_t)(r[2] + w);
            return;
        }
    }
    if (nrects == MAX_RECTS) flush();
    rect_target = t;
    rect_pixel = p;
    r = &rects[nrects++ * 4];
    r[0] = (int16_t)x;
    r[1] = (int16_t)y;
    r[2] = (int16_t)w;
    r[3] = (int16_t)h;
}

/* Fill a whole target. */
static void fill_all(xl_target t, uint32_t p) {
    queue_rect(t, p, 0, 0, host_fb_width, host_fb_height);
    touched(t);
}

/* ------------------------------------------------------------------ */
/* Keys from the window                                                */
/* ------------------------------------------------------------------ */

static void inject(const char * s) {
    host_terminal_inject(s, (int)strlen(s));
}

/* As a terminal sends it: what runtime_console_escdecode.c reads. */
static void key(int k, int mods) {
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

static bool is_modifier(int k) {
    return k >= 0xffe1 && k <= 0xffee; /* Shift_L to Hyper_R */
}

static void poll_events(void) {
    xl_event e;
    while (win == WIN_OPEN && xl_event_next(&e)) {
        switch (e.type) {
        case XL_KEY:
            key(e.key, e.mods);
            break;
        case XL_CLOSE: {
            /* hidden, and the program broken off, as Ctrl-C would */
            char b = (char)BreakKey;
            xl_show(false);
            mirror_console(false);
            host_terminal_inject(&b, 1);
            break;
        }
        case XL_LOST:
            lost();
            break;
        default:
            break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Pixels, rectangles, text: Draw.c's function pointers                */
/* ------------------------------------------------------------------ */

void host_fb_put_pixel(int x, int y, int c) {
    xl_target t;
    if (x < 0 || y < 0 || x >= host_fb_width || y >= host_fb_height) return;
    ready();
    t = current();
    queue_rect(t, pixel(c), x, y, 1, 1);
    touched(t);
}

void host_fb_draw_rectangle(int x1, int y1, int x2, int y2, int c) {
    xl_target t;
    /* inclusive, as the device DrawRectangle functions are */
    if (x1 > x2) {
        int s = x1;
        x1 = x2;
        x2 = s;
    }
    if (y1 > y2) {
        int s = y1;
        y1 = y2;
        y2 = s;
    }
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 >= host_fb_width) x2 = host_fb_width - 1;
    if (y2 >= host_fb_height) y2 = host_fb_height - 1;
    if (x1 > x2 || y1 > y2) return;
    /* Clearing the screen (CLS) neither opens the window nor shows it. */
    if (x1 == 0 && y1 == 0 && x2 == host_fb_width - 1 && y2 == host_fb_height - 1 &&
        (WriteBuf == NULL || WriteBuf == DisplayBuf)) {
        if (win == WIN_NONE) {
            start_colour = (uint32_t)c & 0xFFFFFFu;
            return;
        }
        ready_to(false);
    } else {
        ready();
    }
    t = current();
    queue_rect(t, pixel(c), x1, y1, x2 - x1 + 1, y2 - y1 + 1);
    touched(t);
}

void host_fb_fill_rect(int x1, int y1, int x2, int y2, int c) {
    host_fb_draw_rectangle(x1, y1, x2, y2, c);
}

/* The bits of DrawBitmap's bitmap: row by row, as host_fb.c reads them. */
static int bitmap_bit(const unsigned char * bitmap, int total_bits, int n) {
    return (bitmap[n / 8] >> ((total_bits - n - 1) % 8)) & 1;
}

/* The set bits of a bitmap, scaled, as rectangles on t: a run of them in
 * a row is one. */
static void bitmap_runs(xl_target t, uint32_t p, int x0, int y0, int width, int height, int scale,
                        const unsigned char * bitmap) {
    int total = width * height;
    for (int row = 0; row < height; row++) {
        int col = 0;
        while (col < width) {
            int start;
            while (col < width && !bitmap_bit(bitmap, total, row * width + col)) col++;
            if (col == width) break;
            start = col;
            while (col < width && bitmap_bit(bitmap, total, row * width + col)) col++;
            queue_rect(t, p, x0 + start * scale, y0 + row * scale, (col - start) * scale, scale);
        }
    }
}

/* Glyphs (and other small bitmaps) kept in the server as 1-bit pixmaps,
 * so drawing one again is one request. */
#define GLYPHS 256
#define GLYPH_MAX_BYTES 512
#define GLYPH_MAX_SIDE 256
typedef struct {
    uint32_t hash;
    int16_t width, height, scale;
    uint16_t nbytes;
    unsigned char * bits;
    xl_target pm;
} glyph;
static glyph glyphs[GLYPHS];

static glyph * glyph_for(const unsigned char * bitmap, int width, int height, int scale) {
    int nbytes = (width * height + 7) / 8;
    uint32_t h = 2166136261u;
    glyph * g;

    if (nbytes > GLYPH_MAX_BYTES || width * scale > GLYPH_MAX_SIDE || height * scale > GLYPH_MAX_SIDE)
        return NULL;
    for (int i = 0; i < nbytes; i++) h = (h ^ bitmap[i]) * 16777619u;
    h = (h ^ (uint32_t)(width << 16 | height << 4 | scale)) * 16777619u;
    g = &glyphs[(h ^ (h >> 16)) % GLYPHS];
    if (g->pm.id != 0 && g->hash == h && g->width == width && g->height == height &&
        g->scale == scale && g->nbytes == nbytes && memcmp(g->bits, bitmap, (size_t)nbytes) == 0)
        return g;

    if (g->pm.id != 0) xl_free(g->pm);
    free(g->bits);
    memset(g, 0, sizeof *g);
    g->bits = malloc((size_t)nbytes);
    if (g->bits == NULL) return NULL;
    memcpy(g->bits, bitmap, (size_t)nbytes);
    g->hash = h;
    g->width = (int16_t)width;
    g->height = (int16_t)height;
    g->scale = (int16_t)scale;
    g->nbytes = (uint16_t)nbytes;
    g->pm = xl_pixmap(width * scale, height * scale, true);
    flush();
    fill_all(g->pm, 0); /* (bigger than it: clipped) */
    bitmap_runs(g->pm, 1, 0, 0, width, height, scale, bitmap);
    flush();
    return g;
}

void host_fb_draw_bitmap(int x1, int y1, int width, int height, int scale, int fc, int bc,
                         unsigned char * bitmap) {
    xl_target t;
    glyph * g;
    int w, h;

    if (!bitmap || width <= 0 || height <= 0) return;
    if (scale < 1) scale = 1;
    w = width * scale;
    h = height * scale;
    if (x1 >= host_fb_width || y1 >= host_fb_height || x1 + w <= 0 || y1 + h <= 0) return;
    ready();
    t = current();
    touched(t);
    if (bc >= 0) queue_rect(t, pixel(bc), x1, y1, w, h);
    if (fc < 0) return;
    g = glyph_for(bitmap, width, height, scale);
    if (g == NULL) {
        bitmap_runs(t, pixel(fc), x1, y1, width, height, scale, bitmap);
        return;
    }
    flush();
    xl_stipple(t, pixel(fc), g->pm, x1, y1, w, h);
}

void host_fb_scroll_lcd(int lines) {
    xl_target n;
    int w = host_fb_width, h = host_fb_height, a = lines < 0 ? -lines : lines;
    if (lines == 0 || win == WIN_NONE) return; /* nothing there yet */
    ready();
    flush();
    n = xl_frame();
    if (a >= h) {
        fill_all(n, pixel(gui_bcolour));
        return;
    }
    if (lines > 0) {
        xl_copy(n, n, 0, lines, w, h - lines, 0, 0, (xl_target){0, false});
        queue_rect(n, pixel(gui_bcolour), 0, h - lines, w, lines);
    } else {
        xl_copy(n, n, 0, 0, w, h - a, 0, a, (xl_target){0, false});
        queue_rect(n, pixel(gui_bcolour), 0, 0, w, a);
    }
    dirty = true;
}

/* The pixels of t (the screen when its id is 0) in x, y, w, h (outside it:
 * 0), as 0xRRGGBB. */
static void read_from(xl_target t, int x, int y, int w, int h, uint32_t * out) {
    int ix = x < 0 ? 0 : x, iy = y < 0 ? 0 : y;
    int ex = x + w > host_fb_width ? host_fb_width : x + w;
    int ey = y + h > host_fb_height ? host_fb_height : y + h;
    uint32_t * part;

    for (int i = 0; i < w * h; i++) out[i] = win == WIN_NONE ? start_colour : 0;
    if (win != WIN_OPEN || ix >= ex || iy >= ey) return;
    flush();
    if (t.id == 0) t = xl_frame();
    part = malloc((size_t)(ex - ix) * (size_t)(ey - iy) * sizeof *part);
    if (part == NULL) return;
    if (xl_read(t, ix, iy, ex - ix, ey - iy, part) == 0) {
        for (int r = iy; r < ey; r++)
            memcpy(&out[(r - y) * w + (ix - x)], &part[(size_t)(r - iy) * (size_t)(ex - ix)],
                   (size_t)(ex - ix) * sizeof *out);
    }
    free(part);
}

/* Three bytes a pixel, B, G, R, as the device ReadBuffer functions; from
 * where drawing goes (FRAMEBUFFER WRITE), as theirs read. */
void host_fb_read_buffer(int x1, int y1, int x2, int y2, unsigned char * c) {
    uint32_t * px;
    xl_target none = {0, false};
    int w, h;
    if (!c) return;
    if (x1 > x2) {
        int s = x1;
        x1 = x2;
        x2 = s;
    }
    if (y1 > y2) {
        int s = y1;
        y1 = y2;
        y2 = s;
    }
    w = x2 - x1 + 1;
    h = y2 - y1 + 1;
    px = malloc((size_t)w * (size_t)h * sizeof *px);
    if (px == NULL) error("Not enough memory");
    read_from(win == WIN_OPEN ? current() : none, x1, y1, w, h, px);
    for (int i = 0; i < w * h; i++) {
        *c++ = (unsigned char)(px[i] & 0xFF);
        *c++ = (unsigned char)((px[i] >> 8) & 0xFF);
        *c++ = (unsigned char)((px[i] >> 16) & 0xFF);
    }
    free(px);
}

/* PIXEL(x, y) in the VM: as ReadBuffer, where drawing goes. */
uint32_t host_runtime_get_pixel(int x, int y) {
    uint32_t p;
    read_from(win == WIN_OPEN ? current() : (xl_target){0, false}, x, y, 1, 1, &p);
    return p;
}

/* DrawBuffer: three bytes a pixel, B, G, R (BLIT WRITE, LOAD IMAGE and
 * the rest), as an image. */
static void draw_buffer(int x1, int y1, int x2, int y2, unsigned char * c) {
    int w, cx0, cy0, cx1, cy1, cw, ch;
    uint32_t * px;
    xl_target t;
    if (!c) return;
    if (x1 > x2) {
        int s = x1;
        x1 = x2;
        x2 = s;
    }
    if (y1 > y2) {
        int s = y1;
        y1 = y2;
        y2 = s;
    }
    w = x2 - x1 + 1;
    cx0 = x1 < 0 ? 0 : x1;
    cy0 = y1 < 0 ? 0 : y1;
    cx1 = x2 >= host_fb_width ? host_fb_width - 1 : x2;
    cy1 = y2 >= host_fb_height ? host_fb_height - 1 : y2;
    if (cx0 > cx1 || cy0 > cy1) return;
    cw = cx1 - cx0 + 1;
    ch = cy1 - cy0 + 1;
    ready();
    t = current();
    if (cw == 1 && ch == 1) { /* a line put back a pixel at a time */
        const unsigned char * s = c + ((size_t)(cy0 - y1) * (size_t)w + (size_t)(cx0 - x1)) * 3;
        queue_rect(t, pixel(s[2] << 16 | s[1] << 8 | s[0]), cx0, cy0, 1, 1);
        touched(t);
        return;
    }
    px = malloc((size_t)cw * (size_t)ch * sizeof *px);
    if (px == NULL) error("Not enough memory");
    for (int r = 0; r < ch; r++) {
        const unsigned char * s = c + ((size_t)(cy0 - y1 + r) * (size_t)w + (size_t)(cx0 - x1)) * 3;
        for (int i = 0; i < cw; i++, s += 3)
            px[(size_t)r * (size_t)cw + (size_t)i] = pixel(s[2] << 16 | s[1] << 8 | s[0]);
    }
    flush();
    xl_put(t, cx0, cy0, cw, ch, px);
    free(px);
    touched(t);
}

/* SPRITE's buffers and BLIT MEMORY's rows: a nibble a pixel (a colour of
 * colours[]), the first in the low half of each byte. */
extern const int colours[16];

static int nibble_at(const unsigned char * p, size_t k) {
    return k & 1 ? p[k >> 1] >> 4 : p[k >> 1] & 0xF;
}

/* w pixels from nibble k of p to (x, y), leaving out skip (or nothing, if
 * it is -1): an image of each run that isn't left out. px holds w. */
static void nibble_row(xl_target t, const unsigned char * p, size_t k, int x, int y, int w, int skip,
                       uint32_t * px) {
    int run = 0, start = x;
    for (int i = 0; i <= w; i++, k++) {
        int n = i < w ? nibble_at(p, k) : -1;
        if (n >= 0 && n != skip) {
            if (run == 0) start = x + i;
            px[run++] = pixel(colours[n]);
        } else if (run > 0) {
            xl_put(t, start, y, run, 1, px);
            run = 0;
        }
    }
}

/* DrawBufferFast: SPRITE's pixels; sprite_transparent is left out unless
 * blank is -1. */
static void draw_buffer_fast(int x1, int y1, int x2, int y2, int blank, unsigned char * p) {
    int w, cx0, cy0, cx1, cy1;
    uint32_t * px;
    xl_target t;
    if (!p) return;
    if (x1 > x2) {
        int s = x1;
        x1 = x2;
        x2 = s;
    }
    if (y1 > y2) {
        int s = y1;
        y1 = y2;
        y2 = s;
    }
    w = x2 - x1 + 1;
    cx0 = x1 < 0 ? 0 : x1;
    cy0 = y1 < 0 ? 0 : y1;
    cx1 = x2 >= host_fb_width ? host_fb_width - 1 : x2;
    cy1 = y2 >= host_fb_height ? host_fb_height - 1 : y2;
    if (cx0 > cx1 || cy0 > cy1) return;
    ready();
    t = current();
    flush();
    px = malloc((size_t)(cx1 - cx0 + 1) * sizeof *px);
    if (px == NULL) error("Not enough memory");
    for (int y = cy0; y <= cy1; y++)
        nibble_row(t, p, (size_t)(y - y1) * (size_t)w + (size_t)(cx0 - x1), cx0, y, cx1 - cx0 + 1,
                   blank == -1 ? -1 : sprite_transparent, px);
    free(px);
    touched(t);
}

/* ReadBufferFast: where drawing goes, a nibble a pixel. */
static void read_buffer_fast(int x1, int y1, int x2, int y2, unsigned char * c) {
    uint32_t * px;
    size_t n;
    int w, h;
    if (!c) return;
    if (x1 > x2) {
        int s = x1;
        x1 = x2;
        x2 = s;
    }
    if (y1 > y2) {
        int s = y1;
        y1 = y2;
        y2 = s;
    }
    w = x2 - x1 + 1;
    h = y2 - y1 + 1;
    n = (size_t)w * (size_t)h;
    px = malloc(n * sizeof *px);
    if (px == NULL) error("Not enough memory");
    read_from(win == WIN_OPEN ? current() : (xl_target){0, false}, x1, y1, w, h, px);
    memset(c, 0, (n + 1) / 2);
    for (size_t k = 0; k < n; k++) c[k >> 1] |= (unsigned char)(RGB121(px[k]) << (k & 1 ? 4 : 0));
    free(px);
}

/* CopyFrameHook: BLIT MEMORY's and BLIT COMPRESSED's rows. */
static void copy_frame(unsigned char * s, int xstart, int xend, int ystart, int yend, int odd) {
    int w = xend - xstart + 1;
    int cx0 = xstart < 0 ? 0 : xstart;
    int cx1 = xend >= host_fb_width ? host_fb_width - 1 : xend;
    uint32_t * px;
    xl_target t;
    if (!s || w <= 0 || cx0 > cx1 || yend < ystart) return;
    ready();
    t = current();
    flush();
    px = malloc((size_t)(cx1 - cx0 + 1) * sizeof *px);
    if (px == NULL) error("Not enough memory");
    for (int y = ystart; y <= yend; y++)
        if (y >= 0 && y < host_fb_height)
            nibble_row(t, s,
                       (size_t)(odd ? 1 : 0) + (size_t)(y - ystart) * (size_t)w + (size_t)(cx0 - xstart),
                       cx0, y, cx1 - cx0 + 1, -1, px);
    free(px);
    touched(t);
}

/* BLIT FRAMEBUFFER from, to, x1, y1, x2, y2, w, h[, colour]: a copy from
 * one plane to another, through a mask when colour is to be left out. */
static bool blit_framebuffer(const unsigned char * s, unsigned char * d, int x1, int y1, int x2, int y2,
                             int w, int h, int blank) {
    xl_target from, to, mask = {0, false};
    if (x1 < 0) {
        x2 -= x1;
        w += x1;
        x1 = 0;
    }
    if (y1 < 0) {
        y2 -= y1;
        h += y1;
        y1 = 0;
    }
    if (x2 < 0) {
        x1 -= x2;
        w += x2;
        x2 = 0;
    }
    if (y2 < 0) {
        y1 -= y2;
        h += y2;
        y2 = 0;
    }
    if (x1 + w > host_fb_width) w = host_fb_width - x1;
    if (x2 + w > host_fb_width) w = host_fb_width - x2;
    if (y1 + h > host_fb_height) h = host_fb_height - y1;
    if (y2 + h > host_fb_height) h = host_fb_height - y2;
    if (w < 1 || h < 1) return true;
    ready();
    bind_display();
    from = target_of(s);
    to = target_of(d);
    flush();
    if (blank >= 0) {
        mask = xl_pixmap(host_fb_width, host_fb_height, true);
        xl_mask_unlike(from, mask, pixel(colours[blank]), host_fb_width, host_fb_height);
    }
    xl_copy(from, to, x1, y1, w, h, x2, y2, mask);
    if (mask.id != 0) xl_free(mask);
    touched(to);
    return true;
}

/* BLIT x1, y1, x2, y2, w, h (clipped already): a copy where drawing goes. */
static bool blit_hook(int x1, int y1, int x2, int y2, int w, int h) {
    xl_target t;
    ready();
    t = current();
    flush();
    xl_copy(t, t, x1, y1, w, h, x2, y2, (xl_target){0, false});
    touched(t);
    return true;
}

/* ------------------------------------------------------------------ */
/* Lines, circles, triangles: Draw.c's hooks                           */
/* ------------------------------------------------------------------ */

static bool line_hook(int x1, int y1, int x2, int y2, int w, int c) {
    xl_target t;
    /* across or down: DrawRectangle */
    if ((y1 == y2 || x1 == x2) && w > 0) return false;
    ready();
    t = current();
    flush();
    touched(t);
    if (w >= -1 && w <= 1) {
        int16_t s[4] = {c16(x1), c16(y1), c16(x2), c16(y2)};
        xl_segments(t, pixel(c), s, 1);
    } else {
        /* Draw.c's thick line: from 0 to w across it, or -w/2 to w/2 */
        MMFLOAT from = w < 0 ? w / 2.0 : 0, to = w < 0 ? -w / 2.0 : w;
        MMFLOAT dx = x2 - x1, dy = y2 - y1, len = sqrt(dx * dx + dy * dy);
        MMFLOAT px = -dy / len, py = dx / len;
        int16_t pts[8] = {
            c16(x1 + from * px),
            c16(y1 + from * py),
            c16(x2 + from * px),
            c16(y2 + from * py),
            c16(x2 + to * px),
            c16(y2 + to * py),
            c16(x1 + to * px),
            c16(y1 + to * py),
        };
        xl_fill_poly(t, pixel(c), pts, 4, true);
    }
    return true;
}

/* An ellipse centred on pixel (x, y), its radii rx and ry: filled, or its
 * outline line_width wide (0, 1 pixel) along them. */
static void ellipse(xl_target t, uint32_t p, int x, int y, MMFLOAT rx, MMFLOAT ry, int line_width,
                    bool fill) {
    if (rx < 0 || ry < 0) return;
    if (fill) /* the pixels whose centres are inside */
        xl_ellipse(t, p, c16(x - rx), c16(y - ry), c16(2 * rx + 1), c16(2 * ry + 1), 0, true);
    else
        xl_ellipse(t, p, c16(x - rx), c16(y - ry), c16(2 * rx), c16(2 * ry), line_width, false);
}

static bool circle_hook(int x, int y, int radius, int w, int c, int fill, MMFLOAT aspect) {
    xl_target t;
    MMFLOAT rx = radius * aspect, ry = radius;
    ready();
    t = current();
    flush();
    touched(t);
    if (w > 1 && fill >= 0) {
        /* Draw.c: the circle in the border colour, the inside over it */
        ellipse(t, pixel(c), x, y, rx, ry, 0, true);
        ellipse(t, pixel(fill), x, y, rx - w, ry - w, 0, true);
    } else if (w > 1) {
        /* a border w wide, inside the radius */
        MMFLOAT in = (w - 1) / 2.0;
        ellipse(t, pixel(c), x, y, rx - in, ry - in, w, false);
    } else {
        if (fill >= 0) ellipse(t, pixel(fill), x, y, rx, ry, 0, true);
        ellipse(t, pixel(c), x, y, rx, ry, 0, false);
    }
    return true;
}

static bool triangle_hook(int x0, int y0, int x1, int y1, int x2, int y2, int c, int fill) {
    xl_target t;
    int16_t s[12] = {c16(x0), c16(y0), c16(x1), c16(y1), c16(x1), c16(y1),
                     c16(x2), c16(y2), c16(x2), c16(y2), c16(x0), c16(y0)};
    ready();
    t = current();
    flush();
    touched(t);
    if (fill >= 0) {
        int16_t pts[6] = {s[0], s[1], s[4], s[5], s[8], s[9]};
        xl_fill_poly(t, pixel(fill), pts, 3, true);
    }
    xl_segments(t, pixel(c), s, 3);
    return true;
}

/* ------------------------------------------------------------------ */
/* FRAMEBUFFER and LAYER                                               */
/* ------------------------------------------------------------------ */

static void plane_new(plane * p) {
    size_t bytes = (size_t)host_fb_width * (size_t)host_fb_height / 2;
    ready();
    p->token = calloc(bytes > 0 ? bytes : 1, 1);
    if (p->token == NULL) error("Not enough memory");
    p->pm = xl_pixmap(host_fb_width, host_fb_height, false);
}

static void plane_free(plane * p) {
    if (p->pm.id != 0 && win == WIN_OPEN) {
        flush();
        xl_free(p->pm);
    }
    free(p->token);
    memset(p, 0, sizeof *p);
}

static void layer_free(void) {
    plane_free(&layer_plane);
    if (layer_mask.id != 0 && win == WIN_OPEN) xl_free(layer_mask);
    layer_mask.id = 0;
}

static void stop_merging(void) {
    mergerunning = 0;
    mergetimer = 0;
    next_merge_us = 0;
}

void host_framebuffer_reset_runtime(int colour) {
    stop_merging();
    plane_free(&frame_plane);
    layer_free();
    layer_transparent = 0;
    bind_display();
    FrameBuf = DisplayBuf;
    LayerBuf = DisplayBuf;
    WriteBuf = NULL;
    start_colour = (uint32_t)colour & 0xFFFFFFu;
    if (win == WIN_OPEN) fill_all(xl_frame(), pixel(colour));
}

void host_framebuffer_shutdown_runtime(void) {
    stop_merging();
    plane_free(&frame_plane);
    layer_free();
    layer_transparent = 0;
    bind_display();
    FrameBuf = DisplayBuf;
    LayerBuf = DisplayBuf;
    WriteBuf = NULL;
}

void host_framebuffer_clear_target(int colour) {
    if (WriteBuf == NULL || WriteBuf == DisplayBuf) {
        host_fb_draw_rectangle(0, 0, host_fb_width - 1, host_fb_height - 1, colour);
        return;
    }
    ready();
    fill_all(current(), pixel(colour));
}

void host_framebuffer_create(void) {
    bind_display();
    if (FrameBuf != NULL && FrameBuf != DisplayBuf) error("Framebuffer already exists");
    plane_free(&frame_plane); /* one InitHeap forgot */
    plane_new(&frame_plane);
    fill_all(frame_plane.pm, pixel(0));
    FrameBuf = frame_plane.token;
}

void host_framebuffer_layer(int has_colour, int colour) {
    uint32_t fill = has_colour ? (uint32_t)colour & 0xFFFFFFu : 0;
    bind_display();
    if (LayerBuf != NULL && LayerBuf != DisplayBuf) error("Framebuffer already exists");
    layer_free();
    plane_new(&layer_plane);
    layer_mask = xl_pixmap(host_fb_width, host_fb_height, true);
    layer_transparent = fill;
    fill_all(layer_plane.pm, pixel((int)fill));
    LayerBuf = layer_plane.token;
}

void host_framebuffer_write(char which) {
    bind_display();
    switch ((char)toupper((unsigned char)which)) {
    case 'N':
        if (mergerunning) error("Display in use for merged operation");
        WriteBuf = NULL;
        return;
    case 'F':
        if (FrameBuf == NULL || FrameBuf == DisplayBuf) error("Frame buffer not created");
        WriteBuf = FrameBuf;
        return;
    case 'L':
        if (LayerBuf == NULL || LayerBuf == DisplayBuf) error("Layer buffer not created");
        WriteBuf = LayerBuf;
        return;
    default:
        error("Syntax");
    }
}

void host_framebuffer_close(char which) {
    bind_display();
    if (which == 0 || which == BC_FB_TARGET_DEFAULT) which = 'A';
    which = (char)toupper((unsigned char)which);
    stop_merging();
    if (which == 'A' || which == 'F') {
        if (WriteBuf == FrameBuf) WriteBuf = NULL;
        plane_free(&frame_plane);
        FrameBuf = DisplayBuf;
    }
    if (which == 'A' || which == 'L') {
        if (WriteBuf == LayerBuf) WriteBuf = NULL;
        layer_free();
        LayerBuf = DisplayBuf;
    }
    if (which != 'A' && which != 'F' && which != 'L') error("Syntax");
}

/* The screen: F, with L over it where L is not the transparent colour. */
static void merge_now(uint32_t transparent) {
    xl_target n, none = {0, false};
    if (frame_plane.token == NULL || layer_plane.token == NULL) return;
    ready();
    flush();
    n = xl_frame();
    xl_copy(frame_plane.pm, n, 0, 0, host_fb_width, host_fb_height, 0, 0, none);
    xl_mask_unlike(layer_plane.pm, layer_mask, xl_pixel(transparent), host_fb_width,
                   host_fb_height);
    xl_copy(layer_plane.pm, n, 0, 0, host_fb_width, host_fb_height, 0, 0, layer_mask);
    dirty = true;
}

void host_framebuffer_merge(int has_colour, int colour, int mode, int has_rate, int rate_ms) {
    uint32_t transparent = has_colour ? (uint32_t)colour & 0xFFFFFFu : 0;
    if (LayerBuf == NULL || LayerBuf == DisplayBuf) error("Layer not created");
    if (FrameBuf == NULL || FrameBuf == DisplayBuf) error("Framebuffer not created");
    if (has_rate && rate_ms < 0) error("Number out of bounds");
    switch (mode) {
    case BC_FB_MERGE_MODE_NOW:
    case BC_FB_MERGE_MODE_B:
        stop_merging();
        merge_now(transparent);
        return;
    case BC_FB_MERGE_MODE_R:
        layer_transparent = transparent;
        mergerunning = 1;
        mergetimer = (uint32_t)(has_rate ? rate_ms : 0);
        if (WriteBuf == NULL || WriteBuf == DisplayBuf) WriteBuf = FrameBuf;
        merge_now(transparent);
        next_merge_us = host_now_us() + (uint64_t)mergetimer * 1000ULL;
        return;
    case BC_FB_MERGE_MODE_A:
        stop_merging();
        return;
    default:
        error("Syntax");
    }
}

void host_framebuffer_sync(void) {
    if (!mergerunning) return;
    merge_now(layer_transparent);
    next_merge_us = host_now_us() + (uint64_t)mergetimer * 1000ULL;
}

void host_framebuffer_wait(void) {
    /* copies are done when asked for: nothing waits */
}

static xl_target named(char which) {
    switch (which) {
    case 'N':
        return xl_frame();
    case 'F':
        if (FrameBuf == NULL || FrameBuf == DisplayBuf) error("Frame buffer not created");
        return frame_plane.pm;
    case 'L':
        if (LayerBuf == NULL || LayerBuf == DisplayBuf) error("Layer buffer not created");
        return layer_plane.pm;
    default:
        error("Syntax");
    }
    return xl_frame();
}

void host_framebuffer_copy(char from, char to, int background) {
    xl_target src, dst, none = {0, false};
    (void)background; /* done now, which is soon enough */
    bind_display();
    from = (char)toupper((unsigned char)from);
    to = (char)toupper((unsigned char)to);
    src = named(from);
    dst = named(to);
    if (from == to) return;
    ready();
    flush();
    xl_copy(src, dst, 0, 0, host_fb_width, host_fb_height, 0, 0, none);
    touched(dst);
}

/* Called on every service tick, at the prompt too: show what has been
 * drawn, read the window's keys, and run MERGE R. Never opens the window. */
void host_framebuffer_service(void) {
    uint64_t now;
    if (win != WIN_OPEN) return;
    if (!xl_alive()) {
        lost();
        return;
    }
    now = host_now_us();
    /* a merge per frame at most: nobody sees more */
    if (mergerunning && now >= next_merge_us && now - last_present_us >= PRESENT_US) {
        merge_now(layer_transparent);
        next_merge_us = now + (uint64_t)mergetimer * 1000ULL;
    }
    if (dirty && now - last_present_us >= PRESENT_US) present();
    if (now - last_poll_us >= POLL_US) {
        last_poll_us = now;
        poll_events();
    }
}

/* ------------------------------------------------------------------ */
/* FASTGFX's back plane                                                */
/* ------------------------------------------------------------------ */

void host_fb_fastgfx_create(void) {
    xl_target none = {0, false};
    if (fast_plane.token == NULL) plane_new(&fast_plane);
    ready();
    flush();
    /* it starts as the screen is, so what is there isn't lost */
    xl_copy(xl_frame(), fast_plane.pm, 0, 0, host_fb_width, host_fb_height, 0, 0, none);
    host_fastgfx_back = (uint32_t *)(void *)fast_plane.token;
    WriteBuf = fast_plane.token;
}

void host_fb_fastgfx_swap(int active) {
    xl_target none = {0, false};
    if (!active || fast_plane.token == NULL) return;
    ready();
    flush();
    xl_copy(fast_plane.pm, xl_frame(), 0, 0, host_fb_width, host_fb_height, 0, 0, none);
    present();
}

void host_fb_fastgfx_close(void) {
    host_fb_fastgfx_swap(fast_plane.token != NULL);
    host_fb_fastgfx_release();
}

void host_fb_fastgfx_release(void) {
    plane_free(&fast_plane);
    host_fastgfx_back = NULL;
    WriteBuf = NULL;
}

/* ------------------------------------------------------------------ */
/* The rest of host_fb.h                                               */
/* ------------------------------------------------------------------ */

void host_fb_write_screenshot(const char * path) {
    FILE * fp;
    uint32_t * row;
    if (!path || !*path) return;
    row = malloc((size_t)host_fb_width * sizeof *row);
    fp = row ? fopen(path, "wb") : NULL;
    if (fp) {
        fprintf(fp, "P6\n%d %d\n255\n", host_fb_width, host_fb_height);
        for (int y = 0; y < host_fb_height; y++) {
            read_from((xl_target){0, false}, 0, y, host_fb_width, 1, row);
            for (int x = 0; x < host_fb_width; x++) {
                unsigned char rgb[3] = {(unsigned char)(row[x] >> 16), (unsigned char)(row[x] >> 8),
                                        (unsigned char)row[x]};
                fwrite(rgb, 1, 3, fp);
            }
        }
        fclose(fp);
    }
    free(row);
}

int host_runtime_width(void) {
    return host_fb_width;
}

int host_runtime_height(void) {
    return host_fb_height;
}

/* ------------------------------------------------------------------ */
/* x11_fb.h                                                            */
/* ------------------------------------------------------------------ */

void x11_fb_configure(const char * window_title, int width, int height) {
    if (window_title) title = window_title;
    if (win == WIN_NONE && width > 0 && height > 0) {
        host_fb_width = width;
        host_fb_height = height;
    }
    DrawLineHook = line_hook;
    DrawCircleHook = circle_hook;
    DrawTriangleHook = triangle_hook;
    BlitMoveHook = blit_hook;
    DrawBuffer = draw_buffer;
    DrawBLITBuffer = draw_buffer;
    ReadBLITBuffer = host_fb_read_buffer;
    DrawBufferFast = draw_buffer_fast;
    ReadBufferFast = read_buffer_fast;
    CopyFrameHook = copy_frame;
    BlitFramebufferHook = blit_framebuffer;
}

bool x11_fb_shown(void) {
    return win == WIN_OPEN && xl_alive() && xl_shown();
}

void x11_fb_present(void) {
    if (win == WIN_OPEN && xl_alive()) present();
}

void x11_fb_hold(void) {
    if (!x11_fb_shown()) return;
    present();
    while (xl_alive() && xl_shown()) {
        xl_event e;
        while (xl_event_next(&e)) {
            if (e.type == XL_KEY && !is_modifier(e.key)) return;
            if (e.type == XL_CLOSE || e.type == XL_LOST) return;
        }
        if (host_raw_mode_is_active() && host_read_byte_nonblock() >= 0) return;
        host_sleep_us(POLL_US);
    }
}
