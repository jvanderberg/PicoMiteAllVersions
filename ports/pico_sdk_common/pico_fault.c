#include "pico_runtime_internal.h"
#include "hal/hal_watchdog.h"
#include "hardware/structs/watchdog.h"

static void __not_in_flash_func(picomite_runtime_checkabort_service)(void) {
    ProcessWeb(1); /* stub no-op on non-WiFi */
    routinechecks();
}

static void __not_in_flash_func(picomite_runtime_before_abort)(void) {
    WDTimer = 0; // turn off the watchdog timer
    calibrate = 0;
    ShowCursor(false);
    hal_display_merge_abort();
}

static mmbasic_runtime_abort_adapter picomite_abort_adapter = {
    .service = picomite_runtime_checkabort_service,
    .abort_flag = &MMAbort,
    .flags = MMBASIC_RUNTIME_ABORT_FLAG_CHECK_ABORT |
             MMBASIC_RUNTIME_ABORT_FLAG_DO_END_LONGJMP,
    .before_abort = picomite_runtime_before_abort,
};

void __not_in_flash_func(CheckAbort)(void) {
    mmbasic_runtime_checkabort(&picomite_abort_adapter);
}
extern void bc_crash_save_fault(void);
extern void bc_crash_dump_if_any(void);
/* Where the last fault happened: PC, LR and CFSR in watchdog scratch
 * registers 0-2 (4-7 are the boot ROM's), which keep them through the
 * reset that follows for pico_fault_report at the next boot. */
#define FAULT_PC watchdog_hw->scratch[0]
#define FAULT_LR watchdog_hw->scratch[1]
#define FAULT_CFSR watchdog_hw->scratch[2]

void __used sigbus_frame(const uint32_t * frame);

/* The fault vector: passes the stacked exception frame (r0-r3, r12, lr,
 * pc, xpsr) from whichever stack was in use to sigbus_frame. */
void __attribute__((naked)) sigbus(void) {
    __asm volatile(
        "movs r0, #4\n"
        "mov r1, lr\n"
        "tst r0, r1\n"
        "beq 1f\n"
        "mrs r0, psp\n"
        "b 2f\n"
        "1:\n"
        "mrs r0, msp\n"
        "2:\n"
        "ldr r1, =sigbus_frame\n"
        "bx r1\n"
        ".ltorg\n");
}

void pico_fault_report(void) {
    char buff[96];
    snprintf(buff, sizeof buff, "Fault at PC %08lX, LR %08lX (CFSR %08lX)\r\n",
             (unsigned long)FAULT_PC, (unsigned long)FAULT_LR, (unsigned long)FAULT_CFSR);
    MMPrintString(buff);
}

void __used sigbus_frame(const uint32_t * frame) {
    /* The board resets whatever happens below: console output can wait
     * forever on a USB host the fault has stopped being served. The crash
     * record survives the watchdog's reset like a soft reset's. */
    _excep_code = FAULT_RESET;
    watchdog_enable(8000, 1);
    FAULT_PC = frame[6];
    FAULT_LR = frame[5];
#ifdef rp2350
    FAULT_CFSR = *(volatile uint32_t *)0xE000ED28;
#else
    FAULT_CFSR = 0; /* the M0+ has no fault status register */
#endif
    bc_crash_save_fault();
    MMPrintString("Error: Invalid address - resetting\r\n");
    uSec(5000000);
    fileio_flash_write_begin();
    //	flash_range_erase(PROGSTART, MAX_PROG_SIZE);
    LoadOptions();
    if (Option.NoReset == 0) {
        Option.Autorun = 0;
        SaveOptions();
    }
    fileio_flash_write_end();
    memset(inpbuf, 0, STRINGSIZE);
    _excep_code = FAULT_RESET;
    hal_keyboard_quiesce_for_reset();
    hal_watchdog_reboot();
    while (1);
}
