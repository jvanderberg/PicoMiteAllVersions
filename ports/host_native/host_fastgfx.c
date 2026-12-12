/*
 * host_fastgfx.c — host implementations of FASTGFX and FRAMEBUFFER commands.
 *
 * Device uses DMA + dual-core to double-buffer against an LCD; host
 * keeps a back plane and copies it to the screen on SWAP. The planes
 * themselves belong to host_fb.c (host_fb_fastgfx_*), which also does
 * FRAMEBUFFER CREATE/LAYER/WRITE/SYNC/WAIT/COPY/MERGE/CLOSE; this file
 * parses the commands and paces the frames.
 */

#include <setjmp.h>
#include <string.h>

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "bytecode.h"
#include "host_fb.h"
#include "host_sim_server.h"
#include "host_time.h"

/* Host-port resync hook. Native and WASM both check the wall clock and
 * skip ahead if the deadline drifted past >2 frames behind real time (a
 * slow frame, the process stopped or swapped out; a GC pause, a tab
 * visibility flip).
 * Impls in ports/{host_native,host_wasm}/host_fastgfx_resync.c. */
extern uint64_t host_fastgfx_resync_after_sleep(uint64_t next_sync_us, uint64_t frame_us);

static int host_fastgfx_active = 0;
static int host_fastgfx_fps = 0;
static uint64_t host_fastgfx_next_sync_us = 0;

void host_fastgfx_reset_state(void) {
    host_fastgfx_active = 0;
    host_fastgfx_fps = 0;
    host_fastgfx_next_sync_us = 0;
}

void bc_fastgfx_swap(void) {
    host_fb_fastgfx_swap(host_fastgfx_active);
}

void bc_fastgfx_sync(void) {
    if (!host_fastgfx_active || host_fastgfx_fps <= 0) return;
    uint64_t frame_us = 1000000ULL / (uint64_t)host_fastgfx_fps;
    uint64_t now = host_time_us_64();
    if (host_fastgfx_next_sync_us == 0) host_fastgfx_next_sync_us = now + frame_us;
    if (now < host_fastgfx_next_sync_us) host_sleep_us(host_fastgfx_next_sync_us - now);
    host_fastgfx_next_sync_us += frame_us;
    host_fastgfx_next_sync_us = host_fastgfx_resync_after_sleep(host_fastgfx_next_sync_us, frame_us);
}

void bc_fastgfx_create(void) {
    host_fb_fastgfx_create();
    host_fastgfx_active = 1;
    host_fastgfx_next_sync_us = 0;
}

void bc_fastgfx_close(void) {
    if (!host_fastgfx_active) error("FASTGFX not active");
    host_fb_fastgfx_close();
    host_fastgfx_active = 0;
    host_fastgfx_next_sync_us = 0;
}

void bc_fastgfx_reset(void) {
    host_fb_fastgfx_release();
    host_fastgfx_active = 0;
    host_fastgfx_next_sync_us = 0;
}

void bc_fastgfx_set_fps(int fps) {
    if (fps < 1 || fps > 1000) error("Number out of bounds");
    host_fastgfx_fps = fps;
    host_fastgfx_next_sync_us = 0;
}

void cmd_fastgfx(void) {
    unsigned char * p;

    if ((p = checkstring(cmdline, (unsigned char *)"CREATE"))) {
        checkend(p);
        bc_fastgfx_create();
        return;
    }
    if ((p = checkstring(cmdline, (unsigned char *)"CLOSE"))) {
        checkend(p);
        bc_fastgfx_close();
        return;
    }
    if ((p = checkstring(cmdline, (unsigned char *)"SWAP"))) {
        checkend(p);
        bc_fastgfx_swap();
        return;
    }
    if ((p = checkstring(cmdline, (unsigned char *)"SYNC"))) {
        checkend(p);
        bc_fastgfx_sync();
        return;
    }
    if ((p = checkstring(cmdline, (unsigned char *)"FPS"))) {
        bc_fastgfx_set_fps(getint(p, 1, 1000));
        return;
    }

    error("Syntax");
}

void cmd_framebuffer(void) {
    unsigned char * p = NULL;

    if ((p = checkstring(cmdline, (unsigned char *)"CREATE"))) {
        if (checkstring(p, (unsigned char *)"FAST")) {
            /* FAST flag accepted but no-op on host (no DMA) */
        } else {
            checkend(p);
        }
        host_framebuffer_create();
        return;
    }
    if ((p = checkstring(cmdline, (unsigned char *)"LAYER"))) {
        getargs(&p, 1, (unsigned char *)",");
        if (argc == 0) {
            host_framebuffer_layer(0, 0);
            return;
        }
        if (argc != 1) error("Syntax");
        host_framebuffer_layer(1, getint(argv[0], 0, 0xFFFFFF));
        return;
    }
    if ((p = checkstring(cmdline, (unsigned char *)"WRITE"))) {
        if (checkstring(p, (unsigned char *)"N")) {
            host_framebuffer_write('N');
            return;
        }
        if (checkstring(p, (unsigned char *)"F")) {
            host_framebuffer_write('F');
            return;
        }
        if (checkstring(p, (unsigned char *)"L")) {
            host_framebuffer_write('L');
            return;
        }
        getargs(&p, 1, (unsigned char *)",");
        if (argc != 1) error("Syntax");
        {
            char * q = (char *)getCstring(argv[0]);
            if (strcasecmp(q, "N") == 0)
                host_framebuffer_write('N');
            else if (strcasecmp(q, "F") == 0)
                host_framebuffer_write('F');
            else if (strcasecmp(q, "L") == 0)
                host_framebuffer_write('L');
            else
                error("Syntax");
        }
        return;
    }
    if ((p = checkstring(cmdline, (unsigned char *)"SYNC"))) {
        checkend(p);
        host_framebuffer_sync();
        return;
    }
    if ((p = checkstring(cmdline, (unsigned char *)"WAIT"))) {
        checkend(p);
        host_framebuffer_wait();
        return;
    }
    if ((p = checkstring(cmdline, (unsigned char *)"COPY"))) {
        char from = 0;
        char to = 0;
        int background = 0;
        getargs(&p, 5, (unsigned char *)",");
        if (!(argc == 3 || argc == 5)) error("Syntax");
        if (checkstring(argv[0], (unsigned char *)"N"))
            from = 'N';
        else if (checkstring(argv[0], (unsigned char *)"F"))
            from = 'F';
        else if (checkstring(argv[0], (unsigned char *)"L"))
            from = 'L';
        else {
            char * q = (char *)getCstring(argv[0]);
            if (strcasecmp(q, "N") == 0)
                from = 'N';
            else if (strcasecmp(q, "F") == 0)
                from = 'F';
            else if (strcasecmp(q, "L") == 0)
                from = 'L';
            else
                error("Syntax");
        }
        if (checkstring(argv[2], (unsigned char *)"N"))
            to = 'N';
        else if (checkstring(argv[2], (unsigned char *)"F"))
            to = 'F';
        else if (checkstring(argv[2], (unsigned char *)"L"))
            to = 'L';
        else {
            char * q = (char *)getCstring(argv[2]);
            if (strcasecmp(q, "N") == 0)
                to = 'N';
            else if (strcasecmp(q, "F") == 0)
                to = 'F';
            else if (strcasecmp(q, "L") == 0)
                to = 'L';
            else
                error("Syntax");
        }
        if (argc == 5) {
            if (!checkstring(argv[4], (unsigned char *)"B")) error("Syntax");
            background = 1;
        }
        host_framebuffer_copy(from, to, background);
        return;
    }
    if ((p = checkstring(cmdline, (unsigned char *)"MERGE"))) {
        int colour = 0;
        int has_colour = 0;
        int mode = BC_FB_MERGE_MODE_NOW;
        int has_rate = 0;
        int rate_ms = 0;
        getargs(&p, 5, (unsigned char *)",");
        if (argc >= 1 && *argv[0]) {
            colour = getint(argv[0], 0, 0xFFFFFF);
            has_colour = 1;
        }
        if (argc >= 3 && *argv[2]) {
            if (checkstring(argv[2], (unsigned char *)"B"))
                mode = BC_FB_MERGE_MODE_B;
            else if (checkstring(argv[2], (unsigned char *)"R"))
                mode = BC_FB_MERGE_MODE_R;
            else if (checkstring(argv[2], (unsigned char *)"A"))
                mode = BC_FB_MERGE_MODE_A;
            else
                error("Syntax");
        }
        if (argc == 5 && *argv[4]) {
            rate_ms = getint(argv[4], 0, 600000);
            has_rate = 1;
        }
        host_framebuffer_merge(has_colour, colour, mode, has_rate, rate_ms);
        return;
    }
    if ((p = checkstring(cmdline, (unsigned char *)"CLOSE"))) {
        if (checkstring(p, (unsigned char *)"F")) {
            host_framebuffer_close('F');
            return;
        }
        if (checkstring(p, (unsigned char *)"L")) {
            host_framebuffer_close('L');
            return;
        }
        checkend(p);
        host_framebuffer_close('A');
        return;
    }

    error("Syntax");
}
