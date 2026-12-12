/*
 * esp32_compat.c — small porting bits with no obvious category:
 *
 *   - flash_prog_buf: RAM-backed mirror of the program-memory region.
 *     Replaced by an esp_partition-backed impl in a later phase.
 *   - cmd_framebuffer: direct-command parser that forwards to the
 *     ESP32 VM framebuffer HAL.
 *
 * (timegm + the mmbasic_timegm/mmbasic_gmtime shim wrappers used to
 * live here. Retired in favour of the hal_calendar contract; the
 * canonical impl now lives in drivers/calendar/calendar_bare.c.)
 */

#include <stdint.h>
#include <stddef.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "MMBasic_Includes.h"
#include "hal/hal_time.h"
#include "hal/hal_stack.h"
#include "hal/hal_critical.h"
#include "hal/hal_vm_framebuffer.h"

/* ---- runtime backing storage ---- */

/* MAX_PROG_SIZE for the program + a small "erased flash" tail. Both
 * regions are 0xff-filled to mirror XIP-mapped flash semantics:
 * PrepareProgramExt walks past the program terminator looking for
 * 0xff as "end of program / start of CFunction area", and the
 * CFunction-walk loop expects 0xffffffff-aligned terminator. Stale
 * bytes here corrupt the walk and crash with LoadProhibited. */
#define FLASH_PROG_TRAILER 4096

/* Allocated from the internal heap at boot rather than .bss: the buffer is
 * MAX_PROG_SIZE + trailer (tens of KB), and on classic ESP32 the static
 * dram0_0 segment cannot hold it alongside the MMBasic heap and variable
 * table, while the runtime heap also spans DRAM that static data cannot
 * reach. app_main calls this before any flash_prog_buf use. It must not
 * run from a C constructor: constructors execute before ESP-IDF reclaims
 * the ROM-reserved D/IRAM regions into the heap, and an early allocation
 * this size starves the esp_timer/main-task creation that follows. */
unsigned char * flash_prog_buf;

void esp32_flash_prog_buf_init(void) {
    if (flash_prog_buf) return;
    flash_prog_buf = heap_caps_malloc(MAX_PROG_SIZE + FLASH_PROG_TRAILER,
                                      MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    /* PSRAM spill-over, mirroring GetSystemMemory: on the S3 the internal
     * heap is split across SRAM regions and cannot host this block
     * contiguously alongside the interpreter task stack. Interpreter and
     * file-op access is task-context with cache enabled, so PSRAM is a
     * valid home; no-PSRAM chips have no SPIRAM region and skip this. */
    if (!flash_prog_buf)
        flash_prog_buf = heap_caps_malloc(MAX_PROG_SIZE + FLASH_PROG_TRAILER,
                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!flash_prog_buf) {
        ESP_LOGE("esp32_compat",
                 "flash_prog_buf alloc failed: need=%u internal8 free=%u largest=%u",
                 (unsigned)(MAX_PROG_SIZE + FLASH_PROG_TRAILER),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        abort();
    }
    memset(flash_prog_buf, 0xff, MAX_PROG_SIZE + FLASH_PROG_TRAILER);
}

/* ---- BASIC FRAMEBUFFER direct-command surface ---- */

static char fb_target_from_arg(unsigned char * p) {
    if (checkstring(p, (unsigned char *)"N")) return 'N';
    if (checkstring(p, (unsigned char *)"F")) return 'F';
    if (checkstring(p, (unsigned char *)"L")) return 'L';

    char * q = (char *)getCstring(p);
    if (q[0] != 0 && q[1] == 0) {
        char target = (char)toupper((unsigned char)q[0]);
        if (target == 'N' || target == 'F' || target == 'L') return target;
    }
    error("Syntax");
    return 0;
}

static int fb_mode_from_arg(unsigned char * p) {
    if (checkstring(p, (unsigned char *)"B")) return 1;
    if (checkstring(p, (unsigned char *)"R")) return 2;
    if (checkstring(p, (unsigned char *)"A")) return 3;
    char * q = (char *)getCstring(p);
    if (q[0] != 0 && q[1] == 0) {
        switch (toupper((unsigned char)q[0])) {
        case 'B':
            return 1;
        case 'R':
            return 2;
        case 'A':
            return 3;
        }
    }
    error("Syntax");
    return 0;
}

void cmd_framebuffer(void) {
    unsigned char * p = NULL;
    if ((p = checkstring(cmdline, (unsigned char *)"CREATE"))) {
        int fast = 0;
        unsigned char * q = checkstring(p, (unsigned char *)"FAST");
        if (q) {
            fast = 1;
            checkend(q);
        } else {
            checkend(p);
        }
        hal_vm_framebuffer_create(fast);
    } else if ((p = checkstring(cmdline, (unsigned char *)"LAYER"))) {
        int has_colour = 0;
        int colour = 0;
        if (checkstring(p, (unsigned char *)"TOP")) error("Unsupported FRAMEBUFFER LAYER TOP");
        if (*p) {
            has_colour = 1;
            colour = getinteger(p);
        }
        hal_vm_framebuffer_layer(has_colour, colour);
    } else if ((p = checkstring(cmdline, (unsigned char *)"WRITE"))) {
        hal_vm_framebuffer_write(fb_target_from_arg(p));
    } else if ((p = checkstring(cmdline, (unsigned char *)"CLOSE"))) {
        while (*p == ' ') p++;
        hal_vm_framebuffer_close(*p ? fb_target_from_arg(p) : 'A');
    } else if ((p = checkstring(cmdline, (unsigned char *)"MERGE"))) {
        int has_colour = 0;
        int colour = 0;
        int mode = 0;
        int has_rate = 0;
        int rate_ms = 0;
        getargs(&p, 5, (unsigned char *)",");
        if (argc >= 1 && *argv[0]) {
            has_colour = 1;
            colour = getinteger(argv[0]);
        }
        if (argc >= 3 && *argv[2]) mode = fb_mode_from_arg(argv[2]);
        if (argc == 5 && *argv[4]) {
            has_rate = 1;
            rate_ms = getint(argv[4], 0, 60 * 10 * 1000);
        }
        hal_vm_framebuffer_merge(has_colour, colour, mode, has_rate, rate_ms);
    } else if ((p = checkstring(cmdline, (unsigned char *)"SYNC"))) {
        checkend(p);
        hal_vm_framebuffer_sync();
    } else if ((p = checkstring(cmdline, (unsigned char *)"WAIT"))) {
        checkend(p);
        hal_vm_framebuffer_wait();
    } else if ((p = checkstring(cmdline, (unsigned char *)"COPY"))) {
        int background = 0;
        getargs(&p, 5, (unsigned char *)",");
        if (!(argc == 3 || argc == 5)) error("Syntax");
        if (argc == 5) {
            if (fb_mode_from_arg(argv[4]) != 1) error("Syntax");
            background = 1;
        }
        hal_vm_framebuffer_copy(fb_target_from_arg(argv[0]),
                                fb_target_from_arg(argv[2]),
                                background);
    } else {
        error("Syntax");
    }
}

/* ---- microsecond clock ----
 * External.c's canonical readusclock is gated to non-host builds; on
 * ESP32 we provide our own backed by esp_timer_get_time. Used by
 * bc_vm.c's PAUSE / TIMER paths and by SETTICK accounting. */
uint64_t readusclock(void) {
    return (uint64_t)esp_timer_get_time();
}

/* MMBasic's busy-wait microsecond delay. Short waits busy-spin via
 * esp_rom_delay_us (no FreeRTOS yield); longer waits hand off to the
 * scheduler so the watchdog and USB driver can run. */
void uSec(int us) {
    if (us <= 0) return;
    hal_time_sleep_us((uint32_t)us);
}

/* The interpreter runs on its own FreeRTOS task (app_main.c); the floor is
 * the bottom of that task's stack, read on the task itself, with room for
 * newlib's printf and the register-window spills below the last check. */
uintptr_t hal_stack_floor(void) {
    return (uintptr_t)pxTaskGetStackStart(NULL) + 2048;
}

/* A spinlock section: IntSignal's callers run on either core, in tasks. */
static portMUX_TYPE s_critical_mux = portMUX_INITIALIZER_UNLOCKED;
uint32_t hal_critical_enter(void) {
    portENTER_CRITICAL_SAFE(&s_critical_mux);
    return 0;
}

void hal_critical_exit(uint32_t state) {
    (void)state;
    portEXIT_CRITICAL_SAFE(&s_critical_mux);
}

/* PSRAMsize / PSRAMbase / hal_psram_* live in hal_psram_esp32.c — the
 * ESP32 HAL implementation reserves a slab via heap_caps_aligned_alloc()
 * and publishes the (base, size) pair to MMBasic at boot. */
