/*
 * drivers/x11_display/x11_link.c — the X server end of the X11 display
 * (x11_link.h), on third_party/x11/x11.h.
 *
 * x11.h connects (to $DISPLAY, or on the board's HDMI console to that
 * console's crystalx, which it starts), opens the window and reads events.
 * Its frame is a back buffer on a TrueColor screen and the window itself
 * on a paletted one. The drawing requests here are this file's own, on
 * its own graphics contexts, so they can go to any pixmap or bitmap:
 *
 *   gc      the screen's depth: the frame and pixmaps
 *   gc_bit  1-bit: bitmaps (glyphs, a layer's mask)
 *   gc_clip a copy through a mask
 */

#include "x11.h"

#include "x11_link.h"

/* GC values, in the order of their mask bits */
#define GCV_FUNCTION 0x1
#define GCV_FOREGROUND 0x4
#define GCV_BACKGROUND 0x8
#define GCV_LINE_WIDTH 0x10
#define GCV_FILL_STYLE 0x100
#define GCV_STIPPLE 0x800
#define GCV_TS_X 0x1000
#define GCV_TS_Y 0x2000
#define GCV_EXPOSURES 0x10000
#define GCV_CLIP_X 0x20000
#define GCV_CLIP_Y 0x40000
#define GCV_CLIP_MASK 0x80000

#define GX_COPY 3
#define GX_OR 7

#define FILL_SOLID 0
#define FILL_STIPPLED 2

/* What a GC is set to now, so that a request changes only what differs. */
typedef struct {
    uint32_t id;
    uint32_t fg;
    uint32_t line_width;
    uint32_t fill;
} gc_state;

static gc_state gc, gc_bit;
static uint32_t gc_clip;
static bool shown;

/* The largest request x11.h's buffer holds, in 4-byte words. */
#define MAX_WORDS ((unsigned int)(sizeof xi_out / 4))

static void change_gc(uint32_t id, uint32_t mask, const uint32_t * v, int n) {
    xi_req(56, 0, 3 + (unsigned int)n); /* ChangeGC */
    xi_put32(id);
    xi_put32(mask);
    for (int i = 0; i < n; i++) xi_put32(v[i]);
}

static uint32_t create_gc(uint32_t drawable) {
    uint32_t id = xi_new_id();
    xi_req(55, 0, 4 + 1); /* CreateGC */
    xi_put32(id);
    xi_put32(drawable);
    xi_put32(GCV_EXPOSURES);
    xi_put32(0);
    return id;
}

/* The GC for t, with foreground pixel, filling solid. */
static gc_state * use(xl_target t, uint32_t pixel) {
    gc_state * g = t.bitmap ? &gc_bit : &gc;
    if (g->fill != FILL_SOLID) {
        uint32_t v = FILL_SOLID;
        change_gc(g->id, GCV_FILL_STYLE, &v, 1);
        g->fill = FILL_SOLID;
    }
    if (g->fg != pixel) {
        change_gc(g->id, GCV_FOREGROUND, &pixel, 1);
        g->fg = pixel;
    }
    return g;
}

static void line_width(gc_state * g, uint32_t w) {
    if (g->line_width != w) {
        change_gc(g->id, GCV_LINE_WIDTH, &w, 1);
        g->line_width = w;
    }
}

/* ------------------------------------------------------------------ */

int xl_open(const char * title, int w, int h) {
    if (x_open(NULL) < 0) return -1;
    x_background(x_rgb(0, 0, 0));
    x_window(title, w, h);
    /* A fixed size: MMBasic's screen doesn't change under a program. */
    xi_req(18, 0, 6 + 18); /* ChangeProperty WM_NORMAL_HINTS */
    xi_put32(xi_win);
    xi_put32(40); /* WM_NORMAL_HINTS */
    xi_put32(41); /* WM_SIZE_HINTS */
    xi_put32(32);
    xi_put32(18);
    xi_put32(16 | 32); /* PMinSize, PMaxSize */
    for (int i = 1; i < 18; i++) {
        uint32_t v = 0;
        if (i == 5 || i == 7) v = (uint32_t)x_width; /* min_width, max_width */
        if (i == 6 || i == 8) v = (uint32_t)x_height;
        xi_put32(v);
    }

    gc.id = create_gc(xi_win);
    gc.fg = 0;
    gc.line_width = 0;
    gc.fill = FILL_SOLID;
    gc_clip = create_gc(xi_win);
    shown = true;
    /* A new back buffer holds whatever was in the server's memory. */
    int16_t all[4] = {0, 0, (int16_t)x_width, (int16_t)x_height};
    xl_fill_rects(xl_frame(), x_rgb(0, 0, 0), all, 1);
    xl_present();
    return xi_dead ? -1 : 0;
}

bool xl_alive(void) {
    return xi_fd >= 0 && !xi_dead;
}

int xl_width(void) {
    return x_width;
}

int xl_height(void) {
    return x_height;
}

void xl_show(bool show) {
    if (show == shown || !xl_alive()) return;
    xi_req(show ? 8 : 10, 0, 2); /* MapWindow, UnmapWindow */
    xi_put32(xi_win);
    shown = show;
    x_flush();
}

bool xl_shown(void) {
    return shown;
}

xl_target xl_frame(void) {
    xl_target t = {xi_back, false};
    return t;
}

/* ------------------------------------------------------------------ */
/* Colours                                                             */
/* ------------------------------------------------------------------ */

uint32_t xl_pixel(uint32_t rgb) {
    /* Finding the nearest of a palette's colours takes a search: keep the
     * last few. */
    static uint32_t key[64], val[64];
    static bool have[64];
    unsigned int slot;

    rgb &= 0xFFFFFF;
    slot = (rgb ^ (rgb >> 9) ^ (rgb >> 17)) & 63;
    if (have[slot] && key[slot] == rgb) return val[slot];
    key[slot] = rgb;
    val[slot] = x_rgb((int)(rgb >> 16), (int)(rgb >> 8 & 255), (int)(rgb & 255));
    have[slot] = true;
    return val[slot];
}

static uint32_t channel(uint32_t pixel, uint32_t mask) {
    uint32_t v;
    int bits = 0;
    if (mask == 0) return 0;
    while (!(mask & 1)) {
        mask >>= 1;
        pixel >>= 1;
    }
    v = pixel & mask;
    while (mask & 1) {
        mask >>= 1;
        bits++;
    }
    return bits >= 8 ? v >> (bits - 8) : v << (8 - bits);
}

uint32_t xl_rgb(uint32_t pixel) {
    if (xi_ncolors != 0) return pixel < xi_ncolors ? xi_pal[pixel] : 0;
    return channel(pixel, xi_rmask) << 16 | channel(pixel, xi_gmask) << 8 | channel(pixel, xi_bmask);
}

/* ------------------------------------------------------------------ */
/* Pixmaps                                                             */
/* ------------------------------------------------------------------ */

xl_target xl_pixmap(int w, int h, bool bitmap) {
    xl_target t = {xi_new_id(), bitmap};
    xi_req(53, bitmap ? 1 : (int)xi_depth, 4); /* CreatePixmap */
    xi_put32(t.id);
    xi_put32(xi_win);
    xi_put16((unsigned int)(w > 0 ? w : 1));
    xi_put16((unsigned int)(h > 0 ? h : 1));
    if (bitmap && gc_bit.id == 0) {
        gc_bit.id = create_gc(t.id);
        gc_bit.fg = 0;
        gc_bit.line_width = 0;
        gc_bit.fill = FILL_SOLID;
    }
    return t;
}

void xl_free(xl_target t) {
    if (t.id == 0 || t.id == xi_win || t.id == xi_back) return;
    xi_req(54, 0, 2); /* FreePixmap */
    xi_put32(t.id);
}

/* ------------------------------------------------------------------ */
/* Drawing                                                             */
/* ------------------------------------------------------------------ */

/* Items of words 4-byte words each, in requests of opcode that hold as
 * many as x11.h's buffer does. */
static void batch(int opcode, int data, xl_target t, gc_state * g, const int16_t * v, int n,
                  int words) {
    int most = (int)((MAX_WORDS - 4) / (unsigned int)words);
    while (n > 0) {
        int k = n < most ? n : most;
        xi_req(opcode, data, 3 + (unsigned int)(k * words));
        xi_put32(t.id);
        xi_put32(g->id);
        for (int i = 0; i < k * words * 2; i++) xi_put16((uint16_t)v[i]);
        v += k * words * 2;
        n -= k;
    }
}

void xl_fill_rects(xl_target t, uint32_t pixel, const int16_t * r, int n) {
    if (n > 0) batch(70, 0, t, use(t, pixel), r, n, 2); /* PolyFillRectangle */
}

void xl_points(xl_target t, uint32_t pixel, const int16_t * p, int n) {
    if (n > 0) batch(64, 0, t, use(t, pixel), p, n, 1); /* PolyPoint, from the origin */
}

void xl_segments(xl_target t, uint32_t pixel, const int16_t * s, int n) {
    gc_state * g;
    if (n <= 0) return;
    g = use(t, pixel);
    line_width(g, 0);
    batch(66, 0, t, g, s, n, 2); /* PolySegment */
}

void xl_fill_poly(xl_target t, uint32_t pixel, const int16_t * pts, int n, bool convex) {
    gc_state * g;
    if (n < 3 || (unsigned int)n > MAX_WORDS - 8) return;
    g = use(t, pixel);
    xi_req(69, 0, 4 + (unsigned int)n); /* FillPoly */
    xi_put32(t.id);
    xi_put32(g->id);
    xi_put8(convex ? 2 : 0); /* Convex, or Complex */
    xi_put8(0);              /* from the origin */
    xi_put16(0);
    for (int i = 0; i < 2 * n; i++) xi_put16((uint16_t)pts[i]);
}

void xl_ellipse(xl_target t, uint32_t pixel, int x, int y, int w, int h, int width, bool fill) {
    gc_state * g;
    if (w < 0 || h < 0) return;
    g = use(t, pixel);
    if (!fill) line_width(g, (uint32_t)(width > 0 ? width : 0));
    xi_req(fill ? 71 : 68, 0, 3 + 3); /* PolyFillArc, PolyArc */
    xi_put32(t.id);
    xi_put32(g->id);
    xi_put16((uint16_t)x);
    xi_put16((uint16_t)y);
    xi_put16((uint16_t)w);
    xi_put16((uint16_t)h);
    xi_put16(0);
    xi_put16(360 * 64);
}

void xl_stipple(xl_target t, uint32_t pixel, xl_target bitmap, int x, int y, int w, int h) {
    gc_state * g = t.bitmap ? &gc_bit : &gc;
    if (w <= 0 || h <= 0) return;
    if (g->fg != pixel) {
        change_gc(g->id, GCV_FOREGROUND, &pixel, 1);
        g->fg = pixel;
    }
    {
        uint32_t v[4] = {FILL_STIPPLED, bitmap.id, (uint32_t)x, (uint32_t)y};
        change_gc(g->id, GCV_FILL_STYLE | GCV_STIPPLE | GCV_TS_X | GCV_TS_Y, v, 4);
        g->fill = FILL_STIPPLED;
    }
    xi_req(70, 0, 3 + 2); /* PolyFillRectangle */
    xi_put32(t.id);
    xi_put32(g->id);
    xi_put16((uint16_t)x);
    xi_put16((uint16_t)y);
    xi_put16((uint16_t)w);
    xi_put16((uint16_t)h);
}

void xl_copy(xl_target src, xl_target dst, int sx, int sy, int w, int h, int dx, int dy,
             xl_target mask) {
    uint32_t g = gc.id;
    if (w <= 0 || h <= 0) return;
    if (mask.id != 0) {
        uint32_t v[3] = {(uint32_t)(dx - sx), (uint32_t)(dy - sy), mask.id};
        change_gc(gc_clip, GCV_CLIP_X | GCV_CLIP_Y | GCV_CLIP_MASK, v, 3);
        g = gc_clip;
    }
    xi_req(62, 0, 7); /* CopyArea */
    xi_put32(src.id);
    xi_put32(dst.id);
    xi_put32(g);
    xi_put16((uint16_t)sx);
    xi_put16((uint16_t)sy);
    xi_put16((uint16_t)dx);
    xi_put16((uint16_t)dy);
    xi_put16((uint16_t)w);
    xi_put16((uint16_t)h);
}

void xl_mask_unlike(xl_target src, xl_target mask, uint32_t pixel, int w, int h) {
    int16_t all[4] = {0, 0, (int16_t)w, (int16_t)h};
    uint32_t v[3] = {0, 0, 0};

    if (w <= 0 || h <= 0) return;
    xl_fill_rects(mask, 0, all, 1);
    /* One plane of src at a time, ORed in: 1 where its bit differs from
     * pixel's. A pixel unlike pixel differs in some plane. */
    for (unsigned int i = 0; i < xi_depth && i < 32; i++) {
        uint32_t bit = pixel >> i & 1;
        v[0] = GX_OR;
        v[1] = bit ? 0 : 1; /* where src's bit is set */
        v[2] = bit ? 1 : 0; /* where it is clear */
        change_gc(gc_bit.id, GCV_FUNCTION | GCV_FOREGROUND | GCV_BACKGROUND, v, 3);
        xi_req(63, 0, 8); /* CopyPlane */
        xi_put32(src.id);
        xi_put32(mask.id);
        xi_put32(gc_bit.id);
        xi_put32(0); /* from 0, 0 */
        xi_put32(0); /* to 0, 0 */
        xi_put16((uint16_t)w);
        xi_put16((uint16_t)h);
        xi_put32(1u << i);
    }
    v[0] = GX_COPY;
    change_gc(gc_bit.id, GCV_FUNCTION, v, 1);
    gc_bit.fg = v[1];
}

int xl_read(xl_target t, int x, int y, int w, int h, uint32_t * rgb) {
    int bpp = xi_ncolors != 0 ? 8 : 32;
    int row_bytes = (w * bpp + 31) / 32 * 4;
    int rows_max;
    int msb = xi_image_msb;

    if (w <= 0 || h <= 0) return 0;
    if (!xl_alive()) return -1;
    rows_max = 65536 / row_bytes;
    if (rows_max < 1) rows_max = 1;
    while (h > 0) {
        int rows = h < rows_max ? h : rows_max;
        unsigned char b[32], *data = NULL;

        xi_req(73, 2, 5); /* GetImage, ZPixmap */
        xi_put32(t.id);
        xi_put16((uint16_t)x);
        xi_put16((uint16_t)y);
        xi_put16((uint16_t)w);
        xi_put16((uint16_t)rows);
        xi_put32(0xFFFFFFFFu);
        if (xi_roundtrip(b, &data) < 0 || data == NULL ||
            xi_get32(b + 4) * 4 < (uint32_t)(row_bytes * rows)) {
            free(data);
            return -1;
        }
        for (int r = 0; r < rows; r++) {
            const unsigned char * p = data + (size_t)r * (size_t)row_bytes;
            for (int i = 0; i < w; i++) {
                uint32_t v;
                if (bpp == 8) {
                    v = p[i];
                } else {
                    const unsigned char * q = p + 4 * i;
                    v = msb ? (uint32_t)q[0] << 24 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 8 | q[3]
                            : (uint32_t)q[3] << 24 | (uint32_t)q[2] << 16 | (uint32_t)q[1] << 8 | q[0];
                }
                *rgb++ = xl_rgb(v);
            }
        }
        free(data);
        y += rows;
        h -= rows;
    }
    return 0;
}

void xl_put(xl_target t, int x, int y, int w, int h, const uint32_t * pixels) {
    /* As x11.h's x_image, but to any target: a row is a byte a pixel on a
     * palette screen, four on TrueColor, padded to four bytes. */
    unsigned int one = 1;
    bool swap = (*(unsigned char *)&one == 1) == (xi_image_msb != 0);
    unsigned int row_bytes = xi_ncolors != 0 ? ((unsigned int)w + 3) & ~3u : (unsigned int)w * 4;
    int rows_max;

    if (w <= 0 || h <= 0 || t.bitmap || !xl_alive()) return;
    rows_max = (int)((xi_max_req * 4 - 24) / row_bytes);
    if (rows_max < 1) return; /* wider than one request holds */
    while (h > 0 && !xi_dead) {
        int rows = h < rows_max ? h : rows_max;

        xi_req(72, 2, 6 + row_bytes / 4 * (unsigned int)rows); /* PutImage, ZPixmap */
        xi_put32(t.id);
        xi_put32(gc.id);
        xi_put16((uint16_t)w);
        xi_put16((uint16_t)rows);
        xi_put16((uint16_t)x);
        xi_put16((uint16_t)y);
        xi_put8(0); /* left pad */
        xi_put8(xi_depth);
        xi_put16(0);
        x_flush(); /* the rows go after it, some straight to the socket */
        for (int r = 0; r < rows; r++) {
            const uint32_t * row = pixels + (size_t)r * (size_t)w;
            if (xi_ncolors != 0) {
                for (unsigned int i = 0; i < row_bytes; i++) {
                    if (xi_out_len + 1 > sizeof xi_out) x_flush();
                    xi_put8(i < (unsigned int)w ? row[i] : 0);
                }
            } else if (!swap) {
                xi_write(row, (size_t)w * 4);
            } else {
                for (int i = 0; i < w; i++) {
                    if (xi_out_len + 4 > sizeof xi_out) x_flush();
                    xi_put8(row[i] >> 24);
                    xi_put8(row[i] >> 16 & 255);
                    xi_put8(row[i] >> 8 & 255);
                    xi_put8(row[i] & 255);
                }
            }
        }
        pixels += (size_t)rows * (size_t)w;
        y += rows;
        h -= rows;
    }
}

void xl_present(void) {
    if (!xl_alive()) return;
    if (xi_back != xi_win) xi_copy_back();
    x_flush();
}

/* Whether the connection is a Unix socket (the server is on this machine). */
static bool xl_local(void) {
    static int fd = -1;
    static bool local;
    if (xi_fd != fd) {
        struct sockaddr_storage ss;
        socklen_t n = sizeof ss;
        fd = xi_fd;
        local = getsockname(fd, (struct sockaddr *)&ss, &n) == 0 && ss.ss_family == AF_UNIX;
    }
    return local;
}

void xl_frame_fence(void) {
    if (!xl_alive() || !xl_local()) return;
    x_fence();
}

/* ------------------------------------------------------------------ */
/* Events                                                              */
/* ------------------------------------------------------------------ */

bool xl_event_next(xl_event * out) {
    struct x_event e;
    while (x_event(&e)) {
        out->key = e.key;
        out->mods = e.mods;
        switch (e.type) {
        case XE_KEY_DOWN:
            out->type = XL_KEY;
            return true;
        case XE_CLOSE:
            out->type = xi_dead ? XL_LOST : XL_CLOSE;
            return true;
        default:
            break; /* the mouse, key releases, a resize, a paste */
        }
    }
    return false;
}
