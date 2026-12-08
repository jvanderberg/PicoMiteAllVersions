/*
 * drivers/rgb121_present_pixels/rgb121_present_pixels.c
 *
 * copyframetoscreen() for displays with no RGB121 scanline path of their
 * own: each 4-bit pixel goes to the screen through DrawPixel and the
 * RGB121 palette. BLIT MEMORY and BLIT COMPRESSED use it to draw straight
 * to the screen when no framebuffer is selected.
 *
 * s holds two pixels a byte, low nibble first; odd says the first pixel
 * is in the high nibble of the first byte.
 */

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"

void copyframetoscreen(uint8_t * s, int xstart, int xend, int ystart, int yend, int odd) {
    int c;
    int i = (xend - xstart + 1) * (yend - ystart + 1);
    int x = xstart, y = ystart;
    if (odd) {
        c = (*s & 0xF0) >> 4;
        DrawPixel(x, y, RGB121map[c]);
        if (x == xend) {
            x = xstart;
            y++;
        } else
            x++;
        s++;
        i--;
    }
    while (i > 0) {
        c = *s & 0xF;
        DrawPixel(x, y, RGB121map[c]);
        if (x == xend) {
            x = xstart;
            y++;
        } else
            x++;
        if (i > 1) {
            c = (*s & 0xF0) >> 4;
            DrawPixel(x, y, RGB121map[c]);
            if (x == xend) {
                x = xstart;
                y++;
            } else
                x++;
            s++;
            i -= 2;
        } else
            i--;
    }
}
