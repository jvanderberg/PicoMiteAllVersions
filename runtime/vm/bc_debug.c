/*
 * bc_debug.c -- VM debug flag and crash breadcrumbs
 *
 * The crash breadcrumb trail survives a device reset and is reported on the
 * next boot. The disassembler and state dump are in bc_disasm.c, which only
 * the host links.
 */

#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "bytecode.h"
#include "bc_alloc.h"
#include "vm_device_support.h"

/* Global debug flag - when set, VM execution dumps the disassembly and
 * prints its checkpoints */
int bc_debug_enabled = 0;

/* Host debugging aids (bc_disasm.c), installed by a port that links them. */
void (*bc_debug_disasm_hook)(BCCompiler * cs) = NULL;
void (*bc_report_bridge_hook)(int line, const char * why) = NULL;
void (*bc_report_run_hook)(int line) = NULL;
void (*bc_debug_state_hook)(BCVMState * vm) = NULL;

/* Output helper: works on both host and device */
static char dbg_buf[256];

static void dbg_print(const char * fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(dbg_buf, sizeof(dbg_buf), fmt, ap);
    va_end(ap);
    MMPrintString(dbg_buf);
}

/* ======================================================================
 * Crash breadcrumb system
 *
 * On device: BCCrashInfo lives in __uninitialized_ram, which survives
 * watchdog/soft resets.  bc_crash_checkpoint() writes the current stage
 * and stack pointer there.  If a HardFault fires, sigbus() calls
 * bc_crash_save_fault() to capture ARM fault registers, then the
 * device resets.  On next boot, bc_crash_dump_if_any() checks for
 * a valid breadcrumb and prints the crash report.
 *
 * On host: regular static var (for testing the API).
 * ====================================================================== */

/* Storage attribute comes from port_config.h: the device ports put the
 * struct in .uninitialized_data so it survives a soft / watchdog reset
 * for next-boot crash-report recovery; host's BC_CRASH_INFO_ATTR
 * expands to empty (plain BSS). */
#include "port_config.h"
BC_CRASH_INFO_ATTR BCCrashInfo bc_crash_info;

/*
 * Record a checkpoint — always writes to breadcrumb, always prints.
 * Printing ensures we see progress even if the display is cleared on reset.
 */
void bc_crash_checkpoint(int stage, const char * label) {
    /* If this is the first checkpoint since last clear, init rolling state */
    if (bc_crash_info.magic != BC_CRASH_MAGIC) {
        bc_crash_info.sp_lowest = 0xFFFFFFFFu;
        bc_crash_info.trail_head = 0;
        bc_crash_info.trail_count = 0;
        for (int t = 0; t < BC_CRASH_TRAIL_LEN; t++) bc_crash_info.trail[t] = 0;
    }
    bc_crash_info.magic = BC_CRASH_MAGIC;

    /* Save previous label as context for the crash dump */
    for (int j = 0; j < 31; j++) bc_crash_info.prev_label[j] = bc_crash_info.label[j];
    bc_crash_info.prev_label[31] = '\0';

    bc_crash_info.checkpoint = (uint32_t)stage;

    /* Capture stack pointer via port hook (device reads `sp`; host
     * returns 0). */
    {
        extern uint32_t port_bc_crash_get_sp(void);
        uint32_t sp_val = port_bc_crash_get_sp();
        bc_crash_info.sp = sp_val;
        if (sp_val && sp_val < bc_crash_info.sp_lowest) bc_crash_info.sp_lowest = sp_val;
    }

    /* Snapshot heap usage (works on host too, returns 0 on device) */
    bc_crash_info.heap_used = (uint32_t)bc_alloc_bytes_used_peek();
    bc_crash_info.heap_capacity = (uint32_t)bc_alloc_bytes_capacity();

    /* Zero the fault registers so stale values don't mislead */
    bc_crash_info.cfsr = 0;
    bc_crash_info.hfsr = 0;
    bc_crash_info.bfar = 0;
    bc_crash_info.mmfar = 0;

    /* Push into checkpoint trail (ring buffer) */
    bc_crash_info.trail[bc_crash_info.trail_head] = (uint8_t)stage;
    bc_crash_info.trail_head = (uint8_t)((bc_crash_info.trail_head + 1) % BC_CRASH_TRAIL_LEN);
    if (bc_crash_info.trail_count < BC_CRASH_TRAIL_LEN) bc_crash_info.trail_count++;

    /* Copy label */
    int i;
    for (i = 0; i < 31 && label[i]; i++)
        bc_crash_info.label[i] = label[i];
    bc_crash_info.label[i] = '\0';

    /* Print checkpoint only when debug is enabled — otherwise the output
     * floods the small PicoCalc screen and hides program output. */
    if (bc_debug_enabled) {
        dbg_print("VMRUN[%d] %s  SP=0x%08X  heap=%u/%u\r\n", stage, label,
                  (unsigned)bc_crash_info.sp,
                  (unsigned)bc_crash_info.heap_used,
                  (unsigned)bc_crash_info.heap_capacity);
    }
}

/* Snapshot key compiler state into the crash breadcrumb.  Safe to call with
 * cs==NULL. */
void bc_crash_snapshot_cs(BCCompiler * cs) {
    if (!cs) {
        bc_crash_info.cs_code = 0;
        bc_crash_info.cs_code_len = 0;
        bc_crash_info.cs_code_capacity = 0;
        bc_crash_info.cs_linemap = 0;
        bc_crash_info.cs_linemap_count = 0;
        bc_crash_info.cs_current_line = 0;
        bc_crash_info.cs_has_error = 0;
        return;
    }
    bc_crash_info.cs_code = (uint32_t)(uintptr_t)cs->code;
    bc_crash_info.cs_code_len = (uint32_t)cs->code_len;
    bc_crash_info.cs_code_capacity = 0; /* not tracked in BCCompiler */
    bc_crash_info.cs_linemap = (uint32_t)(uintptr_t)cs->linemap;
    bc_crash_info.cs_linemap_count = (uint32_t)cs->linemap_count;
    bc_crash_info.cs_current_line = (uint32_t)cs->current_line;
    bc_crash_info.cs_has_error = (uint32_t)cs->has_error;
}

/*
 * Called from sigbus() (HardFault handler) to snapshot ARM fault registers
 * into the breadcrumb before the device resets.
 */
void bc_crash_save_fault(void) {
    extern void port_bc_crash_save_fault_regs(BCCrashInfo * info);
    port_bc_crash_save_fault_regs(&bc_crash_info);
}

/*
 * Called at boot after display init.  If the breadcrumb has valid data,
 * print the crash report and clear it.
 */
void bc_crash_dump_if_any(void) {
    if (bc_crash_info.magic != BC_CRASH_MAGIC) return;

    dbg_print("\r\n");
    dbg_print("==================================\r\n");
    dbg_print("   VM CRASH REPORT\r\n");
    dbg_print("==================================\r\n");
    dbg_print("  Last checkpoint: %d\r\n", (int)bc_crash_info.checkpoint);
    dbg_print("  Label:  %s\r\n", bc_crash_info.label);
    dbg_print("  SP:     0x%08X\r\n", (unsigned)bc_crash_info.sp);
    dbg_print("  SPlow:  0x%08X\r\n", (unsigned)bc_crash_info.sp_lowest);
    dbg_print("  Prev:   %s\r\n", bc_crash_info.prev_label);
    dbg_print("  Heap:   %u / %u\r\n",
              (unsigned)bc_crash_info.heap_used,
              (unsigned)bc_crash_info.heap_capacity);
    dbg_print("  CS.code=0x%08X len=%u line=%u err=%u\r\n",
              (unsigned)bc_crash_info.cs_code,
              (unsigned)bc_crash_info.cs_code_len,
              (unsigned)bc_crash_info.cs_current_line,
              (unsigned)bc_crash_info.cs_has_error);
    dbg_print("  CS.linemap=0x%08X cnt=%u\r\n",
              (unsigned)bc_crash_info.cs_linemap,
              (unsigned)bc_crash_info.cs_linemap_count);
    /* Print checkpoint trail (oldest -> newest) */
    dbg_print("  Trail:  ");
    {
        int n = bc_crash_info.trail_count;
        int head = bc_crash_info.trail_head;
        int start = (head - n + BC_CRASH_TRAIL_LEN) % BC_CRASH_TRAIL_LEN;
        for (int k = 0; k < n; k++) {
            int idx = (start + k) % BC_CRASH_TRAIL_LEN;
            dbg_print("%d ", (int)bc_crash_info.trail[idx]);
        }
    }
    dbg_print("\r\n");

    /* ARM CFSR/HFSR/BFAR/MMFAR decode. On host (and any port that
     * doesn't implement port_bc_crash_save_fault_regs) the four
     * registers stay 0 and the decode prints a single line of zeros
     * with no bit names — harmless. */
    {
        uint32_t cfsr = bc_crash_info.cfsr;
        dbg_print("  CFSR:   0x%08X", (unsigned)cfsr);
        if (cfsr & 0x00000001) dbg_print(" IACCVIOL");
        if (cfsr & 0x00000002) dbg_print(" DACCVIOL");
        if (cfsr & 0x00000008) dbg_print(" MUNSTKERR");
        if (cfsr & 0x00000010) dbg_print(" MSTKERR");
        if (cfsr & 0x00000080) dbg_print(" MMARVALID");
        if (cfsr & 0x00000100) dbg_print(" IBUSERR");
        if (cfsr & 0x00000200) dbg_print(" PRECISERR");
        if (cfsr & 0x00000400) dbg_print(" IMPRECISERR");
        if (cfsr & 0x00000800) dbg_print(" UNSTKERR");
        if (cfsr & 0x00001000) dbg_print(" STKERR");
        if (cfsr & 0x00008000) dbg_print(" BFARVALID");
        if (cfsr & 0x00010000) dbg_print(" UNDEFINSTR");
        if (cfsr & 0x00020000) dbg_print(" INVSTATE");
        if (cfsr & 0x00040000) dbg_print(" INVPC");
        if (cfsr & 0x00080000) dbg_print(" NOCP");
        if (cfsr & 0x01000000) dbg_print(" UNALIGNED");
        if (cfsr & 0x02000000) dbg_print(" DIVBYZERO");
        dbg_print("\r\n");

        dbg_print("  HFSR:   0x%08X", (unsigned)bc_crash_info.hfsr);
        if (bc_crash_info.hfsr & 0x40000000) dbg_print(" FORCED");
        if (bc_crash_info.hfsr & 0x00000002) dbg_print(" VECTTBL");
        dbg_print("\r\n");

        if (cfsr & 0x00008000) /* BFARVALID */
            dbg_print("  BFAR:   0x%08X  <-- faulting address\r\n",
                      (unsigned)bc_crash_info.bfar);
        if (cfsr & 0x00000080) /* MMARVALID */
            dbg_print("  MMFAR:  0x%08X  <-- faulting address\r\n",
                      (unsigned)bc_crash_info.mmfar);
    }

    dbg_print("==================================\r\n\r\n");

    /* Clear so we don't repeat on next boot */
    bc_crash_info.magic = 0;
}

/*
 * Explicitly clear the breadcrumb (called on successful VM completion).
 */
void bc_crash_clear(void) {
    bc_crash_info.magic = 0;
}
