/*
 * drivers/glass_display/glass_link.c — /dev/glass through glass.h (see
 * glass_link.h).
 */

#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

/* MMBasic has a global called mmap (its heap's map, core/mmbasic/Memory.c),
 * which the linker takes for libc's: glass.h's mmap is the system call. */
static void * glass_mmap_(void * addr, size_t len, int prot, int flags, int fd, off_t off) {
    return (void *)syscall(SYS_mmap2, addr, len, prot, flags, fd, (long)(off >> 12));
}
#define mmap glass_mmap_

#include "glass.h"

#include "glass_link.h"

static struct glass g;
static bool opened;

static uint32_t format_word(gl_format f) {
    return f == GL_320x240x8 ? GLASS_320x240x8 : GLASS_640x480x4;
}

bool gl_available(void) {
    return glass_vt_() > 0 && access("/dev/glass", R_OK | W_OK) == 0;
}

int gl_open(gl_format f) {
    if (opened) return 0;
    if (glass_open_format(&g, format_word(f), GLASS_KEEP_SIGNALS) < 0) return -1;
    opened = true;
    return 0;
}

int gl_reformat(gl_format f) {
    return glass_reformat(&g, format_word(f));
}

uint8_t * gl_canvas(void) {
    return glass_canvas(&g);
}

void gl_present(void) {
    glass_present(&g);
}

void gl_palette(const uint8_t * rgb) {
    glass_palette(&g, rgb);
}

bool gl_event(int * type, int * code, int * value) {
    struct glass_event e;
    if (!glass_event(&g, &e)) return false;
    *type = e.type;
    *code = e.code;
    *value = e.value;
    return true;
}

bool gl_active(void) {
    return g.active != 0;
}

void gl_restore(void) {
    if (opened) glass_restore_(&g);
}
