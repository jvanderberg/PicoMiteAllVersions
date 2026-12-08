/*
 * drivers/x11_display/x11_display.c — MMBasic's display in an X window.
 *
 * Keeps the picture in the X server: the screen is the window, FRAMEBUFFER
 * F and L and FASTGFX's back plane are pixmaps, and MMBasic's drawing
 * commands become X requests (x11_link.c makes them):
 *
 *   rectangles, and runs of pixels   PolyFillRectangle, gathered up
 *   lines, circles, triangles        PolySegment, FillPoly, PolyArc (via
 *                                    hal/hal_display_accel.h)
 *   text                             each glyph a bitmap, cached in the
 *                                    server, drawn as a stipple
 *   scrolling, FRAMEBUFFER COPY,     CopyArea
 *   FASTGFX SWAP
 *   FRAMEBUFFER MERGE                CopyArea through a mask of where the
 *                                    layer isn't its transparent colour
 *
 * Port-specific concerns (keysym translation, console mirroring, host_fb.h
 * glue) are kept out of the driver and handled by the port via callbacks.
 */

#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "hal/hal_display_accel.h"
#include "hal/hal_time.h"

#include "x11_display.h"
#include "x11_link.h"

extern unsigned char * DisplayBuf;
extern const int colours[16];

/* How long the screen may lag the drawing, and how often to look for
 * events: a frame at 50 a second. */
#define PRESENT_US 20000
#define POLL_US 10000

static const char * title = "MMBasic";
static int win_width = 640;
static int win_height = 480;
static int req_scale = 1;
static int pix_scale = 1;
static int disp_width = 640;
static int disp_height = 480;
static x11_display_callbacks_t callbacks;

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

/* A drawing target besides the screen: its pixmap, and the memory token
 * that stands for it in FrameBuf / LayerBuf / WriteBuf. */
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

/* Write-through tile cache for single-pixel readback (PIXEL(x, y)):
 * turns per-pixel read/modify loops (such as XOR/save-under overlays)
 * from hundreds of synchronous X11 GetImage round-trips into a handful
 * of tile fetches, with zero bytes allocated until a read occurs. */
#define RCACHE_TILE_W 64
#define RCACHE_TILE_H 64
#define RCACHE_SLOTS 8

typedef struct {
    bool valid;
    uint32_t target_id;
    int x, y, w, h; /* logical coordinates */
    uint32_t used;
    uint32_t * px; /* RCACHE_TILE_W * RCACHE_TILE_H, allocated lazily */
} rcache_slot;

static rcache_slot rcache[RCACHE_SLOTS];
static int rcache_active;
static uint32_t rcache_tick;

static void rcache_invalidate_all(bool free_mem) {
    for (int i = 0; i < RCACHE_SLOTS; i++) {
        rcache[i].valid = false;
        if (free_mem) {
            free(rcache[i].px);
            rcache[i].px = NULL;
        }
    }
    rcache_active = 0;
}

static void rcache_invalidate_target(xl_target t) {
    if (rcache_active == 0 || t.bitmap || t.id == 0) return;
    for (int i = 0; i < RCACHE_SLOTS; i++) {
        if (rcache[i].valid && rcache[i].target_id == t.id) {
            rcache[i].valid = false;
            rcache_active--;
        }
    }
}

static void rcache_write_rect(xl_target t, uint32_t p, int px, int py, int pw, int ph) {
    if (rcache_active == 0 || t.bitmap || t.id == 0 || pw <= 0 || ph <= 0) return;
    int px0 = px < 0 ? 0 : px;
    int py0 = py < 0 ? 0 : py;
    int px1 = px + pw > win_width ? win_width : px + pw;
    int py1 = py + ph > win_height ? win_height : py + ph;
    if (px0 >= px1 || py0 >= py1) return;
    int lx0 = px0 / pix_scale;
    int ly0 = py0 / pix_scale;
    int lx1 = (px1 - 1) / pix_scale;
    int ly1 = (py1 - 1) / pix_scale;
    uint32_t rgb = 0;
    bool have_rgb = false;
    for (int i = 0; i < RCACHE_SLOTS; i++) {
        rcache_slot * s = &rcache[i];
        if (!s->valid || s->target_id != t.id) continue;
        int x0 = lx0 > s->x ? lx0 : s->x;
        int y0 = ly0 > s->y ? ly0 : s->y;
        int x1 = lx1 < s->x + s->w - 1 ? lx1 : s->x + s->w - 1;
        int y1 = ly1 < s->y + s->h - 1 ? ly1 : s->y + s->h - 1;
        if (x0 > x1 || y0 > y1) continue;
        if (!have_rgb) {
            rgb = xl_rgb(p);
            have_rgb = true;
        }
        for (int r = y0; r <= y1; r++) {
            uint32_t * dst = &s->px[(size_t)(r - s->y) * (size_t)s->w + (size_t)(x0 - s->x)];
            for (int c = x0; c <= x1; c++) *dst++ = rgb;
        }
    }
}

static void notify_visibility(bool visible) {
    if (callbacks.on_visibility) callbacks.on_visibility(visible);
}

static void lost(void) {
    win = WIN_LOST;
    nrects = 0;
    rcache_invalidate_all(true);
    notify_visibility(false);
}

static void recompute_logical_size(void) {
    int s = req_scale;
    /* Do not shrink below 320x240 when the physical window is already
     * 320x240 (e.g. GLASS=320x240 with a program that also calls MODE 2). */
    while (s > 1 && (win_width / s < 320 || win_height / s < 240)) s--;
    pix_scale = s;
    int nw = win_width / pix_scale;
    int nh = win_height / pix_scale;
    if (nw < 1) nw = 1;
    if (nh < 1) nh = 1;
    disp_width = nw;
    disp_height = nh;
}

static bool open_window(void) {
    if (xl_open(title, win_width, win_height) != 0) return false;
    win = WIN_OPEN;
    if (xl_width() != win_width || xl_height() != win_height) {
        int old_w = disp_width, old_h = disp_height;
        win_width = xl_width();
        win_height = xl_height();
        recompute_logical_size();
        rcache_invalidate_all(false);
        if ((disp_width != old_w || disp_height != old_h) && callbacks.on_resize)
            callbacks.on_resize(disp_width, disp_height);
    }
    if (start_colour != 0) {
        int16_t all[4] = {0, 0, (int16_t)win_width, (int16_t)win_height};
        xl_fill_rects(xl_frame(), xl_pixel(start_colour), all, 1);
    }
    notify_visibility(true);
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
        error("Cannot open X display");
    if (show && !xl_shown()) {
        xl_show(true);
        notify_visibility(true);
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
    last_present_us = hal_time_us_64();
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
static int16_t c16(double v) {
    if (v < -16000) return -16000;
    if (v > 16000) return 16000;
    return (int16_t)floor(v + 0.5);
}

static void queue_rect(xl_target t, uint32_t p, int x, int y, int w, int h) {
    int16_t * r;
    rcache_write_rect(t, p, x, y, w, h);
    if (nrects > 0 && (t.id != rect_target.id || p != rect_pixel)) flush();
    if (nrects > 0) {
        /* the next pixel of a row: make the last rectangle longer */
        r = &rects[(nrects - 1) * 4];
        if (h == r[3] && r[1] == y && r[0] + r[2] == x && r[2] + w < 16000) {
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
    rcache_invalidate_target(t);
    queue_rect(t, p, 0, 0, win_width, win_height);
    touched(t);
}

/* ------------------------------------------------------------------ */
/* Events from the window                                              */
/* ------------------------------------------------------------------ */

static bool is_modifier(int k) {
    return k >= 0xffe1 && k <= 0xffee; /* Shift_L to Hyper_R */
}

static void poll_events(void) {
    xl_event e;
    while (win == WIN_OPEN && xl_event_next(&e)) {
        switch (e.type) {
        case XL_KEY:
            if (callbacks.on_key) callbacks.on_key(e.key, e.mods);
            break;
        case XL_CLOSE:
            xl_show(false);
            notify_visibility(false);
            if (callbacks.on_close) callbacks.on_close();
            break;
        case XL_LOST:
            lost();
            break;
        default:
            break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Pixels, rectangles, text                                            */
/* ------------------------------------------------------------------ */

void x11_display_put_pixel(int x, int y, int c) {
    xl_target t;
    if (x < 0 || y < 0 || x >= disp_width || y >= disp_height) return;
    ready();
    t = current();
    queue_rect(t, pixel(c), x * pix_scale, y * pix_scale, pix_scale, pix_scale);
    touched(t);
}

void x11_display_draw_rectangle(int x1, int y1, int x2, int y2, int c) {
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
    if (x2 >= disp_width) x2 = disp_width - 1;
    if (y2 >= disp_height) y2 = disp_height - 1;
    if (x1 > x2 || y1 > y2) return;
    /* Clearing the screen (CLS) neither opens the window nor shows it. */
    if (x1 == 0 && y1 == 0 && x2 == disp_width - 1 && y2 == disp_height - 1 &&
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
    queue_rect(t, pixel(c), x1 * pix_scale, y1 * pix_scale, (x2 - x1 + 1) * pix_scale,
               (y2 - y1 + 1) * pix_scale);
    touched(t);
}

/* The bits of DrawBitmap's bitmap: row by row. */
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
    queue_rect(g->pm, 0, 0, 0, width * scale, height * scale);
    bitmap_runs(g->pm, 1, 0, 0, width, height, scale, bitmap);
    flush();
    return g;
}

void x11_display_draw_bitmap(int x1, int y1, int width, int height, int scale, int fc, int bc,
                             unsigned char * bitmap) {
    xl_target t;
    glyph * g;
    int w, h, eff_scale, dx, dy, dw, dh;

    if (!bitmap || width <= 0 || height <= 0) return;
    if (scale < 1) scale = 1;
    w = width * scale;
    h = height * scale;
    if (x1 >= disp_width || y1 >= disp_height || x1 + w <= 0 || y1 + h <= 0) return;
    ready();
    t = current();
    touched(t);
    eff_scale = scale * pix_scale;
    dx = x1 * pix_scale;
    dy = y1 * pix_scale;
    dw = w * pix_scale;
    dh = h * pix_scale;
    if (bc >= 0) queue_rect(t, pixel(bc), dx, dy, dw, dh);
    if (fc < 0) return;
    g = glyph_for(bitmap, width, height, eff_scale);
    if (g == NULL) {
        bitmap_runs(t, pixel(fc), dx, dy, width, height, eff_scale, bitmap);
        return;
    }
    flush();
    rcache_invalidate_target(t);
    xl_stipple(t, pixel(fc), g->pm, dx, dy, dw, dh);
}

void x11_display_scroll_lcd(int lines) {
    xl_target n;
    int h = disp_height, a = lines < 0 ? -lines : lines;
    if (lines == 0 || win == WIN_NONE) return; /* nothing there yet */
    ready();
    flush();
    n = xl_frame();
    if (a >= h) {
        fill_all(n, pixel(gui_bcolour));
        return;
    }
    rcache_invalidate_target(n);
    int sl = lines * pix_scale;
    int sa = a * pix_scale;
    if (lines > 0) {
        xl_copy(n, n, 0, sl, win_width, win_height - sl, 0, 0, (xl_target){0, false});
        queue_rect(n, pixel(gui_bcolour), 0, win_height - sl, win_width, sl);
    } else {
        xl_copy(n, n, 0, 0, win_width, win_height - sa, 0, sa, (xl_target){0, false});
        queue_rect(n, pixel(gui_bcolour), 0, 0, win_width, sa);
    }
    dirty = true;
}

/* Fetch a single logical pixel through the tile cache. Returns true on
 * success (either hit or freshly populated tile); false only if memory
 * allocation or xl_read fails so read_from can fall back. */
static bool rcache_get_pixel(xl_target t, int x, int y, uint32_t * out) {
    int tx = (x / RCACHE_TILE_W) * RCACHE_TILE_W;
    int ty = (y / RCACHE_TILE_H) * RCACHE_TILE_H;
    int best = 0;

    for (int i = 0; i < RCACHE_SLOTS; i++) {
        rcache_slot * s = &rcache[i];
        if (s->valid && s->target_id == t.id && s->x == tx && s->y == ty) {
            s->used = ++rcache_tick;
            *out = s->px[(size_t)(y - ty) * (size_t)s->w + (size_t)(x - tx)];
            return true;
        }
    }

    for (int i = 0; i < RCACHE_SLOTS; i++) {
        if (!rcache[i].valid) {
            best = i;
            break;
        }
        if (rcache[i].used < rcache[best].used) best = i;
    }

    rcache_slot * s = &rcache[best];
    if (s->px == NULL) {
        s->px = malloc((size_t)RCACHE_TILE_W * (size_t)RCACHE_TILE_H * sizeof *s->px);
        if (s->px == NULL) return false;
    }
    if (s->valid) {
        s->valid = false;
        rcache_active--;
    }

    int tw = disp_width - tx;
    int th = disp_height - ty;
    if (tw > RCACHE_TILE_W) tw = RCACHE_TILE_W;
    if (th > RCACHE_TILE_H) th = RCACHE_TILE_H;
    if (tw <= 0 || th <= 0) return false;

    flush();
    if (pix_scale == 1) {
        if (xl_read(t, tx, ty, tw, th, s->px) != 0) return false;
    } else {
        int rw = tw * pix_scale;
        int rh = th * pix_scale;
        uint32_t * part = malloc((size_t)rw * (size_t)rh * sizeof *part);
        if (part == NULL) return false;
        if (xl_read(t, tx * pix_scale, ty * pix_scale, rw, rh, part) != 0) {
            free(part);
            return false;
        }
        for (int r = 0; r < th; r++) {
            const uint32_t * src = &part[(size_t)r * (size_t)pix_scale * (size_t)rw];
            uint32_t * dst = &s->px[(size_t)r * (size_t)tw];
            for (int c = 0; c < tw; c++) dst[c] = src[(size_t)c * (size_t)pix_scale];
        }
        free(part);
    }

    s->valid = true;
    s->target_id = t.id;
    s->x = tx;
    s->y = ty;
    s->w = tw;
    s->h = th;
    s->used = ++rcache_tick;
    rcache_active++;
    *out = s->px[(size_t)(y - ty) * (size_t)tw + (size_t)(x - tx)];
    return true;
}

/* The pixels of t (the screen when its id is 0) in x, y, w, h (outside it:
 * 0), as 0xRRGGBB. */
static void read_from(xl_target t, int x, int y, int w, int h, uint32_t * out) {
    int ix = x < 0 ? 0 : x, iy = y < 0 ? 0 : y;
    int ex = x + w > disp_width ? disp_width : x + w;
    int ey = y + h > disp_height ? disp_height : y + h;
    int iw, ih;
    uint32_t * part;

    for (int i = 0; i < w * h; i++) out[i] = win == WIN_NONE ? start_colour : 0;
    if (win != WIN_OPEN || ix >= ex || iy >= ey) return;
    if (t.id == 0) t = xl_frame();
    iw = ex - ix;
    ih = ey - iy;
    if (iw == 1 && ih == 1) {
        if (rcache_get_pixel(t, ix, iy, &out[(iy - y) * w + (ix - x)])) return;
    }
    flush();
    if (pix_scale == 1) {
        part = malloc((size_t)iw * (size_t)ih * sizeof *part);
        if (part == NULL) return;
        if (xl_read(t, ix, iy, iw, ih, part) == 0) {
            for (int r = iy; r < ey; r++)
                memcpy(&out[(r - y) * w + (ix - x)], &part[(size_t)(r - iy) * (size_t)iw],
                       (size_t)iw * sizeof *out);
        }
        free(part);
        return;
    }
    if (iw == 1 && ih == 1) {
        uint32_t one;
        if (xl_read(t, ix * pix_scale, iy * pix_scale, 1, 1, &one) == 0)
            out[(iy - y) * w + (ix - x)] = one;
        return;
    }
    int rw = iw * pix_scale;
    int rh = ih * pix_scale;
    part = malloc((size_t)rw * (size_t)rh * sizeof *part);
    if (part == NULL) return;
    if (xl_read(t, ix * pix_scale, iy * pix_scale, rw, rh, part) == 0) {
        for (int r = 0; r < ih; r++) {
            const uint32_t * src = &part[(size_t)r * (size_t)pix_scale * (size_t)rw];
            uint32_t * dst = &out[(iy + r - y) * w + (ix - x)];
            for (int c = 0; c < iw; c++) dst[c] = src[(size_t)c * (size_t)pix_scale];
        }
    }
    free(part);
}

/* Three bytes a pixel, B, G, R, as the device ReadBuffer functions; from
 * where drawing goes (FRAMEBUFFER WRITE). */
void x11_display_read_buffer(int x1, int y1, int x2, int y2, unsigned char * c) {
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

uint32_t x11_display_get_pixel(int x, int y) {
    uint32_t p;
    read_from(win == WIN_OPEN ? current() : (xl_target){0, false}, x, y, 1, 1, &p);
    return p;
}

/* DrawBuffer: three bytes a pixel, B, G, R (BLIT WRITE, LOAD IMAGE and
 * the rest), as an image. */
void x11_display_draw_buffer(int x1, int y1, int x2, int y2, unsigned char * c) {
    int w, cx0, cy0, cx1, cy1, cw, ch, pw, ph;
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
    cx1 = x2 >= disp_width ? disp_width - 1 : x2;
    cy1 = y2 >= disp_height ? disp_height - 1 : y2;
    if (cx0 > cx1 || cy0 > cy1) return;
    cw = cx1 - cx0 + 1;
    ch = cy1 - cy0 + 1;
    ready();
    t = current();
    if (cw == 1 && ch == 1) { /* a line put back a pixel at a time */
        const unsigned char * s = c + ((size_t)(cy0 - y1) * (size_t)w + (size_t)(cx0 - x1)) * 3;
        queue_rect(t, pixel(s[2] << 16 | s[1] << 8 | s[0]), cx0 * pix_scale, cy0 * pix_scale,
                   pix_scale, pix_scale);
        touched(t);
        return;
    }
    pw = cw * pix_scale;
    ph = ch * pix_scale;
    px = malloc((size_t)pw * (size_t)ph * sizeof *px);
    if (px == NULL) error("Not enough memory");
    for (int r = 0; r < ch; r++) {
        const unsigned char * s = c + ((size_t)(cy0 - y1 + r) * (size_t)w + (size_t)(cx0 - x1)) * 3;
        uint32_t * dst = &px[(size_t)r * (size_t)pix_scale * (size_t)pw];
        for (int i = 0; i < cw; i++, s += 3) {
            uint32_t col = pixel(s[2] << 16 | s[1] << 8 | s[0]);
            for (int sx = 0; sx < pix_scale; sx++) dst[(size_t)i * (size_t)pix_scale + (size_t)sx] = col;
        }
        for (int sy = 1; sy < pix_scale; sy++)
            memcpy(dst + (size_t)sy * (size_t)pw, dst, (size_t)pw * sizeof *px);
    }
    flush();
    rcache_invalidate_target(t);
    xl_put(t, cx0 * pix_scale, cy0 * pix_scale, pw, ph, px);
    free(px);
    touched(t);
}

/* SPRITE's buffers and BLIT MEMORY's rows: a nibble a pixel (a colour of
 * colours[]), the first in the low half of each byte. */
static int nibble_at(const unsigned char * p, size_t k) {
    return k & 1 ? p[k >> 1] >> 4 : p[k >> 1] & 0xF;
}

/* w pixels from nibble k of p to (x, y), leaving out skip (or nothing, if
 * it is -1): an image of each run that isn't left out. px holds
 * w * pix_scale * pix_scale pixels. */
static void nibble_row(xl_target t, const unsigned char * p, size_t k, int x, int y, int w, int skip,
                       uint32_t * px) {
    int run = 0, start = x;
    rcache_invalidate_target(t);
    for (int i = 0; i <= w; i++, k++) {
        int n = i < w ? nibble_at(p, k) : -1;
        if (n >= 0 && n != skip) {
            if (run == 0) start = x + i;
            uint32_t col = pixel(colours[n]);
            for (int sx = 0; sx < pix_scale; sx++) px[(size_t)run * (size_t)pix_scale + (size_t)sx] = col;
            run++;
        } else if (run > 0) {
            int pw = run * pix_scale;
            for (int sy = 1; sy < pix_scale; sy++)
                memcpy(&px[(size_t)sy * (size_t)pw], px, (size_t)pw * sizeof *px);
            xl_put(t, start * pix_scale, y * pix_scale, pw, pix_scale, px);
            run = 0;
        }
    }
}

/* DrawBufferFast: SPRITE's pixels; sprite_transparent is left out unless
 * blank is -1. */
void x11_display_draw_buffer_fast(int x1, int y1, int x2, int y2, int blank, unsigned char * p) {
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
    cx1 = x2 >= disp_width ? disp_width - 1 : x2;
    cy1 = y2 >= disp_height ? disp_height - 1 : y2;
    if (cx0 > cx1 || cy0 > cy1) return;
    ready();
    t = current();
    flush();
    px = malloc((size_t)(cx1 - cx0 + 1) * (size_t)pix_scale * (size_t)pix_scale * sizeof *px);
    if (px == NULL) error("Not enough memory");
    for (int y = cy0; y <= cy1; y++)
        nibble_row(t, p, (size_t)(y - y1) * (size_t)w + (size_t)(cx0 - x1), cx0, y, cx1 - cx0 + 1,
                   blank == -1 ? -1 : sprite_transparent, px);
    free(px);
    touched(t);
}

/* ReadBufferFast: where drawing goes, a nibble a pixel. */
void x11_display_read_buffer_fast(int x1, int y1, int x2, int y2, unsigned char * c) {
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

/* ------------------------------------------------------------------ */
/* hal/hal_display_accel.h, through the port                           */
/* ------------------------------------------------------------------ */

bool x11_display_accel_takes_frame_rows(void) {
    return true;
}

bool x11_display_accel_copy_frame(unsigned char * s, int xstart, int xend, int ystart, int yend, int odd) {
    int w = xend - xstart + 1;
    int cx0 = xstart < 0 ? 0 : xstart;
    int cx1 = xend >= disp_width ? disp_width - 1 : xend;
    uint32_t * px;
    xl_target t;
    if (!s || w <= 0 || cx0 > cx1 || yend < ystart) return true;
    ready();
    t = current();
    flush();
    px = malloc((size_t)(cx1 - cx0 + 1) * (size_t)pix_scale * (size_t)pix_scale * sizeof *px);
    if (px == NULL) error("Not enough memory");
    for (int y = ystart; y <= yend; y++)
        if (y >= 0 && y < disp_height)
            nibble_row(t, s,
                       (size_t)(odd ? 1 : 0) + (size_t)(y - ystart) * (size_t)w + (size_t)(cx0 - xstart),
                       cx0, y, cx1 - cx0 + 1, -1, px);
    free(px);
    touched(t);
    return true;
}

static int validate_plane(char which) {
    switch (which) {
    case 'N':
        return 0;
    case 'F':
        if (FrameBuf == NULL || FrameBuf == DisplayBuf || frame_plane.token == NULL)
            return HAL_DISPLAY_ACCEL_ERR_NO_FRAME;
        return 0;
    case 'L':
        if (LayerBuf == NULL || LayerBuf == DisplayBuf || layer_plane.token == NULL)
            return HAL_DISPLAY_ACCEL_ERR_NO_LAYER;
        return 0;
    default:
        return -3;
    }
}

static xl_target target_for_plane(char which) {
    switch (which) {
    case 'F':
        return frame_plane.pm;
    case 'L':
        return layer_plane.pm;
    default:
        return xl_frame();
    }
}

/* BLIT FRAMEBUFFER src, dst, x1, y1, x2, y2, w, h[, blank]. */
int x11_display_accel_blit_framebuffer(char src, char dst, int x1, int y1, int x2, int y2,
                                       int w, int h, int blank) {
    xl_target from, to, mask = {0, false};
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
    from = target_for_plane(src);
    to = target_for_plane(dst);
    flush();
    if (blank >= 0) {
        mask = xl_pixmap(win_width, win_height, true);
        xl_mask_unlike(from, mask, pixel(colours[blank]), win_width, win_height);
    }
    rcache_invalidate_target(to);
    xl_copy(from, to, x1 * pix_scale, y1 * pix_scale, w * pix_scale, h * pix_scale, x2 * pix_scale,
            y2 * pix_scale, mask);
    if (mask.id != 0) xl_free(mask);
    touched(to);
    return 1;
}

/* BLIT x1, y1, x2, y2, w, h (clipped already): a copy where drawing goes. */
bool x11_display_accel_blit_move(int x1, int y1, int x2, int y2, int w, int h) {
    xl_target t;
    ready();
    t = current();
    flush();
    rcache_invalidate_target(t);
    xl_copy(t, t, x1 * pix_scale, y1 * pix_scale, w * pix_scale, h * pix_scale, x2 * pix_scale,
            y2 * pix_scale, (xl_target){0, false});
    touched(t);
    return true;
}

bool x11_display_accel_scroll_h(int pixels, int hres, int vres) {
    int a = pixels < 0 ? -pixels : pixels;
    if (a >= hres) return true;
    return x11_display_accel_blit_move(pixels < 0 ? a : 0, 0, pixels < 0 ? 0 : a, 0, hres - a, vres);
}

bool x11_display_accel_scroll_v(int lines, int hres, int vres) {
    int a = lines < 0 ? -lines : lines;
    if (a >= vres) return true;
    return x11_display_accel_blit_move(0, lines > 0 ? a : 0, 0, lines > 0 ? 0 : a, hres, vres - a);
}

bool x11_display_accel_line(int x1, int y1, int x2, int y2, int w, int c) {
    xl_target t;
    if (w == 0) return true;
    /* across or down with positive width: DrawRectangle */
    if ((y1 == y2 || x1 == x2) && w > 0) return false;
    if (x1 == x2 && y1 == y2) {
        x11_display_put_pixel(x1, y1, c);
        return true;
    }
    /* In pixel-doubled modes, let Draw.c rasterise in logical coordinates so
     * every pixel becomes an exact pix_scale x pix_scale block. */
    if (pix_scale != 1) return false;
    ready();
    t = current();
    flush();
    rcache_invalidate_target(t);
    touched(t);
    if (w >= -1 && w <= 1) {
        int16_t s[4] = {c16(x1), c16(y1), c16(x2), c16(y2)};
        xl_segments(t, pixel(c), s, 1);
    } else {
        /* Draw.c's thick line: from 0 to w across it, or -w/2 to w/2 */
        double from = w < 0 ? w / 2.0 : 0.0, to = w < 0 ? -w / 2.0 : (double)w;
        double dx = x2 - x1, dy = y2 - y1, len = sqrt(dx * dx + dy * dy);
        double px = -dy / len, py = dx / len;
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
static void ellipse(xl_target t, uint32_t p, int x, int y, double rx, double ry, int line_width,
                    bool fill) {
    if (rx < 0 || ry < 0) return;
    if (fill) /* the pixels whose centres are inside */
        xl_ellipse(t, p, c16(x - rx), c16(y - ry), c16(2 * rx + 1), c16(2 * ry + 1), 0, true);
    else
        xl_ellipse(t, p, c16(x - rx), c16(y - ry), c16(2 * rx), c16(2 * ry), line_width, false);
}

bool x11_display_accel_circle(int x, int y, int radius, int w, int c, int fill, double aspect) {
    xl_target t;
    double rx = radius * aspect, ry = radius;
    if (pix_scale != 1) return false;
    ready();
    t = current();
    flush();
    rcache_invalidate_target(t);
    touched(t);
    if (w > 1 && fill >= 0) {
        /* Draw.c: the circle in the border colour, the inside over it */
        ellipse(t, pixel(c), x, y, rx, ry, 0, true);
        ellipse(t, pixel(fill), x, y, rx - w, ry - w, 0, true);
    } else if (w > 1) {
        /* a border w wide, inside the radius */
        double in = (w - 1) / 2.0;
        ellipse(t, pixel(c), x, y, rx - in, ry - in, w, false);
    } else {
        if (fill >= 0) ellipse(t, pixel(fill), x, y, rx, ry, 0, true);
        ellipse(t, pixel(c), x, y, rx, ry, 0, false);
    }
    return true;
}

bool x11_display_accel_triangle(int x0, int y0, int x1, int y1, int x2, int y2, int c, int fill) {
    xl_target t;
    if (pix_scale != 1) return false;
    int16_t s[12] = {c16(x0), c16(y0), c16(x1), c16(y1), c16(x1), c16(y1),
                     c16(x2), c16(y2), c16(x2), c16(y2), c16(x0), c16(y0)};
    ready();
    t = current();
    flush();
    rcache_invalidate_target(t);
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
    size_t bytes = (size_t)disp_width * (size_t)disp_height / 2;
    ready();
    p->token = calloc(bytes > 0 ? bytes : 1, 1);
    if (p->token == NULL) error("Not enough memory");
    p->pm = xl_pixmap(win_width, win_height, false);
}

static void plane_free(plane * p) {
    if (p->pm.id != 0 && win == WIN_OPEN) {
        flush();
        rcache_invalidate_target(p->pm);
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

void x11_display_plane_reset(int colour) {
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

void x11_display_plane_shutdown(void) {
    stop_merging();
    plane_free(&frame_plane);
    layer_free();
    rcache_invalidate_all(true);
    layer_transparent = 0;
    bind_display();
    FrameBuf = DisplayBuf;
    LayerBuf = DisplayBuf;
    WriteBuf = NULL;
}

void x11_display_plane_clear_target(int colour) {
    if (WriteBuf == NULL || WriteBuf == DisplayBuf) {
        x11_display_draw_rectangle(0, 0, disp_width - 1, disp_height - 1, colour);
        return;
    }
    ready();
    fill_all(current(), pixel(colour));
}

void x11_display_plane_create(void) {
    bind_display();
    if (FrameBuf != NULL && FrameBuf != DisplayBuf) error("Framebuffer already exists");
    plane_free(&frame_plane); /* one InitHeap forgot */
    plane_new(&frame_plane);
    fill_all(frame_plane.pm, pixel(0));
    FrameBuf = frame_plane.token;
}

void x11_display_plane_layer(int has_colour, int colour) {
    uint32_t fill = has_colour ? (uint32_t)colour & 0xFFFFFFu : 0;
    bind_display();
    if (LayerBuf != NULL && LayerBuf != DisplayBuf) error("Framebuffer already exists");
    layer_free();
    plane_new(&layer_plane);
    layer_mask = xl_pixmap(win_width, win_height, true);
    layer_transparent = fill;
    fill_all(layer_plane.pm, pixel((int)fill));
    LayerBuf = layer_plane.token;
}

void x11_display_plane_write(char which) {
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

void x11_display_plane_close(char which) {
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
    rcache_invalidate_target(n);
    xl_copy(frame_plane.pm, n, 0, 0, win_width, win_height, 0, 0, none);
    xl_mask_unlike(layer_plane.pm, layer_mask, xl_pixel(transparent), win_width, win_height);
    xl_copy(layer_plane.pm, n, 0, 0, win_width, win_height, 0, 0, layer_mask);
    dirty = true;
}

void x11_display_plane_merge(int has_colour, int colour, x11_display_merge_mode_t mode,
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

void x11_display_plane_sync(void) {
    if (!mergerunning) return;
    merge_now(layer_transparent);
    next_merge_us = hal_time_us_64() + (uint64_t)mergetimer * 1000ULL;
}

void x11_display_plane_wait(void) {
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

void x11_display_plane_copy(char from, char to) {
    xl_target src, dst, none = {0, false};
    bind_display();
    from = (char)toupper((unsigned char)from);
    to = (char)toupper((unsigned char)to);
    src = named(from);
    dst = named(to);
    if (from == to) return;
    ready();
    flush();
    rcache_invalidate_target(dst);
    xl_copy(src, dst, 0, 0, win_width, win_height, 0, 0, none);
    touched(dst);
}

/* Called on every service tick, at the prompt too: show what has been
 * drawn, read the window's events, and run MERGE R. Never opens the window. */
void x11_display_service(void) {
    uint64_t now;
    if (win != WIN_OPEN) return;
    if (!xl_alive()) {
        lost();
        return;
    }
    now = hal_time_us_64();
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

unsigned char * x11_display_fastgfx_create(void) {
    xl_target none = {0, false};
    if (fast_plane.token == NULL) plane_new(&fast_plane);
    ready();
    flush();
    rcache_invalidate_target(fast_plane.pm);
    /* it starts as the screen is, so what is there isn't lost */
    xl_copy(xl_frame(), fast_plane.pm, 0, 0, win_width, win_height, 0, 0, none);
    WriteBuf = fast_plane.token;
    return fast_plane.token;
}

void x11_display_fastgfx_swap(int active) {
    xl_target none = {0, false};
    if (!active || fast_plane.token == NULL) return;
    ready();
    flush();
    rcache_invalidate_target(xl_frame());
    xl_copy(fast_plane.pm, xl_frame(), 0, 0, win_width, win_height, 0, 0, none);
    present();
    xl_frame_fence();
}

void x11_display_fastgfx_close(void) {
    x11_display_fastgfx_swap(fast_plane.token != NULL);
    x11_display_fastgfx_release();
}

void x11_display_fastgfx_release(void) {
    plane_free(&fast_plane);
    WriteBuf = NULL;
}

/* ------------------------------------------------------------------ */
/* Screenshots, geometry, configuration                                */
/* ------------------------------------------------------------------ */

void x11_display_write_screenshot(const char * path) {
    FILE * fp;
    uint32_t * row;
    if (!path || !*path) return;
    row = malloc((size_t)disp_width * sizeof *row);
    fp = row ? fopen(path, "wb") : NULL;
    if (fp) {
        fprintf(fp, "P6\n%d %d\n255\n", disp_width, disp_height);
        for (int y = 0; y < disp_height; y++) {
            read_from((xl_target){0, false}, 0, y, disp_width, 1, row);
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

int x11_display_width(void) {
    return disp_width;
}

int x11_display_height(void) {
    return disp_height;
}

int x11_display_scale(void) {
    return pix_scale;
}

void x11_display_set_scale(int scale) {
    if (scale < 1) scale = 1;
    stop_merging();
    plane_free(&frame_plane);
    layer_free();
    plane_free(&fast_plane);
    rcache_invalidate_all(true);
    layer_transparent = 0;
    bind_display();
    FrameBuf = DisplayBuf;
    LayerBuf = DisplayBuf;
    WriteBuf = NULL;
    req_scale = scale;
    recompute_logical_size();
    CurrentX = 0;
    CurrentY = 0;
    start_colour = (uint32_t)Option.DefaultBC & 0xFFFFFFu;
    if (win == WIN_OPEN) fill_all(xl_frame(), pixel(Option.DefaultBC));
    if (callbacks.on_resize) callbacks.on_resize(disp_width, disp_height);
}

void x11_display_configure(const char * window_title, int width, int height,
                           const x11_display_callbacks_t * cbs) {
    if (window_title) title = window_title;
    if (win == WIN_NONE && width > 0 && height > 0) {
        win_width = width;
        win_height = height;
        recompute_logical_size();
    }
    if (cbs)
        callbacks = *cbs;
    else
        memset(&callbacks, 0, sizeof callbacks);
}

bool x11_display_shown(void) {
    return win == WIN_OPEN && xl_alive() && xl_shown();
}

void x11_display_present(void) {
    if (win == WIN_OPEN && xl_alive()) present();
}

void x11_display_hold(bool (*should_stop)(void)) {
    if (!x11_display_shown()) return;
    present();
    while (xl_alive() && xl_shown()) {
        xl_event e;
        while (xl_event_next(&e)) {
            if (e.type == XL_KEY && !is_modifier(e.key)) return;
            if (e.type == XL_CLOSE || e.type == XL_LOST) return;
        }
        if (should_stop && should_stop()) return;
        hal_time_sleep_us(POLL_US);
    }
}
