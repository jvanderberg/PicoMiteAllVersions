/*
 * ports/pc386/pc386_interp.c — interpreter-level glue, not a hardware
 * driver but real implementations of MMBasic commands that ride on top
 * of pc386's runtime:
 *
 *   WATCHDOG ms / OFF / (bare = kick)    — soft watchdog
 *   MM.INFO(...)                         — runtime query
 *
 * SETTICK and GetIntAddress are shared (shared/mmbasic/mm_misc_shared.c),
 * and IRETURN and the interrupt dispatcher (runtime_interrupt.c, driven
 * from pc386_runtime.c, which also SoftResets on watchdog expiry).
 */

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "bc_compile_option.h"

extern void pc386_watchdog_kick(uint32_t period_ms);

extern short gui_font_width, gui_font_height;
extern int gui_fcolour, gui_bcolour;

/* ---------- WATCHDOG ------------------------------------------------- */
/* Canonical MMBasic forms (per core/mmbasic/MM_Misc.c):
 *     WATCHDOG ms       — arm or refresh; resets if not refreshed before
 *                         the countdown elapses (call repeatedly to stay
 *                         alive — this IS the "kick" pattern, no bare form)
 *     WATCHDOG OFF      — disarm
 *     WATCHDOG HW ...   — hardware WDT (errors on pc386: no HW WDT)
 * The poll-based decrement + SoftReset lives in pc386_runtime.c's
 * check_interrupt(). */

void cmd_watchdog(void) {
    unsigned char * p;
    if ((p = checkstring(cmdline, (unsigned char *)"HW"))) {
        (void)p;
        error("WATCHDOG HW not available on pc386 (no hardware WDT)");
    }
    if (checkstring(cmdline, (unsigned char *)"OFF") != NULL) {
        pc386_watchdog_kick(0);
        return;
    }
    int ms = getint(cmdline, 1, 0x7FFFFFFF);
    pc386_watchdog_kick((uint32_t)ms);
}
