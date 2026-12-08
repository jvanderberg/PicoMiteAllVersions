/*
 * drivers/glass_display/glass_display.c — MMBasic's display drawn straight
 * into the HDMI display's framebuffer (see glass_display.h).
 *
 * Every target (the screen, FRAMEBUFFER F and L, FASTGFX's back plane) is
 * rows of pixels in the display's format: 4 bits a pixel, the leftmost in
 * a byte's top half, in MODE 1; a byte a pixel in MODE 2. The screen is
 * glass_canvas(), the display's SRAM (or the copy glass.h keeps while
 * another console is on view); the planes are MMBasic's memory, and the
 * same memory is the token that stands for each in FrameBuf / LayerBuf /
 * WriteBuf. Copies between them (FRAMEBUFFER COPY and MERGE, FASTGFX SWAP)
 * are plain memory copies.
 *
 * Lines, circles and triangles are rasterised by Draw.c through the pixel
 * and rectangle calls here; BLIT, scrolls and 4-bit pixel rows
 * (hal_display_accel_copy_frame) are done here directly.
 */

#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "hal/hal_display_accel.h"
#include "hal/hal_time.h"

#include "glass_display.h"
#include "glass_link.h"
#include "x11_link.h" /* XL_KEY_* and XL_MOD_*: the keys as the port takes them */

extern unsigned char * DisplayBuf;
extern const int colours[16];

/* How often to look for keys and console switches. */
#define POLL_US 10000
/* FRAMEBUFFER MERGE R: a merge a frame at most, nobody sees more. */
#define MERGE_MIN_US 16000

static bool held; /* the display is ours (gl_open done) */
static int disp_mode = 1;
static int depth = 4; /* bits a pixel */
static int disp_width = 640;
static int disp_height = 480;
static int stride = 320; /* bytes a row */
static x11_display_callbacks_t callbacks;
/* The screen's colour until the display is taken (CLS before it is). */
static uint32_t start_colour;
static uint64_t last_poll_us, next_merge_us, last_merge_us;

/* A drawing target besides the screen: its pixels, which are also the
 * token that stands for it in FrameBuf / LayerBuf / WriteBuf. */
typedef struct {
    unsigned char * px;
} plane;
static plane frame_plane, layer_plane, fast_plane;
static uint32_t layer_transparent;
/* DisplayBuf: the screen. */
static unsigned char display_token[4];

/* ------------------------------------------------------------------ */
/* Colours                                                             */
/* ------------------------------------------------------------------ */

/* The pixel value for MMBasic colour c: the PicoMite's RGB121 or RGB332. */
static uint8_t index_of(int c) {
    uint32_t rgb = (uint32_t)c & 0xFFFFFFu;
    return depth == 4 ? RGB121(rgb) : RGB332(rgb);
}

/* The colour a pixel value shows, as 0xRRGGBB. */
static uint32_t rgb_of(unsigned i) {
    if (depth == 4) return (uint32_t)colours[i & 15] & 0xFFFFFFu;
    return (uint32_t)((i >> 5) * 255 / 7) << 16 | (uint32_t)(((i >> 2) & 7) * 255 / 7) << 8 |
           (uint32_t)((i & 3) * 85);
}

static void put_palette(void) {
    uint8_t rgb[768];
    int n = depth == 4 ? 16 : 256;
    memset(rgb, 0, sizeof rgb);
    for (int i = 0; i < n; i++) {
        uint32_t v = rgb_of((unsigned)i);
        rgb[3 * i] = (uint8_t)(v >> 16);
        rgb[3 * i + 1] = (uint8_t)(v >> 8);
        rgb[3 * i + 2] = (uint8_t)v;
    }
    gl_palette(rgb);
    gl_present();
}

/* ------------------------------------------------------------------ */
/* Pixels in a target                                                  */
/* ------------------------------------------------------------------ */

static size_t plane_bytes(void) {
    size_t bytes = (size_t)stride * (size_t)disp_height;
    /* at least the 4-bit framebuffer Draw.c may take a plane token for */
    size_t nibbles = (size_t)disp_width * (size_t)disp_height / 2;
    return bytes > nibbles ? bytes : nibbles;
}

static inline void put(unsigned char * p, int x, int y, unsigned i) {
    if (depth == 8) {
        p[(size_t)y * (size_t)stride + (size_t)x] = (unsigned char)i;
    } else {
        unsigned char * b = &p[(size_t)y * (size_t)stride + (size_t)(x >> 1)];
        *b = x & 1 ? (unsigned char)((*b & 0xF0) | i) : (unsigned char)((*b & 0x0F) | i << 4);
    }
}

static inline unsigned get(const unsigned char * p, int x, int y) {
    if (depth == 8) return p[(size_t)y * (size_t)stride + (size_t)x];
    unsigned b = p[(size_t)y * (size_t)stride + (size_t)(x >> 1)];
    return x & 1 ? b & 15 : b >> 4;
}

/* Pixels x1..x2 of row y (inside the target) to i. */
static void span(unsigned char * p, int x1, int x2, int y, unsigned i) {
    unsigned char * row = p + (size_t)y * (size_t)stride;
    if (depth == 8) {
        memset(row + x1, (int)i, (size_t)(x2 - x1 + 1));
        return;
    }
    if (x1 & 1) put(p, x1++, y, i);
    if (x1 <= x2 && !(x2 & 1)) put(p, x2--, y, i);
    if (x1 <= x2) memset(row + (x1 >> 1), (int)(i * 0x11), (size_t)(x2 - x1 + 1) / 2);
}

/* x1, y1 to x2, y2 (inclusive, in any order) to i, clipped to the target. */
static void fill_clipped(unsigned char * p, int x1, int y1, int x2, int y2, unsigned i) {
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
    if (x2 >= disp_width) x2 = disp_width - 1;
    if (y2 >= disp_height) y2 = disp_height - 1;
    for (int y = y1; y <= y2; y++)
        if (x1 <= x2) span(p, x1, x2, y, i);
}

/* w x h pixels from (sx, sy) of src to (dx, dy) of dst, all inside both,
 * leaving out pixels of value skip (none if it is -1). src and dst may be
 * the same target and overlap. */
static void copy_rect(const unsigned char * src, unsigned char * dst, int sx, int sy, int w, int h,
                      int dx, int dy, int skip) {
    unsigned char row[640];
    bool up = src == dst && dy > sy; /* bottom row first */
    for (int k = 0; k < h; k++) {
        int r = up ? h - 1 - k : k;
        if (skip < 0 && (depth == 8 || ((sx | dx | w) & 1) == 0)) {
            int bpp_shift = depth == 8 ? 0 : 1;
            memmove(dst + (size_t)(dy + r) * (size_t)stride + (size_t)(dx >> bpp_shift),
                    src + (size_t)(sy + r) * (size_t)stride + (size_t)(sx >> bpp_shift),
                    (size_t)(w >> bpp_shift));
            continue;
        }
        for (int c = 0; c < w; c++) row[c] = (unsigned char)get(src, sx + c, sy + r);
        for (int c = 0; c < w; c++)
            if ((int)row[c] != skip) put(dst, dx + c, dy + r, row[c]);
    }
}

/* ------------------------------------------------------------------ */
/* The display                                                         */
/* ------------------------------------------------------------------ */

static gl_format format_for(int mode) {
    return mode == 2 ? GL_320x240x8 : GL_640x480x4;
}

static void notify_visibility(bool visible) {
    if (callbacks.on_visibility) callbacks.on_visibility(visible);
}

static unsigned char * screen(void) {
    return gl_canvas();
}

/* The display taken, the screen in start_colour. Raises an MMBasic error
 * when it can't be had (glass_link says why on stderr). */
static void ready(void) {
    if (held) return;
    if (gl_open(format_for(disp_mode)) < 0)
        error("Cannot open the HDMI display");
    held = true;
    put_palette();
    fill_clipped(screen(), 0, 0, disp_width - 1, disp_height - 1, index_of((int)start_colour));
    notify_visibility(true);
}

static void bind_display(void) {
    DisplayBuf = display_token;
    if (FrameBuf == NULL) FrameBuf = DisplayBuf;
    if (LayerBuf == NULL) LayerBuf = DisplayBuf;
}

static unsigned char * target_of(const unsigned char * buf) {
    if (buf != NULL && buf != DisplayBuf) {
        if (buf == frame_plane.px) return frame_plane.px;
        if (buf == layer_plane.px) return layer_plane.px;
        if (buf == fast_plane.px) return fast_plane.px;
    }
    return screen();
}

/* Where drawing goes: WriteBuf's target. */
static unsigned char * current(void) {
    bind_display();
    return target_of(WriteBuf);
}

bool glass_display_available(void) {
    return gl_available();
}

/* ------------------------------------------------------------------ */
/* Keys                                                                */
/* ------------------------------------------------------------------ */

/* The characters Linux's key codes type (US layout), unshifted and with
 * Shift: from key code first on. */
static const struct {
    int first;
    const char *plain, *shifted;
} typed[] = {
    {2, "1234567890-=", "!@#$%^&*()_+"},
    {16, "qwertyuiop[]", "QWERTYUIOP{}"},
    {30, "asdfghjkl;'`", "ASDFGHJKL:\"~"},
    {43, "\\zxcvbnm,./", "|ZXCVBNM<>?"},
    {55, "*", "*"},
    {57, " ", " "},
    {71, "789-456+1230.", "789-456+1230."}, /* the keypad */
    {86, "\\", "|"},                        /* the ISO keyboard's extra key, as US keymaps have it */
    {98, "/", "/"},
};

static int shift_held, ctrl_held;
static bool caps_on; /* Caps Lock: letters as with Shift */
static bool was_active = true;

/* The keysym key code gives, or 0. */
static int keysym_of(int code) {
    switch (code) {
    case 1:
        return XL_KEY_ESCAPE;
    case 14:
        return XL_KEY_BACKSPACE;
    case 15:
        return XL_KEY_TAB;
    case 28:
        return XL_KEY_RETURN;
    case 96:
        return XL_KEY_KP_ENTER;
    case 102:
        return XL_KEY_HOME;
    case 103:
        return XL_KEY_UP;
    case 104:
        return XL_KEY_PAGE_UP;
    case 105:
        return XL_KEY_LEFT;
    case 106:
        return XL_KEY_RIGHT;
    case 107:
        return XL_KEY_END;
    case 108:
        return XL_KEY_DOWN;
    case 109:
        return XL_KEY_PAGE_DOWN;
    case 110:
        return XL_KEY_INSERT;
    case 111:
        return XL_KEY_DELETE;
    case 87:
        return XL_KEY_F1 + 10;
    case 88:
        return XL_KEY_F1 + 11;
    default:
        break;
    }
    if (code >= 59 && code <= 68) return XL_KEY_F1 + code - 59;
    for (size_t r = 0; r < sizeof typed / sizeof typed[0]; r++) {
        int n = (int)strlen(typed[r].plain);
        if (code >= typed[r].first && code < typed[r].first + n) {
            int i = code - typed[r].first;
            bool shifted = shift_held != 0;
            if (caps_on && isalpha((unsigned char)typed[r].plain[i])) shifted = !shifted;
            return (unsigned char)(shifted ? typed[r].shifted : typed[r].plain)[i];
        }
    }
    return 0;
}

static bool is_modifier(int code) {
    return code == 29 || code == 97 || code == 42 || code == 54 || code == 56 || code == 100 ||
           code == 125 || code == 126 || code == 58;
}

/* The next key pressed (or repeated), as a keysym and XL_MOD_*: true, or
 * false when there is none waiting. */
static bool next_key(int * key, int * mods) {
    int type, code, value;
    if (gl_active() != was_active) { /* switched away or back: nothing is held */
        shift_held = ctrl_held = 0;
        was_active = gl_active();
    }
    while (gl_event(&type, &code, &value)) {
        if (type != 1) continue; /* EV_KEY */
        if (code == 42 || code == 54) shift_held = value != 0;
        if (code == 29 || code == 97) ctrl_held = value != 0;
        if (code == 58 && value == 1) caps_on = !caps_on;
        if (value == 0 || is_modifier(code)) continue;
        *key = keysym_of(code);
        if (*key == 0) continue;
        *mods = (shift_held ? XL_MOD_SHIFT : 0) | (ctrl_held ? XL_MOD_CTRL : 0);
        return true;
    }
    return false;
}

static void poll_keys(void) {
    int key, mods;
    while (next_key(&key, &mods))
        if (callbacks.on_key) callbacks.on_key(key, mods);
}

/* ------------------------------------------------------------------ */
/* Pixels, rectangles, text                                            */
/* ------------------------------------------------------------------ */

void glass_display_put_pixel(int x, int y, int c) {
    if (x < 0 || y < 0 || x >= disp_width || y >= disp_height) return;
    ready();
    put(current(), x, y, index_of(c));
}

void glass_display_draw_rectangle(int x1, int y1, int x2, int y2, int c) {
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
    if (x2 >= disp_width) x2 = disp_width - 1;
    if (y2 >= disp_height) y2 = disp_height - 1;
    if (x1 > x2 || y1 > y2) return;
    /* Clearing the screen (CLS) doesn't take the display. */
    if (!held && x1 == 0 && y1 == 0 && x2 == disp_width - 1 && y2 == disp_height - 1 &&
        (WriteBuf == NULL || WriteBuf == DisplayBuf)) {
        start_colour = (uint32_t)c & 0xFFFFFFu;
        return;
    }
    ready();
    fill_clipped(current(), x1, y1, x2, y2, index_of(c));
}

/* The bits of DrawBitmap's bitmap: row by row. */
static int bitmap_bit(const unsigned char * bitmap, int total_bits, int n) {
    return (bitmap[n / 8] >> ((total_bits - n - 1) % 8)) & 1;
}

void glass_display_draw_bitmap(int x1, int y1, int width, int height, int scale, int fc, int bc,
                               unsigned char * bitmap) {
    unsigned char * p;
    unsigned fi;
    int w, h, total;

    if (!bitmap || width <= 0 || height <= 0) return;
    if (scale < 1) scale = 1;
    w = width * scale;
    h = height * scale;
    if (x1 >= disp_width || y1 >= disp_height || x1 + w <= 0 || y1 + h <= 0) return;
    ready();
    p = current();
    if (bc >= 0) fill_clipped(p, x1, y1, x1 + w - 1, y1 + h - 1, index_of(bc));
    if (fc < 0) return;
    fi = index_of(fc);
    total = width * height;
    /* the set bits, a run of them in a row at a time */
    for (int row = 0; row < height; row++) {
        int col = 0;
        while (col < width) {
            int start;
            while (col < width && !bitmap_bit(bitmap, total, row * width + col)) col++;
            if (col == width) break;
            start = col;
            while (col < width && bitmap_bit(bitmap, total, row * width + col)) col++;
            fill_clipped(p, x1 + start * scale, y1 + row * scale, x1 + col * scale - 1,
                         y1 + row * scale + scale - 1, fi);
        }
    }
}

void glass_display_scroll_lcd(int lines) {
    unsigned char * p;
    int h = disp_height, a = lines < 0 ? -lines : lines;
    unsigned bg;
    if (lines == 0 || !held) return; /* nothing there yet */
    p = screen();
    bg = index_of(gui_bcolour);
    if (a >= h) {
        fill_clipped(p, 0, 0, disp_width - 1, h - 1, bg);
        return;
    }
    if (lines > 0) {
        memmove(p, p + (size_t)a * (size_t)stride, (size_t)(h - a) * (size_t)stride);
        fill_clipped(p, 0, h - a, disp_width - 1, h - 1, bg);
    } else {
        memmove(p + (size_t)a * (size_t)stride, p, (size_t)(h - a) * (size_t)stride);
        fill_clipped(p, 0, 0, disp_width - 1, a - 1, bg);
    }
}

/* The pixels of target p (NULL: the display isn't held) in x, y, w, h
 * (outside it: 0), as 0xRRGGBB. */
static void read_from(const unsigned char * p, int x, int y, int w, int h, uint32_t * out) {
    int ix = x < 0 ? 0 : x, iy = y < 0 ? 0 : y;
    int ex = x + w > disp_width ? disp_width : x + w;
    int ey = y + h > disp_height ? disp_height : y + h;
    /* not held: the screen it will start as, in the colour it will have */
    uint32_t blank = held ? 0 : rgb_of(index_of((int)start_colour));
    for (int i = 0; i < w * h; i++) out[i] = blank;
    if (p == NULL || ix >= ex || iy >= ey) return;
    for (int r = iy; r < ey; r++)
        for (int c = ix; c < ex; c++) out[(r - y) * w + (c - x)] = rgb_of(get(p, c, r));
}

/* Three bytes a pixel, B, G, R, as the device ReadBuffer functions; from
 * where drawing goes (FRAMEBUFFER WRITE). */
void glass_display_read_buffer(int x1, int y1, int x2, int y2, unsigned char * c) {
    uint32_t * px;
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
    read_from(held ? current() : NULL, x1, y1, w, h, px);
    for (int i = 0; i < w * h; i++) {
        *c++ = (unsigned char)(px[i] & 0xFF);
        *c++ = (unsigned char)((px[i] >> 8) & 0xFF);
        *c++ = (unsigned char)((px[i] >> 16) & 0xFF);
    }
    free(px);
}

uint32_t glass_display_get_pixel(int x, int y) {
    uint32_t p;
    read_from(held ? current() : NULL, x, y, 1, 1, &p);
    return p;
}

/* DrawBuffer: three bytes a pixel, B, G, R (BLIT WRITE, LOAD IMAGE and
 * the rest). */
void glass_display_draw_buffer(int x1, int y1, int x2, int y2, unsigned char * c) {
    int w, cx0, cy0, cx1, cy1;
    unsigned char * p;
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
    cx1 = x2 >= disp_width ? disp_width - 1 : x2;
    cy1 = y2 >= disp_height ? disp_height - 1 : y2;
    if (cx0 > cx1 || cy0 > cy1) return;
    ready();
    p = current();
    for (int y = cy0; y <= cy1; y++) {
        const unsigned char * s = c + ((size_t)(y - y1) * (size_t)w + (size_t)(cx0 - x1)) * 3;
        for (int x = cx0; x <= cx1; x++, s += 3) put(p, x, y, index_of(s[2] << 16 | s[1] << 8 | s[0]));
    }
}

/* SPRITE's buffers and BLIT MEMORY's rows: a nibble a pixel (a colour of
 * colours[]), the first in the low half of each byte. */
static int nibble_at(const unsigned char * p, size_t k) {
    return k & 1 ? p[k >> 1] >> 4 : p[k >> 1] & 0xF;
}

/* w pixels from nibble k of src to (x, y) of p, leaving out skip (or
 * nothing, if it is -1). */
static void nibble_row(unsigned char * p, const unsigned char * src, size_t k, int x, int y, int w,
                       int skip) {
    unsigned map[16];
    for (int n = 0; n < 16; n++) map[n] = index_of(colours[n]);
    for (int i = 0; i < w; i++, k++) {
        int n = nibble_at(src, k);
        if (n != skip) put(p, x + i, y, map[n]);
    }
}

/* DrawBufferFast: SPRITE's pixels; sprite_transparent is left out unless
 * blank is -1. */
void glass_display_draw_buffer_fast(int x1, int y1, int x2, int y2, int blank, unsigned char * src) {
    int w, cx0, cy0, cx1, cy1;
    unsigned char * p;
    if (!src) return;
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
    cx1 = x2 >= disp_width ? disp_width - 1 : x2;
    cy1 = y2 >= disp_height ? disp_height - 1 : y2;
    if (cx0 > cx1 || cy0 > cy1) return;
    ready();
    p = current();
    for (int y = cy0; y <= cy1; y++)
        nibble_row(p, src, (size_t)(y - y1) * (size_t)w + (size_t)(cx0 - x1), cx0, y, cx1 - cx0 + 1,
                   blank == -1 ? -1 : sprite_transparent);
}

/* ReadBufferFast: where drawing goes, a nibble a pixel. */
void glass_display_read_buffer_fast(int x1, int y1, int x2, int y2, unsigned char * c) {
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
    read_from(held ? current() : NULL, x1, y1, w, h, px);
    memset(c, 0, (n + 1) / 2);
    for (size_t k = 0; k < n; k++) c[k >> 1] |= (unsigned char)(RGB121(px[k]) << (k & 1 ? 4 : 0));
    free(px);
}

/* ------------------------------------------------------------------ */
/* hal/hal_display_accel.h, through the port                           */
/* ------------------------------------------------------------------ */

bool glass_display_accel_takes_frame_rows(void) {
    return true;
}

bool glass_display_accel_copy_frame(unsigned char * s, int xstart, int xend, int ystart, int yend,
                                    int odd) {
    int w = xend - xstart + 1;
    int cx0 = xstart < 0 ? 0 : xstart;
    int cx1 = xend >= disp_width ? disp_width - 1 : xend;
    unsigned char * p;
    if (!s || w <= 0 || cx0 > cx1 || yend < ystart) return true;
    ready();
    p = current();
    for (int y = ystart; y <= yend; y++)
        if (y >= 0 && y < disp_height)
            nibble_row(p, s, (size_t)(odd ? 1 : 0) + (size_t)(y - ystart) * (size_t)w + (size_t)(cx0 - xstart),
                       cx0, y, cx1 - cx0 + 1, -1);
    return true;
}

static int validate_plane(char which) {
    switch (which) {
    case 'N':
        return 0;
    case 'F':
        if (FrameBuf == NULL || FrameBuf == DisplayBuf || frame_plane.px == NULL)
            return HAL_DISPLAY_ACCEL_ERR_NO_FRAME;
        return 0;
    case 'L':
        if (LayerBuf == NULL || LayerBuf == DisplayBuf || layer_plane.px == NULL)
            return HAL_DISPLAY_ACCEL_ERR_NO_LAYER;
        return 0;
    default:
        return -3;
    }
}

static unsigned char * target_for_plane(char which) {
    switch (which) {
    case 'F':
        return frame_plane.px;
    case 'L':
        return layer_plane.px;
    default:
        return screen();
    }
}

/* BLIT FRAMEBUFFER src, dst, x1, y1, x2, y2, w, h[, blank]. */
int glass_display_accel_blit_framebuffer(char src, char dst, int x1, int y1, int x2, int y2, int w,
                                         int h, int blank) {
    int rc;

    src = (char)toupper((unsigned char)src);
    dst = (char)toupper((unsigned char)dst);
    rc = validate_plane(src);
    if (rc < 0) return rc;
    rc = validate_plane(dst);
    if (rc < 0) return rc;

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
    if (x1 + w > disp_width) w = disp_width - x1;
    if (x2 + w > disp_width) w = disp_width - x2;
    if (y1 + h > disp_height) h = disp_height - y1;
    if (y2 + h > disp_height) h = disp_height - y2;
    if (w < 1 || h < 1) return 1;
    ready();
    bind_display();
    copy_rect(target_for_plane(src), target_for_plane(dst), x1, y1, w, h, x2, y2,
              blank >= 0 ? (int)index_of(colours[blank & 15]) : -1);
    return 1;
}

/* BLIT x1, y1, x2, y2, w, h (clipped already): a copy where drawing goes. */
bool glass_display_accel_blit_move(int x1, int y1, int x2, int y2, int w, int h) {
    unsigned char * p;
    ready();
    p = current();
    copy_rect(p, p, x1, y1, w, h, x2, y2, -1);
    return true;
}

bool glass_display_accel_scroll_h(int pixels, int hres, int vres) {
    int a = pixels < 0 ? -pixels : pixels;
    if (a >= hres) return true;
    return glass_display_accel_blit_move(pixels < 0 ? a : 0, 0, pixels < 0 ? 0 : a, 0, hres - a, vres);
}

bool glass_display_accel_scroll_v(int lines, int hres, int vres) {
    int a = lines < 0 ? -lines : lines;
    if (a >= vres) return true;
    return glass_display_accel_blit_move(0, lines > 0 ? a : 0, 0, lines > 0 ? 0 : a, hres, vres - a);
}

/* Lines, circles and triangles: Draw.c, a pixel or a rectangle at a time. */
bool glass_display_accel_line(int x1, int y1, int x2, int y2, int w, int c) {
    (void)x1, (void)y1, (void)x2, (void)y2, (void)w, (void)c;
    return false;
}

bool glass_display_accel_circle(int x, int y, int radius, int w, int c, int fill, double aspect) {
    (void)x, (void)y, (void)radius, (void)w, (void)c, (void)fill, (void)aspect;
    return false;
}

bool glass_display_accel_triangle(int x0, int y0, int x1, int y1, int x2, int y2, int c, int fill) {
    (void)x0, (void)y0, (void)x1, (void)y1, (void)x2, (void)y2, (void)c, (void)fill;
    return false;
}

/* ------------------------------------------------------------------ */
/* FRAMEBUFFER and LAYER                                               */
/* ------------------------------------------------------------------ */

static void plane_new(plane * p) {
    ready();
    p->px = calloc(plane_bytes(), 1);
    if (p->px == NULL) error("Not enough memory");
}

static void plane_free(plane * p) {
    free(p->px);
    p->px = NULL;
}

static void stop_merging(void) {
    mergerunning = 0;
    mergetimer = 0;
    next_merge_us = 0;
}

void glass_display_plane_reset(int colour) {
    stop_merging();
    plane_free(&frame_plane);
    plane_free(&layer_plane);
    layer_transparent = 0;
    bind_display();
    FrameBuf = DisplayBuf;
    LayerBuf = DisplayBuf;
    WriteBuf = NULL;
    start_colour = (uint32_t)colour & 0xFFFFFFu;
    if (held) fill_clipped(screen(), 0, 0, disp_width - 1, disp_height - 1, index_of(colour));
}

void glass_display_plane_shutdown(void) {
    stop_merging();
    plane_free(&frame_plane);
    plane_free(&layer_plane);
    layer_transparent = 0;
    bind_display();
    FrameBuf = DisplayBuf;
    LayerBuf = DisplayBuf;
    WriteBuf = NULL;
}

void glass_display_plane_clear_target(int colour) {
    if (WriteBuf == NULL || WriteBuf == DisplayBuf) {
        glass_display_draw_rectangle(0, 0, disp_width - 1, disp_height - 1, colour);
        return;
    }
    ready();
    fill_clipped(current(), 0, 0, disp_width - 1, disp_height - 1, index_of(colour));
}

void glass_display_plane_create(void) {
    bind_display();
    if (FrameBuf != NULL && FrameBuf != DisplayBuf) error("Framebuffer already exists");
    plane_free(&frame_plane); /* one InitHeap forgot */
    plane_new(&frame_plane);
    fill_clipped(frame_plane.px, 0, 0, disp_width - 1, disp_height - 1, index_of(0));
    FrameBuf = frame_plane.px;
}

void glass_display_plane_layer(int has_colour, int colour) {
    uint32_t fill = has_colour ? (uint32_t)colour & 0xFFFFFFu : 0;
    bind_display();
    if (LayerBuf != NULL && LayerBuf != DisplayBuf) error("Framebuffer already exists");
    plane_free(&layer_plane);
    plane_new(&layer_plane);
    layer_transparent = fill;
    fill_clipped(layer_plane.px, 0, 0, disp_width - 1, disp_height - 1, index_of((int)fill));
    LayerBuf = layer_plane.px;
}

void glass_display_plane_write(char which) {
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

void glass_display_plane_close(char which) {
    bind_display();
    which = (char)toupper((unsigned char)which);
    stop_merging();
    if (which == 'A' || which == 'F') {
        if (WriteBuf == FrameBuf) WriteBuf = NULL;
        plane_free(&frame_plane);
        FrameBuf = DisplayBuf;
    }
    if (which == 'A' || which == 'L') {
        if (WriteBuf == LayerBuf) WriteBuf = NULL;
        plane_free(&layer_plane);
        LayerBuf = DisplayBuf;
    }
    if (which != 'A' && which != 'F' && which != 'L') error("Syntax");
}

/* The screen: F, with L over it where L is not the transparent colour. */
static void merge_now(uint32_t transparent) {
    const unsigned char *f = frame_plane.px, *l = layer_plane.px;
    unsigned char * s;
    size_t n = (size_t)stride * (size_t)disp_height;
    unsigned t;
    if (f == NULL || l == NULL) return;
    ready();
    s = screen();
    t = index_of((int)transparent);
    if (depth == 8) {
        for (size_t i = 0; i < n; i++) s[i] = l[i] != t ? l[i] : f[i];
    } else {
        for (size_t i = 0; i < n; i++) {
            unsigned lb = l[i], fb = f[i];
            unsigned hi = (lb >> 4) != t ? lb & 0xF0 : fb & 0xF0;
            unsigned lo = (lb & 15) != t ? lb & 0x0F : fb & 0x0F;
            s[i] = (unsigned char)(hi | lo);
        }
    }
    last_merge_us = hal_time_us_64();
}

void glass_display_plane_merge(int has_colour, int colour, x11_display_merge_mode_t mode,
                               int has_rate, int rate_ms) {
    uint32_t transparent = has_colour ? (uint32_t)colour & 0xFFFFFFu : 0;
    if (LayerBuf == NULL || LayerBuf == DisplayBuf) error("Layer not created");
    if (FrameBuf == NULL || FrameBuf == DisplayBuf) error("Framebuffer not created");
    if (has_rate && rate_ms < 0) error("Number out of bounds");
    switch (mode) {
    case X11_DISPLAY_MERGE_NOW:
        stop_merging();
        merge_now(transparent);
        return;
    case X11_DISPLAY_MERGE_REPEAT:
        layer_transparent = transparent;
        mergerunning = 1;
        mergetimer = (uint32_t)(has_rate ? rate_ms : 0);
        if (WriteBuf == NULL || WriteBuf == DisplayBuf) WriteBuf = FrameBuf;
        merge_now(transparent);
        next_merge_us = hal_time_us_64() + (uint64_t)mergetimer * 1000ULL;
        return;
    case X11_DISPLAY_MERGE_ABORT:
        stop_merging();
        return;
    default:
        error("Syntax");
    }
}

void glass_display_plane_sync(void) {
    if (!mergerunning) return;
    merge_now(layer_transparent);
    next_merge_us = hal_time_us_64() + (uint64_t)mergetimer * 1000ULL;
}

void glass_display_plane_wait(void) {
    /* copies are done when asked for: nothing waits */
}

static unsigned char * named(char which) {
    switch (which) {
    case 'N':
        return screen();
    case 'F':
        if (FrameBuf == NULL || FrameBuf == DisplayBuf) error("Frame buffer not created");
        return frame_plane.px;
    case 'L':
        if (LayerBuf == NULL || LayerBuf == DisplayBuf) error("Layer buffer not created");
        return layer_plane.px;
    default:
        error("Syntax");
    }
    return screen();
}

void glass_display_plane_copy(char from, char to) {
    unsigned char *src, *dst;
    bind_display();
    from = (char)toupper((unsigned char)from);
    to = (char)toupper((unsigned char)to);
    if (from == 'N' || to == 'N') ready();
    src = named(from);
    dst = named(to);
    if (from == to) return;
    memcpy(dst, src, (size_t)stride * (size_t)disp_height);
}

/* Called on every service tick, at the prompt too: the console's switches,
 * the keys, and MERGE R. Never takes the display. */
void glass_display_service(void) {
    uint64_t now;
    if (!held) return;
    now = hal_time_us_64();
    if (mergerunning && now >= next_merge_us && now - last_merge_us >= MERGE_MIN_US) {
        merge_now(layer_transparent);
        next_merge_us = now + (uint64_t)mergetimer * 1000ULL;
    }
    if (now - last_poll_us >= POLL_US) {
        last_poll_us = now;
        gl_present();
        poll_keys();
    }
}

/* ------------------------------------------------------------------ */
/* FASTGFX's back plane                                                */
/* ------------------------------------------------------------------ */

unsigned char * glass_display_fastgfx_create(void) {
    if (fast_plane.px == NULL) plane_new(&fast_plane);
    ready();
    /* it starts as the screen is, so what is there isn't lost */
    memcpy(fast_plane.px, screen(), (size_t)stride * (size_t)disp_height);
    WriteBuf = fast_plane.px;
    return fast_plane.px;
}

void glass_display_fastgfx_swap(int active) {
    if (!active || fast_plane.px == NULL) return;
    ready();
    memcpy(screen(), fast_plane.px, (size_t)stride * (size_t)disp_height);
    gl_present();
}

void glass_display_fastgfx_close(void) {
    glass_display_fastgfx_swap(fast_plane.px != NULL);
    glass_display_fastgfx_release();
}

void glass_display_fastgfx_release(void) {
    plane_free(&fast_plane);
    WriteBuf = NULL;
}

/* ------------------------------------------------------------------ */
/* Screenshots, geometry, configuration                                */
/* ------------------------------------------------------------------ */

void glass_display_write_screenshot(const char * path) {
    FILE * fp;
    uint32_t * row;
    if (!path || !*path) return;
    row = malloc((size_t)disp_width * sizeof *row);
    fp = row ? fopen(path, "wb") : NULL;
    if (fp) {
        fprintf(fp, "P6\n%d %d\n255\n", disp_width, disp_height);
        for (int y = 0; y < disp_height; y++) {
            read_from(held ? screen() : NULL, 0, y, disp_width, 1, row);
            for (int x = 0; x < disp_width; x++) {
                unsigned char rgb[3] = {(unsigned char)(row[x] >> 16), (unsigned char)(row[x] >> 8),
                                        (unsigned char)row[x]};
                fwrite(rgb, 1, 3, fp);
            }
        }
        fclose(fp);
    }
    free(row);
}

int glass_display_width(void) {
    return disp_width;
}

int glass_display_height(void) {
    return disp_height;
}

void glass_display_set_mode(int mode) {
    int w = mode == 2 ? 320 : 640, h = mode == 2 ? 240 : 480, d = mode == 2 ? 8 : 4;
    if (held && mode != disp_mode && gl_reformat(format_for(mode)) < 0)
        error("The HDMI display can't show MODE %", mode);
    stop_merging();
    plane_free(&frame_plane);
    plane_free(&layer_plane);
    plane_free(&fast_plane);
    layer_transparent = 0;
    bind_display();
    FrameBuf = DisplayBuf;
    LayerBuf = DisplayBuf;
    WriteBuf = NULL;
    disp_mode = mode == 2 ? 2 : 1;
    disp_width = w;
    disp_height = h;
    depth = d;
    stride = w * d / 8;
    CurrentX = 0;
    CurrentY = 0;
    start_colour = (uint32_t)Option.DefaultBC & 0xFFFFFFu;
    if (held) {
        put_palette();
        fill_clipped(screen(), 0, 0, disp_width - 1, disp_height - 1, index_of(Option.DefaultBC));
    }
    if (callbacks.on_resize) callbacks.on_resize(disp_width, disp_height);
}

void glass_display_configure(const x11_display_callbacks_t * cbs) {
    if (cbs)
        callbacks = *cbs;
    else
        memset(&callbacks, 0, sizeof callbacks);
}

bool glass_display_shown(void) {
    return held;
}

void glass_display_present(void) {
    if (held) gl_present();
}

void glass_display_hold(bool (*should_stop)(void)) {
    int key, mods;
    if (!held) return;
    for (;;) {
        gl_present(); /* the console's switches */
        if (next_key(&key, &mods)) return;
        if (should_stop && should_stop()) return;
        hal_time_sleep_us(POLL_US);
    }
}

void glass_display_emergency_release(void) {
    gl_restore(); /* whatever gl_open finished taking */
}
