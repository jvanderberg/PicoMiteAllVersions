/*
 * hal/hal_display_accel.h — link-time HAL for display-accelerated drawing.
 *
 * Some displays (such as an X11 server) can render whole shapes, copies,
 * scrolls, and 4-bit blit rows natively instead of decomposing them into
 * pixel/rectangle callbacks in Draw.c. Ports without display acceleration
 * link hal/generic/hal_display_accel_noop.c, whose functions all return
 * false / 0 so Draw.c and the VM run their standard software paths.
 *
 * Global HAL conventions apply (see hal/CONTRACT.md): implementations
 * must not call MMBasic's error(); hal_display_accel_blit_framebuffer()
 * returns a negative HAL_DISPLAY_ACCEL_ERR_* code so the caller raises
 * the corresponding MMBasic error.
 */

#ifndef HAL_DISPLAY_ACCEL_H
#define HAL_DISPLAY_ACCEL_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HAL_DISPLAY_ACCEL_ERR_NO_FRAME (-1)
#define HAL_DISPLAY_ACCEL_ERR_NO_LAYER (-2)

/* Whole-shape acceleration hooks. Return true if the display drew the
 * shape itself, or false to fall back to Draw.c / VM rasterisation. */
bool hal_display_accel_line(int x1, int y1, int x2, int y2, int w, int c);
bool hal_display_accel_circle(int x, int y, int radius, int w, int c, int fill, double aspect);
bool hal_display_accel_triangle(int x0, int y0, int x1, int y1, int x2, int y2, int c, int fill);

/* BLIT x1, y1, x2, y2, w, h (already clipped to the display) on the
 * current drawing target. Returns true if handled. */
bool hal_display_accel_blit_move(int x1, int y1, int x2, int y2, int w, int h);

/* Horizontal / vertical scroll of the current drawing target (pixels > 0
 * scrolls right, < 0 left; lines > 0 scrolls up, < 0 down). Returns true
 * if the display handled the scroll (including no-op full-screen shift
 * when |delta| >= extent). */
bool hal_display_accel_scroll_h(int pixels, int hres, int vres);
bool hal_display_accel_scroll_v(int lines, int hres, int vres);

/* BLIT FRAMEBUFFER src, dst, x1, y1, x2, y2, w, h[, blank].
 * `src` and `dst` are uppercase plane letters ('N', 'F', 'L', 'T').
 * `blank` is the transparent 4-bit colour index (0-15) or -1.
 * Returns:
 *   > 0  handled by the display driver
 *     0  not accelerated; caller should use its normal path
 *   HAL_DISPLAY_ACCEL_ERR_NO_FRAME  'F' plane has not been created
 *   HAL_DISPLAY_ACCEL_ERR_NO_LAYER  'L' plane has not been created */
int hal_display_accel_blit_framebuffer(char src, char dst, int x1, int y1, int x2, int y2, int w, int h, int blank);

/* True when the display accepts 4-bit pixel rows directly via
 * hal_display_accel_copy_frame() for BLIT MEMORY and BLIT COMPRESSED
 * regardless of WriteBuf. */
bool hal_display_accel_takes_frame_rows(void);

/* Draw rows of 4-bit pixels (two pixels per byte, low nibble first; when
 * `odd` is non-zero the first pixel is in the high nibble of byte 0).
 * Returns true if handled, false to fall back to copyframetoscreen(). */
bool hal_display_accel_copy_frame(unsigned char * s, int xstart, int xend, int ystart, int yend, int odd);

#ifdef __cplusplus
}
#endif

#endif /* HAL_DISPLAY_ACCEL_H */
