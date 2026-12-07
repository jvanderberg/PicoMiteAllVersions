/*
 * ports/pc386/pc386_interp.c — interpreter-level glue, not a hardware
 * driver but real implementations of MMBasic commands that ride on top
 * of pc386's runtime:
 *
 *   IRETURN                              — return from a tick handler
 *   WATCHDOG ms / OFF / (bare = kick)    — soft watchdog
 *   MM.INFO(...)                         — runtime query
 *
 * SETTICK and GetIntAddress are shared (shared/mmbasic/mm_misc_shared.c).
 * The poll-based driver (which advances TickTimer, fires handlers, and
 * SoftResets on watchdog expiry) lives in pc386_runtime.c's
 * check_interrupt().
 */

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "bc_compile_option.h"

extern unsigned char * InterruptReturn;
extern unsigned char * nextstmt;
extern int g_LocalIndex;
extern void pc386_watchdog_kick(uint32_t period_ms);

extern short gui_font_width, gui_font_height;
extern int gui_fcolour, gui_bcolour;

/* ---------- IRETURN ------------------------------------------------- */

void cmd_ireturn(void) {
    if (InterruptReturn == NULL) error("Not in interrupt");
    nextstmt = InterruptReturn;
    InterruptReturn = NULL;
    if (g_LocalIndex > 0) g_LocalIndex--;
}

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

/* ---------- MM.INFO -------------------------------------------------- */

void fun_info(void) {
    sret = GetTempMemory(STRINGSIZE);
    if (!ep || !*ep) {
        sret[0] = 0;
        targ = T_STR;
        return;
    }
    if (bc_compile_mminfo(ep)) return;
    if (checkstring(ep, (unsigned char *)"HRES")) {
        iret = HRes;
        targ = T_INT;
        return;
    }
    if (checkstring(ep, (unsigned char *)"VRES")) {
        iret = VRes;
        targ = T_INT;
        return;
    }
    if (checkstring(ep, (unsigned char *)"FONTWIDTH")) {
        iret = gui_font_width;
        targ = T_INT;
        return;
    }
    if (checkstring(ep, (unsigned char *)"FONTHEIGHT")) {
        iret = gui_font_height;
        targ = T_INT;
        return;
    }
    if (checkstring(ep, (unsigned char *)"FONT")) {
        iret = (gui_font >> 4) + 1;
        targ = T_INT;
        return;
    }
    if (checkstring(ep, (unsigned char *)"FCOLOUR") ||
        checkstring(ep, (unsigned char *)"FCOLOR")) {
        iret = gui_fcolour;
        targ = T_INT;
        return;
    }
    if (checkstring(ep, (unsigned char *)"BCOLOUR") ||
        checkstring(ep, (unsigned char *)"BCOLOR")) {
        iret = gui_bcolour;
        targ = T_INT;
        return;
    }
    if (checkstring(ep, (unsigned char *)"PLAYING") ||
        checkstring(ep, (unsigned char *)"SOUND")) {
        strcpy((char *)sret, PlayingStr[CurrentlyPlaying]);
        CtoM(sret);
        targ = T_STR;
        return;
    }
    if (checkstring(ep, (unsigned char *)"VERSION")) {
        strcpy((char *)sret, MMBASIC_BANNER_NAME);
        CtoM(sret);
        targ = T_STR;
        return;
    }
    if (checkstring(ep, (unsigned char *)"HEAP") ||
        checkstring(ep, (unsigned char *)"MEMORY")) {
        iret = (int64_t)MMHeap;
        targ = T_INT;
        return;
    }
    iret = 0;
    targ = T_INT;
}
