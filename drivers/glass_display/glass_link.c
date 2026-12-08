/*
 * drivers/glass_display/glass_link.c — /dev/glass through glass.h (see
 * glass_link.h).
 */

#include <signal.h>
#include <stdlib.h>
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

/* $DISPLAY is unset, or is console vt's own display (:N, glassterm's,
 * which a login there gets): anything else is somewhere the user asked
 * to draw instead. */
static bool display_is_console(int vt) {
    const char * d = getenv("DISPLAY");
    char * end;
    long n;

    if (d == NULL || *d == '\0') return true;
    if (strncmp(d, "unix:", 5) == 0) d += 4;
    if (*d != ':') return false;
    n = strtol(d + 1, &end, 10);
    return n == vt && end != d + 1 && (*end == '\0' || strcmp(end, ".0") == 0);
}

bool gl_available(void) {
    int vt = glass_vt_();
    return vt > 0 && display_is_console(vt) && glass_probe(GLASS_640x480x4);
}

int gl_open(gl_format f) {
    static const int ending[] = {SIGHUP, SIGTERM, SIGINT, SIGQUIT, SIGPIPE};
    sigset_t block, was;
    int rc = 0;

    if (opened) return 0;
    /* a signal that ends the program waits until `opened` says what to
     * give back (gl_restore): mid-way, the console is half taken */
    sigemptyset(&block);
    for (size_t i = 0; i < sizeof ending / sizeof ending[0]; i++) sigaddset(&block, ending[i]);
    sigprocmask(SIG_BLOCK, &block, &was);
    if (glass_open_format(&g, format_word(f), GLASS_KEEP_SIGNALS) < 0)
        rc = -1;
    else
        opened = true;
    sigprocmask(SIG_SETMASK, &was, NULL);
    return rc;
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
