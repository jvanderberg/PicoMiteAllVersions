/*
 * hal/generic/hal_display_accel_noop.c — no-op display-acceleration impl.
 *
 * Linked by every port that does not offload whole shapes, framebuffer
 * blits, or 4-bit blit rows to a display server. Every hook returns false
 * / 0 so Draw.c and the VM run their normal software paths.
 */

#include "hal/hal_display_accel.h"

bool hal_display_accel_line(int x1, int y1, int x2, int y2, int w, int c) {
    (void)x1;
    (void)y1;
    (void)x2;
    (void)y2;
    (void)w;
    (void)c;
    return false;
}

bool hal_display_accel_circle(int x, int y, int radius, int w, int c, int fill, double aspect) {
    (void)x;
    (void)y;
    (void)radius;
    (void)w;
    (void)c;
    (void)fill;
    (void)aspect;
    return false;
}

bool hal_display_accel_triangle(int x0, int y0, int x1, int y1, int x2, int y2, int c, int fill) {
    (void)x0;
    (void)y0;
    (void)x1;
    (void)y1;
    (void)x2;
    (void)y2;
    (void)c;
    (void)fill;
    return false;
}

bool hal_display_accel_blit_move(int x1, int y1, int x2, int y2, int w, int h) {
    (void)x1;
    (void)y1;
    (void)x2;
    (void)y2;
    (void)w;
    (void)h;
    return false;
}

bool hal_display_accel_scroll_h(int pixels, int hres, int vres) {
    (void)pixels;
    (void)hres;
    (void)vres;
    return false;
}

bool hal_display_accel_scroll_v(int lines, int hres, int vres) {
    (void)lines;
    (void)hres;
    (void)vres;
    return false;
}

int hal_display_accel_blit_framebuffer(char src, char dst, int x1, int y1, int x2, int y2, int w, int h, int blank) {
    (void)src;
    (void)dst;
    (void)x1;
    (void)y1;
    (void)x2;
    (void)y2;
    (void)w;
    (void)h;
    (void)blank;
    return 0;
}

bool hal_display_accel_takes_frame_rows(void) {
    return false;
}

bool hal_display_accel_copy_frame(unsigned char * s, int xstart, int xend, int ystart, int yend, int odd) {
    (void)s;
    (void)xstart;
    (void)xend;
    (void)ystart;
    (void)yend;
    (void)odd;
    return false;
}
