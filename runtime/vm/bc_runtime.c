/*
 * bc_runtime.c - VM command entrypoints and host test hooks.
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bytecode.h"
#include "bc_alloc.h"
#include "bc_run_diag.h"
#include "bc_compile_option.h"
#include "bc_source.h"
#include "vm_device_support.h"
#include "MMBasic.h"
#include "Commands.h" /* llist */
#include "FileIO.h"   /* hal_fds[], BasicFileOpen, FileGetChar, FileEOF, FileClose, FindFreeFileNbr */
#include "hal/hal_filesystem.h"
#include "vm_sys_file.h"
/* vm_device_support.h (above) pulls in Hardware_Includes.h transitively
 * — that gives us FA_READ, EDIT_BUFFER_SIZE, and GetMemory/FreeMemory. */

/* Last-failed-alloc diagnostics, defined in Memory.c (device) or
 * bc_alloc.c (host).  Used to enrich OOM error messages. */
extern unsigned int bc_alloc_fail_size;
extern unsigned int bc_alloc_fail_pages;
extern unsigned int bc_alloc_fail_used;
extern unsigned int bc_alloc_fail_free;
extern unsigned int bc_alloc_fail_longest;
extern unsigned int bc_alloc_fail_total;
#include "vm_sys_graphics.h"

#define VMRUN_DBG(s) ((void)0)
#define VMRUN_DBGF(fmt...) ((void)0)

/* Runtime diagnostic state. Populated per VM stage by
 * bc_run_diag_note_* and dumped by bc_run_diag_dump when the VM
 * reports a fatal runtime error (NEM[vm:...]). Kept unconditional so
 * bc_runtime.c's stage-transition calls don't need target gates —
 * host writes the struct fields too (they just go unread; host
 * doesn't call bc_run_diag_dump). */
typedef struct {
    unsigned before_clear_used, before_clear_free, before_clear_contig;
    unsigned after_clear_used, after_clear_free, after_clear_contig;
    unsigned after_vm_reset_old_used, after_vm_reset_old_free, after_vm_reset_old_contig;
    unsigned after_vm_reset_vm_used, after_vm_reset_c_used, after_vm_reset_c_free, after_vm_reset_cap;
    char load_fs;
    unsigned load_size, load_old_free, load_cfree;
    unsigned source_need, source_cfree, source_cap;
    BCRunVmStage vm_stage;
    unsigned vm_used, vm_hw, vm_c_used, vm_c_free, vm_r_lim, vm_cap;
} BCRunDiagState;

static BCRunDiagState g_run_diag;

static const char * bc_run_vm_stage_name(BCRunVmStage stage) {
    switch (stage) {
    case BC_RUN_VM_ENTRY:
        return "entry";
    case BC_RUN_VM_COMPILER_ALLOC_FAIL:
        return "compiler_alloc_fail";
    case BC_RUN_VM_COMPILER_ALLOC_OK:
        return "compiler_alloc_ok";
    case BC_RUN_VM_COMPILE_OK:
        return "compile_ok";
    case BC_RUN_VM_COMPACT_FAIL:
        return "compact_fail";
    case BC_RUN_VM_COMPACT_OK:
        return "compact_ok";
    case BC_RUN_VM_COMPILE_RELEASED:
        return "compile_released";
    case BC_RUN_VM_RUNTIME_ALLOC_FAIL:
        return "runtime_alloc_fail";
    case BC_RUN_VM_RUNTIME_ALLOC_OK:
        return "runtime_alloc_ok";
    default:
        return "none";
    }
}

void bc_run_diag_reset(void) {
    memset(&g_run_diag, 0, sizeof(g_run_diag));
}

void bc_run_diag_note_before_clear(unsigned old_used, unsigned old_free, unsigned old_contig) {
    g_run_diag.before_clear_used = old_used;
    g_run_diag.before_clear_free = old_free;
    g_run_diag.before_clear_contig = old_contig;
}

void bc_run_diag_note_after_clear(unsigned old_used, unsigned old_free, unsigned old_contig) {
    g_run_diag.after_clear_used = old_used;
    g_run_diag.after_clear_free = old_free;
    g_run_diag.after_clear_contig = old_contig;
}

void bc_run_diag_note_after_vm_reset(unsigned old_used, unsigned old_free, unsigned old_contig,
                                     unsigned vm_used, unsigned c_used, unsigned c_free, unsigned cap) {
    g_run_diag.after_vm_reset_old_used = old_used;
    g_run_diag.after_vm_reset_old_free = old_free;
    g_run_diag.after_vm_reset_old_contig = old_contig;
    g_run_diag.after_vm_reset_vm_used = vm_used;
    g_run_diag.after_vm_reset_c_used = c_used;
    g_run_diag.after_vm_reset_c_free = c_free;
    g_run_diag.after_vm_reset_cap = cap;
}

void bc_run_diag_note_load(char fs, unsigned size, unsigned old_free, unsigned vm_cfree) {
    g_run_diag.load_fs = fs;
    g_run_diag.load_size = size;
    g_run_diag.load_old_free = old_free;
    g_run_diag.load_cfree = vm_cfree;
}

void bc_run_diag_note_source_alloc_fail(unsigned need, unsigned cfree, unsigned cap) {
    g_run_diag.source_need = need;
    g_run_diag.source_cfree = cfree;
    g_run_diag.source_cap = cap;
}

void bc_run_diag_note_vm_stage(BCRunVmStage stage, unsigned vm_used, unsigned vm_hw,
                               unsigned c_used, unsigned c_free, unsigned r_lim, unsigned cap) {
    g_run_diag.vm_stage = stage;
    g_run_diag.vm_used = vm_used;
    g_run_diag.vm_hw = vm_hw;
    g_run_diag.vm_c_used = c_used;
    g_run_diag.vm_c_free = c_free;
    g_run_diag.vm_r_lim = r_lim;
    g_run_diag.vm_cap = cap;
}

void bc_run_diag_dump(const char * reason) {
    char b[160];
    MMPrintString("\r\n");
    snprintf(b, sizeof(b), "RUNMEM fail=%s vmstage=%s\r\n",
             reason ? reason : "unknown",
             bc_run_vm_stage_name(g_run_diag.vm_stage));
    MMPrintString(b);
    snprintf(b, sizeof(b), "bc old u=%u f=%u c=%u\r\n",
             g_run_diag.before_clear_used, g_run_diag.before_clear_free, g_run_diag.before_clear_contig);
    MMPrintString(b);
    snprintf(b, sizeof(b), "ac old u=%u f=%u c=%u\r\n",
             g_run_diag.after_clear_used, g_run_diag.after_clear_free, g_run_diag.after_clear_contig);
    MMPrintString(b);
    snprintf(b, sizeof(b), "vr old u=%u f=%u c=%u vm u=%u cu=%u cf=%u cap=%u\r\n",
             g_run_diag.after_vm_reset_old_used, g_run_diag.after_vm_reset_old_free, g_run_diag.after_vm_reset_old_contig,
             g_run_diag.after_vm_reset_vm_used, g_run_diag.after_vm_reset_c_used,
             g_run_diag.after_vm_reset_c_free, g_run_diag.after_vm_reset_cap);
    MMPrintString(b);
    snprintf(b, sizeof(b), "ld fs=%c sz=%u oldf=%u cf=%u\r\n",
             g_run_diag.load_fs ? g_run_diag.load_fs : '?',
             g_run_diag.load_size, g_run_diag.load_old_free, g_run_diag.load_cfree);
    MMPrintString(b);
    snprintf(b, sizeof(b), "vm u=%u hw=%u cu=%u cf=%u rl=%u cap=%u\r\n",
             g_run_diag.vm_used, g_run_diag.vm_hw, g_run_diag.vm_c_used,
             g_run_diag.vm_c_free, g_run_diag.vm_r_lim, g_run_diag.vm_cap);
    MMPrintString(b);
    if (g_run_diag.source_need) {
        snprintf(b, sizeof(b), "src need=%u cf=%u cap=%u\r\n",
                 g_run_diag.source_need, g_run_diag.source_cfree, g_run_diag.source_cap);
        MMPrintString(b);
    }
}

/*
 * Compiles raw BASIC source directly to bytecode and executes it on the VM.
 * This is the VM-owned frontend path; it must not depend on legacy tokenised
 * ProgMemory or interpreter command/function dispatch.  The caller owns the
 * On PicoCalc RP2350 the legacy file loader and the VM share the same allocator
 * boundary, so this path must free only its own allocations and must not reset
 * the heap wholesale.
 */
int bc_run_source_string_ex(const char * source, const char * source_name, int is_immediate);

/* Free the source buffer between compile and runtime-table allocation.
 * Each port must provide exactly one strong definition. Heap-tight
 * device ports usually BC_FREE the source buffer; host ports keep it
 * because their test harness may own malloc-backed source memory. */
void port_bc_runtime_free_source(const char ** source);
#define bc_release_source(p) port_bc_runtime_free_source(p)

/* FRUN / RUN load their source through BasicFileOpen + FileGetChar
 * (interpreter side) or vm_sys_file_* (VM side). Both ultimately route
 * through hal_fs_*, so any port with a real HAL gets file I/O for free
 * here — no per-port indirection. */

/* bc_run_core flags */
#define BC_RUN_IMMEDIATE 0x1 /* one REPL line: no program, no bridge copy */
#define BC_RUN_PROGRAM 0x2   /* RUN / bare FRUN: ProgMemory and subfun[] are already \
                              * prepared; `source` is a BC_ALLOC'd listing of them \
                              * that bc_run_core frees */
#define BC_RUN_COMPILED 0x8  /* RUN under OPTION COMPILE: RUN's caller takes its \
                              * RUN and CHAIN requests, not FRUN */

/* What MM.INFO(COMPILE) reports about the program run last. */
typedef enum {
    BC_COMPILE_STATUS_NONE,
    BC_COMPILE_STATUS_OFF,
    BC_COMPILE_STATUS_VM,
    BC_COMPILE_STATUS_TEXT,
} BCCompileStatus;

static uint8_t g_compile_status = BC_COMPILE_STATUS_NONE;
static int g_compile_line;                          /* > 0: the reason is a compile error, or the first bridge, on this line */
static char g_compile_reason[40];                   /* kept short: every device build carries it */
static uint16_t g_compile_stmts, g_compile_bridged; /* statements compiled, and bridged, on the VM */

/* src into dst (len bytes), cut short to fit */
static void bc_copy_cut(char * dst, size_t len, const char * src) {
    size_t n = strlen(src);
    if (n >= len) n = len - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

static void bc_compile_status_set(BCCompileStatus status, const char * reason) {
    g_compile_status = (uint8_t)status;
    bc_copy_cut(g_compile_reason, sizeof(g_compile_reason), reason ? reason : "");
}

/* A failure before the program starts. FRUN (fail == NULL) raises it as an
 * error; RUN under OPTION COMPILE records it and runs the program on the
 * interpreter instead. */
static int bc_run_fail(char * fail, size_t fail_len, const char * msg) {
    if (!fail) error("$", msg);
    bc_copy_cut(fail, fail_len, msg);
    return -1;
}

static void bc_run_drop_source(const char ** source, int from_program) {
    if (from_program) {
        if (*source) BC_FREE((void *)*source);
        *source = NULL;
    } else {
        bc_release_source(source);
    }
}

static void bc_run_format_nem(char * msg, size_t len, const char * stage) {
    snprintf(msg, len, "NEM[vm:%s] want=%d pg=%d used=%d/%d free=%d run=%d", stage,
             (int)bc_alloc_fail_size, (int)bc_alloc_fail_pages,
             (int)bc_alloc_fail_used, (int)bc_alloc_fail_total,
             (int)bc_alloc_fail_free, (int)bc_alloc_fail_longest);
}

/* Set when the last bc_run_core execution ended in an error. */
static volatile int g_run_errored = 0;

/* A VM run: what it needs to go on after a stop, and to be freed. */
typedef struct {
    BCCompiler * cs;
    BCVMState * vm;
    unsigned char * prog_memory; /* ProgMemory while it runs: FRUN of a file's tokenised copy */
    char * name;                 /* FRUN: the file ("" the program in memory), for a bare RUN */
    int flags;                   /* bc_run_core's */
} BCRun;

/* The program an error or a break stopped, kept for CONTINUE. Its memory
 * is on the heap, so clearing the heap forgets it (bc_run_forget_stopped).
 * While it waits, ContinuePoint is bc_continue_point. */
static BCRun g_stopped;
static unsigned char bc_continue_point[2] = {0, 0};
static unsigned char bc_no_continue[2] = {0, 0}; /* a stop CONTINUE cannot go on from */

/* RUN or CHAIN while the VM runs: the file, then the command line
 * arguments, on the heap until whoever started the VM takes them. */
static int g_request_kind;
static char * g_request;
static int g_vm_depth; /* VM runs in progress */

/* The VM running a program whose lines are in ProgMemory (RUN, FRUN, and
 * FRUN of a file, whose lines are in the bridge's tokenised copy), for
 * bc_vm_error_line_ptr. */
static BCVMState * g_program_vm;
static BCVMState * active_vm; // includes VM runs without a tokenised program

int bc_variable_in_use(const void * data, size_t bytes) {
    BCVMState * vm = active_vm ? active_vm : g_stopped.vm;
    if (!vm) return 0;
    uintptr_t start = (uintptr_t)data;
    for (int i = 0; i < vm->locals_top; i++) {
        BCValue * ref = vm->local_ref_val[i];
        if (ref && ((uintptr_t)ref - start < bytes ||
                    (vm->local_types[i] == T_STR && (uintptr_t)ref->s - start < bytes))) return 1;
        if (vm->local_array_is_alias[i] && (uintptr_t)vm->local_arrays[i].data - start < bytes) return 1;
    }
    for (int i = 0; i < vm->fsp; i++) {
        BCForEntry * loop = &vm->for_stack[i];
        if (!loop->is_local && (uintptr_t)vm->gref[loop->var_slot] - start < bytes) return 1;
    }
    return 0;
}

/* Steps p to the next line start (T_NEWLINE) in ProgMemory, or returns NULL
 * at the end of the program. The walk CountLines makes: line n starts at the
 * n-th T_NEWLINE, which is also the n-th line of the listing the VM compiled. */
static unsigned char * bc_next_program_line(unsigned char * p) {
    while (!(*p == 0xff || (p[0] == 0 && p[1] == 0))) {
        if (*p == T_NEWLINE) return p;
        if (*p == T_LINENBR)
            p += 3;
        else if (*p == T_LABEL)
            p += p[1] + 2;
        else
            p++;
    }
    return NULL;
}

/* The line of the program in ProgMemory a compile error is on, for FRUN's
 * error, once */
static unsigned int g_compile_error_line;

unsigned char * bc_vm_error_line_ptr(void) {
    unsigned int want = g_compile_error_line, line = 0;
    g_compile_error_line = 0;
    if (want == 0) {
        if (!g_program_vm || g_program_vm->current_line == 0) return NULL;
        want = g_program_vm->current_line;
    }
    for (unsigned char * p = bc_next_program_line(ProgMemory); p; p = bc_next_program_line(p + 1))
        if (++line == want) return p;
    return NULL;
}

extern unsigned char * TraceBuff[TRACE_BUFF_SIZE];
extern int TraceBuffIndex;
_Static_assert(BC_TRACE_RING == TRACE_BUFF_SIZE, "the VM trace ring mirrors TraceBuff");

void bc_vm_trace_publish(void) {
    BCVMState * vm = g_program_vm;
    if (!vm) return;
    /* Oldest first, as the interpreter fills TraceBuff. */
    uint16_t lines[BC_TRACE_RING];
    int n = 0;
    for (int k = 0; k < BC_TRACE_RING; k++) {
        uint16_t line = vm->trace_ring[(vm->trace_idx + k) & (BC_TRACE_RING - 1)];
        if (line) lines[n++] = line;
    }
    for (int k = 0; k < TRACE_BUFF_SIZE; k++) TraceBuff[k] = NULL;
    unsigned int line = 0;
    for (unsigned char * p = bc_next_program_line(ProgMemory); p; p = bc_next_program_line(p + 1)) {
        line++;
        for (int k = 0; k < n; k++)
            if (lines[k] == line) TraceBuff[k] = p;
    }
    TraceBuffIndex = n % TRACE_BUFF_SIZE;
}

void bc_vm_trace_print(unsigned line) {
    char buf[16];
    snprintf(buf, sizeof(buf), "[%u]", line);
    MMPrintString(buf);
    uSec(1000);
}

/* Compiles `source` and runs it on the VM. Returns -1 when the program
 * could not be started (only with `fail`, which then holds the reason),
 * otherwise whether the source buffer was released. */
static int bc_run_execute(BCRun * r);
static void bc_run_finish(BCRun * r, int stopped);

static int bc_run_core(const char * source, const char * source_name, int flags, char * name,
                       char * fail, size_t fail_len) {
    char msg[192];
    int err;
    const int is_immediate = (flags & BC_RUN_IMMEDIATE) != 0;
    const int from_program = (flags & BC_RUN_PROGRAM) != 0;
    const int bridge_copy = !is_immediate && !from_program;
    volatile int source_released = 0;
    g_run_errored = 0;
    if (!is_immediate) {
        bc_fastgfx_reset();
        vm_sys_file_reset();
        vm_sys_graphics_reset();
    }
    bc_crash_checkpoint(BC_CK_VM_ENTRY, "source entry");
    VMRUN_DBG("VM: entry\r\n");
    bc_run_diag_note_vm_stage(BC_RUN_VM_ENTRY,
                              (unsigned)bc_alloc_bytes_used_peek(),
                              (unsigned)bc_alloc_bytes_high_water_peek(),
                              (unsigned)bc_compile_bytes_used(),
                              (unsigned)bc_compile_bytes_free(),
                              (unsigned)bc_runtime_bytes_limit(),
                              (unsigned)bc_alloc_bytes_capacity());

    bc_crash_checkpoint(BC_CK_VM_ALLOC_CS, "alloc BCCompiler");
    BCCompiler * cs = (BCCompiler *)BC_ALLOC(sizeof(BCCompiler));
    bc_crash_checkpoint(BC_CK_VM_ALLOC_VM, "alloc BCVMState");
    BCVMState * vm = (BCVMState *)BC_ALLOC(sizeof(BCVMState));
    if (!cs || !vm) {
        if (cs) BC_FREE(cs);
        if (vm) BC_FREE(vm);
        bc_alloc_reset();
        if (from_program) bc_run_drop_source(&source, from_program);
        snprintf(msg, sizeof(msg), "NEM[vm:structs] cs=%d vm=%d want=%d pg=%d used=%d/%d free=%d run=%d",
                 (int)sizeof(BCCompiler), (int)sizeof(BCVMState),
                 (int)bc_alloc_fail_size, (int)bc_alloc_fail_pages,
                 (int)bc_alloc_fail_used, (int)bc_alloc_fail_total,
                 (int)bc_alloc_fail_free, (int)bc_alloc_fail_longest);
        return bc_run_fail(fail, fail_len, msg);
    }
    memset(cs, 0, sizeof(BCCompiler));
    memset(vm, 0, sizeof(BCVMState));

    bc_crash_checkpoint(BC_CK_VM_COMP_ALLOC, "bc_compiler_alloc");
    if (bc_compiler_alloc(cs) != 0) {
        VMRUN_DBG("VM: compiler alloc failed\r\n");
        bc_run_diag_note_vm_stage(BC_RUN_VM_COMPILER_ALLOC_FAIL,
                                  (unsigned)bc_alloc_bytes_used_peek(),
                                  (unsigned)bc_alloc_bytes_high_water_peek(),
                                  (unsigned)bc_compile_bytes_used(),
                                  (unsigned)bc_compile_bytes_free(),
                                  (unsigned)bc_runtime_bytes_limit(),
                                  (unsigned)bc_alloc_bytes_capacity());
        if (!fail) bc_run_diag_dump("vm compiler alloc");
        if (bc_compile_owns(source)) {
            bc_compile_release_all();
            source = NULL;
        } else if (bc_alloc_owns(source)) {
            BC_FREE((void *)source);
            source = NULL;
        }
        bc_run_drop_source(&source, from_program);
        BC_FREE(cs);
        BC_FREE(vm);
        bc_run_format_nem(msg, sizeof(msg), "comptbl");
        return bc_run_fail(fail, fail_len, msg);
    }
    VMRUN_DBG("VM: compiler alloc ok\r\n");
    bc_run_diag_note_vm_stage(BC_RUN_VM_COMPILER_ALLOC_OK,
                              (unsigned)bc_alloc_bytes_used_peek(),
                              (unsigned)bc_alloc_bytes_high_water_peek(),
                              (unsigned)bc_compile_bytes_used(),
                              (unsigned)bc_compile_bytes_free(),
                              (unsigned)bc_runtime_bytes_limit(),
                              (unsigned)bc_alloc_bytes_capacity());

    bc_compiler_init(cs);
    cs->shadow = !is_immediate && Option.Compile == OPTION_COMPILE_SHADOW;

    /* bc_bridge_prepare_subfun is called AFTER compact (below), at the
     * lowest-pressure moment in the FRUN pipeline — compile-only arrays
     * have been freed, runtime arrays shrunk, and the peak 20 KB of
     * compile metadata has dropped to ~5 KB. On a 128 KB heap this is
     * the only ordering where the ~src_len bridge buffer reliably
     * finds contiguous space. Deferring the sub table also means
     * ExecuteProgram's label walker (called via findlabel during a
     * bridged TILEMAP CREATE / RESTORE / GOTO) sees a fully tokenised
     * buffer populated with all main-program labels. */

    bc_crash_checkpoint(BC_CK_VM_COMPILE, "bc_compile_source");
    err = bc_compile_source(cs, source, source_name);
    if (err) {
        if (fail) {
            g_compile_line = cs->error_line;
            snprintf(msg, sizeof(msg), "%s", cs->error_msg);
        } else if (from_program) {
            /* reported as the interpreter reports an error, on its line */
            g_compile_error_line = cs->error_line;
            snprintf(msg, sizeof(msg), "%s", cs->error_msg);
        } else
            snprintf(msg, sizeof(msg), "Line %d: %.100s", cs->error_line, cs->error_msg);
        bc_compiler_free(cs);
        if (bc_compile_owns(source)) {
            bc_compile_release_all();
            source = NULL;
        } else if (bc_alloc_owns(source)) {
            BC_FREE((void *)source);
            source = NULL;
        }
        bc_run_drop_source(&source, from_program);
        BC_FREE(cs);
        BC_FREE(vm);
        if (bridge_copy) bc_bridge_release_subfun_buffer();
        return bc_run_fail(fail, fail_len, msg);
    }
    VMRUN_DBGF("VM: compile ok code=%u const=%u slots=%u subs=%u data=%u meta=%u\r\n",
               (unsigned)cs->code_len, (unsigned)cs->const_count, (unsigned)cs->slot_count,
               (unsigned)cs->subfun_count, (unsigned)cs->data_count, (unsigned)cs->local_meta_count);
    /* host's --vm-disasm sets bc_debug_enabled and the hook */
    if (bc_debug_enabled && bc_debug_hooks && bc_debug_hooks->disasm)
        bc_debug_hooks->disasm(cs);
    bc_run_diag_note_vm_stage(BC_RUN_VM_COMPILE_OK,
                              (unsigned)bc_alloc_bytes_used_peek(),
                              (unsigned)bc_alloc_bytes_high_water_peek(),
                              (unsigned)bc_compile_bytes_used(),
                              (unsigned)bc_compile_bytes_free(),
                              (unsigned)bc_runtime_bytes_limit(),
                              (unsigned)bc_alloc_bytes_capacity());

    /* Source kept alive through compact + bc_bridge_prepare_subfun
     * below. Freed afterwards (device catch-all) so the bridge buffer
     * alloc gets maximum contiguous headroom. */

    if (bc_compiler_compact(cs) != 0) {
        VMRUN_DBG("VM: compact failed\r\n");
        bc_run_diag_note_vm_stage(BC_RUN_VM_COMPACT_FAIL,
                                  (unsigned)bc_alloc_bytes_used_peek(),
                                  (unsigned)bc_alloc_bytes_high_water_peek(),
                                  (unsigned)bc_compile_bytes_used(),
                                  (unsigned)bc_compile_bytes_free(),
                                  (unsigned)bc_runtime_bytes_limit(),
                                  (unsigned)bc_alloc_bytes_capacity());
        if (!fail) bc_run_diag_dump("vm compact");
        bc_compiler_free(cs);
        bc_compile_release_all();
        bc_run_drop_source(&source, from_program);
        BC_FREE(cs);
        BC_FREE(vm);
        if (bridge_copy) bc_bridge_release_subfun_buffer();
        bc_run_format_nem(msg, sizeof(msg), "compact");
        return bc_run_fail(fail, fail_len, msg);
    }
    VMRUN_DBG("VM: compact ok\r\n");
    bc_run_diag_note_vm_stage(BC_RUN_VM_COMPACT_OK,
                              (unsigned)bc_alloc_bytes_used_peek(),
                              (unsigned)bc_alloc_bytes_high_water_peek(),
                              (unsigned)bc_compile_bytes_used(),
                              (unsigned)bc_compile_bytes_free(),
                              (unsigned)bc_runtime_bytes_limit(),
                              (unsigned)bc_alloc_bytes_capacity());
    bc_compile_release_all();
    bc_run_diag_note_vm_stage(BC_RUN_VM_COMPILE_RELEASED,
                              (unsigned)bc_alloc_bytes_used_peek(),
                              (unsigned)bc_alloc_bytes_high_water_peek(),
                              (unsigned)bc_compile_bytes_used(),
                              (unsigned)bc_compile_bytes_free(),
                              (unsigned)bc_runtime_bytes_limit(),
                              (unsigned)bc_alloc_bytes_capacity());

    /* Prepare the bridge subfun buffer NOW — compile-only arrays have
     * been freed, runtime arrays shrunk, so the ~src_len buffer lands
     * in the loosest heap state we can arrange. Skipped in immediate
     * mode — single-line REPL entries can't define SUBs — and for RUN,
     * where PrepareProgram has already pointed subfun[] into ProgMemory. */
    if (bridge_copy) {
        if (bc_bridge_prepare_subfun(source) < 0) {
            bc_compiler_free(cs);
            BC_FREE(cs);
            BC_FREE(vm);
            bc_release_source(&source);
            error("FRUN: out of memory (bridge sub table)");
            return 0;
        }
    }

    /* Source no longer needed on device — free before VM runtime tables
     * allocate. Host leaves FRUN source to the caller (existing contract). */
    bc_run_drop_source(&source, from_program);
    source_released = (source == NULL);

    bc_crash_checkpoint(BC_CK_VM_ALLOC, "bc_vm_alloc");
    if (bc_vm_alloc(vm) != 0) {
        VMRUN_DBG("VM: runtime alloc failed\r\n");
        bc_run_diag_note_vm_stage(BC_RUN_VM_RUNTIME_ALLOC_FAIL,
                                  (unsigned)bc_alloc_bytes_used_peek(),
                                  (unsigned)bc_alloc_bytes_high_water_peek(),
                                  (unsigned)bc_compile_bytes_used(),
                                  (unsigned)bc_compile_bytes_free(),
                                  (unsigned)bc_runtime_bytes_limit(),
                                  (unsigned)bc_alloc_bytes_capacity());
        if (!fail) bc_run_diag_dump("vm runtime alloc");
        bc_compiler_free(cs);
        bc_compile_release_all();
        BC_FREE(cs);
        BC_FREE(vm);
        if (bridge_copy) bc_bridge_release_subfun_buffer();
        bc_run_format_nem(msg, sizeof(msg), "runtime");
        if (bc_run_fail(fail, fail_len, msg) < 0) return -1;
        return source_released;
    }
    VMRUN_DBG("VM: runtime alloc ok\r\n");
    bc_run_diag_note_vm_stage(BC_RUN_VM_RUNTIME_ALLOC_OK,
                              (unsigned)bc_alloc_bytes_used_peek(),
                              (unsigned)bc_alloc_bytes_high_water_peek(),
                              (unsigned)bc_compile_bytes_used(),
                              (unsigned)bc_compile_bytes_free(),
                              (unsigned)bc_runtime_bytes_limit(),
                              (unsigned)bc_alloc_bytes_capacity());

    bc_crash_checkpoint(BC_CK_VM_INIT, "bc_vm_init");
    bc_vm_init(vm, cs);
    bc_bridge_reset_sync();
    VMRUN_DBG("VM: execute\r\n");
    if (!is_immediate) {
        bc_compile_status_set(BC_COMPILE_STATUS_VM, cs->bridge_why);
        g_compile_line = cs->bridge_line;
        g_compile_stmts = cs->stmt_count;
        g_compile_bridged = cs->stmt_bridged;
    }

    BCRun run;
    memset(&run, 0, sizeof(run));
    run.cs = cs;
    run.vm = vm;
    run.name = name;
    run.flags = flags;
    /* Point ProgMemory at the bridge's tokenised program buffer for the
     * duration of the VM run. Bridged interpreter commands that scan
     * the program — findlabel (TILEMAP CREATE / READ via label / RESTORE
     * label / ON … GOTO label / …), findline, ListProgram via FLASH LIST
     * — all walk ProgMemory by convention. Without this swap they see
     * whatever ProgMemory pointed at before FRUN (REPL: empty), which is
     * how `Cannot find label` surfaces in bridged TILEMAP CREATE under
     * FRUN. Skip the swap in immediate mode (no source program) and for
     * RUN (ProgMemory already holds the program). */
    if (bridge_copy) run.prog_memory = bc_bridge_get_prog_buf();

    bc_crash_checkpoint(BC_CK_VM_EXECUTE, "bc_vm_execute");
    int stopped = bc_run_execute(&run);
    g_run_errored = stopped;
    bc_crash_checkpoint(BC_CK_VM_CLEANUP, "vm_execute returned");
    VMRUN_DBG("VM: returned\r\n");
    bc_run_finish(&run, stopped);
    return source_released;
}

/* Runs r's VM from where it stands until its program ends, stops on an
 * error or a break, or leaves for a RUN or CHAIN. Returns 1 when it
 * stopped. Its variables are the interpreter's: CHAIN keeps them, and
 * CONTINUE sees what was changed at the prompt. */
static int bc_run_execute(BCRun * r) {
    BCVMState * vm = r->vm;
    const int from_program = (r->flags & BC_RUN_PROGRAM) != 0;
    jmp_buf saved_mark;
    jmp_buf saved_err_next;
    memcpy(saved_mark, mark, sizeof(jmp_buf));
    memcpy(saved_err_next, ErrNext, sizeof(jmp_buf));
    unsigned char * saved_prog_memory = ProgMemory;
    unsigned char * saved_current_line = CurrentLinePtr;
    unsigned char * saved_nextstmt = nextstmt;
    const int saved_local_index = g_LocalIndex;
    const int saved_exec_depth = ExecDepth;
    volatile int stopped = 0, unwound = 0;

    if (r->prog_memory) ProgMemory = r->prog_memory;
    BCVMState * saved_program_vm = g_program_vm;
    g_program_vm = (from_program || (r->prog_memory && ProgMemory != saved_prog_memory)) ? vm : NULL;

    BCVMState * saved_active = active_vm;
    active_vm = vm;
    g_vm_depth++;
    if (setjmp(mark) == 0) {
        mark_armed = 1;
        bc_bridge_bind(vm);
        bc_vm_execute(vm);
    } else {
        error_in_recovery = 0;
        unwound = 1;
        stopped = (g_request == NULL);
    }
    g_vm_depth--;
    active_vm = saved_active;
    if (g_program_vm && !from_program) {
        /* FRUN of a file: its lines go with the bridge's copy of it. */
        for (int k = 0; k < TRACE_BUFF_SIZE; k++) TraceBuff[k] = NULL;
        TraceBuffIndex = 0;
    } else {
        bc_vm_trace_publish();
    }
    g_program_vm = saved_program_vm;

    ProgMemory = saved_prog_memory;
    memcpy(mark, saved_mark, sizeof(jmp_buf));
    memcpy(ErrNext, saved_err_next, sizeof(jmp_buf));
    if (unwound) {
        /* out of a bridged statement: the locals it gave the interpreter */
        ClearVars(saved_local_index + 1, true);
        ClearTempMemory();
    }
    g_LocalIndex = saved_local_index;
    ExecDepth = saved_exec_depth;
    CurrentLinePtr = saved_current_line;
    nextstmt = saved_nextstmt;
    return stopped;
}

static void bc_run_release(BCRun * r, int reset_io) {
    bc_vm_free(r->vm);
    bc_compiler_free(r->cs);
    bc_compile_release_all();
    BC_FREE(r->cs);
    BC_FREE(r->vm);
    if (!(r->flags & (BC_RUN_IMMEDIATE | BC_RUN_PROGRAM))) bc_bridge_release_subfun_buffer();
    if (reset_io) {
        vm_sys_file_reset();
        vm_sys_graphics_reset();
        bc_fastgfx_reset();
    }
    bc_crash_clear();
}

/* Frees the program kept for CONTINUE, leaving the files and the screen
 * as they are, as the interpreter's stopped program does. */
static void bc_run_release_stopped(void) {
    if (!g_stopped.vm) return;
    BCRun r = g_stopped;
    memset(&g_stopped, 0, sizeof(g_stopped));
    if (r.name) BC_FREE(r.name);
    bc_run_release(&r, 0);
}

/* Keeps a stopped run for CONTINUE. A FRUN of a file hides its SUB table
 * from the prompt meanwhile, as when it ends. */
static int bc_run_park(BCRun * r) {
    bc_run_release_stopped();
    char * name = NULL;
    if (r->name) {
        name = (char *)BC_ALLOC(strlen(r->name) + 1);
        if (!name) return 0;
        strcpy(name, r->name);
    }
    if (!(r->flags & BC_RUN_PROGRAM)) bc_bridge_hide_subfun();
    g_stopped = *r;
    g_stopped.name = name;
    return 1;
}

/* After a run of a program: its variables go to the interpreter, for the
 * prompt and for CHAIN, then it is kept for CONTINUE when it stopped, or
 * freed. A stop leaves nextstmt where the prompt takes ContinuePoint from. */
static void bc_run_finish(BCRun * r, int stopped) {
    if (!(r->flags & BC_RUN_IMMEDIATE)) {
        bc_bridge_publish(r->vm);
        if (stopped) {
            if (bc_run_park(r)) {
                nextstmt = bc_continue_point;
                return;
            }
            nextstmt = bc_no_continue;
        }
    }
    bc_run_release(r, 1);
}

void bc_run_forget_stopped(void) {
    memset(&g_stopped, 0, sizeof(g_stopped));
    g_request = NULL;
    g_request_kind = 0;
    bc_bridge_forget_subfun_buffer();
}

int bc_vm_running(void) {
    return g_vm_depth > 0;
}

void bc_run_request(int kind, const char * file, const char * args) {
    size_t flen = strlen(file), alen = strlen(args);
    char * req = (char *)GetMemory((int)(flen + alen + 2));
    memcpy(req, file, flen + 1);
    memcpy(req + flen + 1, args, alen + 1);
    g_request = req;
    g_request_kind = kind;
    /* The bridged statement making the request ends here without error: an
     * error in the run it starts is not this statement's. */
    extern int bc_bridge_last_vm_line;
    bc_bridge_last_vm_line = 0;
    longjmp(mark, 1);
}

int bc_run_take_request(char * buf, int * args_at) {
    if (!g_request) return 0;
    const int kind = g_request_kind;
    const char * file = g_request;
    const char * args = g_request + strlen(file) + 1;
    snprintf(buf, MAXSTRLEN + 1, "\"%s\",%s", file, args);
    *args_at = (int)strlen(file) + 3;
    FreeMemory((unsigned char *)g_request);
    g_request = NULL;
    g_request_kind = 0;
    return kind;
}

static void bc_frun_requests(char * name);

int bc_run_continue(void) {
    if (!g_stopped.vm || ContinuePoint != bc_continue_point) return 0;
    BCRun r = g_stopped;
    memset(&g_stopped, 0, sizeof(g_stopped));
    ContinuePoint = NULL;
    char name[STRINGSIZE];
    name[0] = 0;
    if (r.name) {
        snprintf(name, sizeof(name), "%s", r.name);
        BC_FREE(r.name);
        r.name = name;
    }
    if (!(r.flags & BC_RUN_PROGRAM)) bc_bridge_show_subfun();
    bc_vm_prepare_continue(r.vm);
    const int stopped = bc_run_execute(&r);
    g_run_errored = stopped;
    bc_run_finish(&r, stopped);
    if (stopped) longjmp(mark, 1);
    if (!(r.flags & BC_RUN_COMPILED)) bc_frun_requests(name);
    return 1;
}

int bc_run_source_string(const char * source, const char * source_name) {
    return bc_run_source_string_ex(source, source_name, 0);
}

int bc_run_source_string_ex(const char * source, const char * source_name, int is_immediate) {
    char name[STRINGSIZE];
    snprintf(name, sizeof(name), "%s", is_immediate ? "" : source_name);
    int released = bc_run_core(source, source_name, is_immediate ? BC_RUN_IMMEDIATE : 0,
                               is_immediate ? NULL : name, NULL, 0);
    if (g_request) bc_frun_requests(name);
    return released;
}

/* Lists the program in ProgMemory as source text, one line per program
 * line, so VM line numbers match the interpreter's. Returns a BC_ALLOC'd
 * buffer, or NULL when memory is short. */
static char * bc_list_program_memory(void) {
    char * line = (char *)BC_ALLOC(STRINGSIZE * 2);
    if (!line) return NULL;
    char * text = NULL;
    size_t total = 0;
    for (int pass = 0; pass < 2; pass++) {
        size_t pos = 0;
        unsigned char * p = ProgMemory;
        while (*p == T_NEWLINE) {
            p = llist((unsigned char *)line, p);
            size_t len = strlen(line);
            if (pass) {
                memcpy(text + pos, line, len);
                text[pos + len] = '\n';
            }
            pos += len + 1;
            if (p[0] == 0 && p[1] == 0) break;
        }
        if (!pass) {
            total = pos;
            text = (char *)BC_ALLOC(total + 1);
            if (!text) break;
        } else {
            text[pos] = '\0';
        }
    }
    BC_FREE(line);
    return text;
}

/* Runs the program in ProgMemory on the VM after RUN's PrepareProgram.
 * Returns 1 when the VM ran it, 0 when the caller must interpret it:
 * OPTION COMPILE is OFF, or the program can't run on the VM yet (the
 * reason goes to MM.INFO(COMPILE)). When the VM run ends in an error, the
 * error has been reported and control returns to the prompt as it would
 * from the interpreter. */
/* Whether the program in memory holds an '!ASM block. Only the VM runs one:
 * the interpreter would stop at the first assembly line. */
static int bc_program_has_asm(void) {
    unsigned char * p = ProgMemory;
    while (*p == T_NEWLINE) {
        p++;
        if (*p == T_LINENBR) p += 3;
        skipspace(p);
        if (p[0] == T_LABEL) {
            p += p[1] + 2;
            skipspace(p);
        }
        if (strncasecmp((char *)p, "'!ASM", 5) == 0 && !isnamechar(p[5])) return 1;
        skipline(p);
    }
    return 0;
}

/* Line n (from 1) of the program in memory, or NULL past its end. The
 * compiler numbers the lines of the listing, one for each program line. */
static unsigned char * bc_program_line(int n) {
    unsigned char * p = ProgMemory;
    while (*p == T_NEWLINE) {
        if (--n == 0) return p;
        p++;
        skipline(p);
    }
    return NULL;
}

static int bc_run_program_on_vm(void);

int bc_run_compiled_program(void) {
    if (bc_run_program_on_vm()) return 1;
    if (bc_program_has_asm()) {
        if (g_compile_status == BC_COMPILE_STATUS_OFF) error("'!ASM needs OPTION COMPILE ON or FRUN");
        /* The error shows the line the compiler stopped at, as the
         * interpreter's own errors do. */
        if (g_compile_line > 0) CurrentLinePtr = bc_program_line(g_compile_line);
        error("'!ASM not compiled: $", g_compile_reason);
    }
    return 0;
}

static int bc_run_program_on_vm(void) {
    char why[112];
    g_compile_line = 0;
    if (Option.Compile != OPTION_COMPILE_ON && Option.Compile != OPTION_COMPILE_SHADOW) {
        bc_compile_status_set(BC_COMPILE_STATUS_OFF, NULL);
        return 0;
    }
    if (Option.LIBRARY_FLASH_SIZE == MAX_PROG_SIZE) {
        bc_compile_status_set(BC_COMPILE_STATUS_TEXT, "library in use");
        return 0;
    }
    char * source = bc_list_program_memory();
    if (!source) {
        bc_compile_status_set(BC_COMPILE_STATUS_TEXT, "not enough memory to compile");
        return 0;
    }
    const int flags = BC_RUN_PROGRAM | BC_RUN_COMPILED;
    if (bc_run_core(source, "RUN", flags, NULL, why, sizeof(why)) < 0) {
        bc_compile_status_set(BC_COMPILE_STATUS_TEXT,
                              strncmp(why, "NEM", 3) == 0 ? "not enough memory to compile" : why);
        return 0;
    }
    if (g_run_errored) longjmp(mark, 1);
    return 1;
}

void bc_compile_status(char * out, size_t len) {
    switch (g_compile_status) {
    case BC_COMPILE_STATUS_VM:
        if (g_compile_bridged && g_compile_stmts) {
            unsigned pct = (unsigned)(g_compile_stmts - g_compile_bridged) * 100u / g_compile_stmts;
            snprintf(out, len, "VM: %u%% compiled, line %d: %s", pct, g_compile_line, g_compile_reason);
        } else {
            snprintf(out, len, "VM");
        }
        break;
    case BC_COMPILE_STATUS_TEXT:
        if (g_compile_line > 0)
            snprintf(out, len, "TEXT: compile error at line %d: %s", g_compile_line, g_compile_reason);
        else
            snprintf(out, len, "TEXT: %s", g_compile_reason);
        break;
    case BC_COMPILE_STATUS_OFF:
        snprintf(out, len, "OFF");
        break;
    default:
        snprintf(out, len, "%s",
                 Option.Compile == OPTION_COMPILE_ON       ? "ON"
                 : Option.Compile == OPTION_COMPILE_SHADOW ? "SHADOW"
                                                           : "OFF");
        break;
    }
}

/* The statements of the program run last on the VM, and how many of them
 * hold a bridge. */
void bc_compile_coverage(int * stmts, int * bridged) {
    *stmts = g_compile_stmts;
    *bridged = g_compile_bridged;
}

int bc_compile_mminfo(unsigned char * ep) {
    if (!checkstring(ep, (unsigned char *)"COMPILE")) return 0;
    sret = GetTempMemory(STRINGSIZE);
    bc_compile_status((char *)sret, MAXSTRLEN);
    CtoM(sret);
    targ = T_STR;
    return 1;
}

/*
 * Helper: capture VM output to a buffer
 *
 * Call before bc_vm_execute to redirect PRINT output to a string buffer.
 */
void bc_vm_start_capture(BCVMState * vm, char * buf, int capacity) {
    vm->capture_buf = buf;
    vm->capture_len = 0;
    vm->capture_cap = capacity;
    if (capacity > 0) buf[0] = '\0';
}

/*
 * Helper: append to capture buffer (used by VM print operations)
 */
void bc_vm_capture_write(BCVMState * vm, const char * text, int len) {
    if (!vm->capture_buf) return;
    if (vm->capture_len + len >= vm->capture_cap) {
        len = vm->capture_cap - vm->capture_len - 1;
        if (len <= 0) return;
    }
    memcpy(vm->capture_buf + vm->capture_len, text, len);
    vm->capture_len += len;
    vm->capture_buf[vm->capture_len] = '\0';
}

void bc_vm_capture_char(BCVMState * vm, char c) {
    bc_vm_capture_write(vm, &c, 1);
}

void bc_vm_capture_string(BCVMState * vm, const char * s) {
    bc_vm_capture_write(vm, s, strlen(s));
}

/*
 * Try to compile a single line as BASIC.
 * Returns 1 if compilation succeeds, 0 if it fails.
 * Does NOT call error() -- safe to use as a probe.
 * Caller must have called bc_alloc_reset() first.
 */
int bc_try_compile_line(const char * line) {
    int err;
    BCCompiler * cs = (BCCompiler *)BC_ALLOC(sizeof(BCCompiler));
    if (!cs) return 0;
    memset(cs, 0, sizeof(BCCompiler));
    if (bc_compiler_alloc(cs) != 0) {
        bc_compiler_free(cs);
        bc_compile_release_all();
        BC_FREE(cs);
        return 0;
    }
    bc_compiler_init(cs);
    err = bc_compile_source(cs, line, "<immediate>");
    bc_compiler_free(cs);
    bc_compile_release_all();
    BC_FREE(cs);
    return err == 0;
}

/*
 * Compile and execute a single line of BASIC (immediate mode).
 * Resets the VM heap, compiles, executes, and cleans up.
 */
void bc_run_immediate(const char * line) {
    bc_alloc_reset();
    (void)bc_run_source_string_ex(line, "<immediate>", 1);
}

/*
 * Read a .bas file into a fresh GetMemory buffer through the
 * interpreter's HAL-backed file path (BasicFileOpen + FileGetChar).
 * Filters inbound bytes to printable + CR/LF/TAB so any stray high-bit
 * bytes from flaky media don't reach the tokenizer. Returns a
 * NUL-terminated source string the caller can hand to
 * bc_run_source_string and FreeMemory afterwards.
 */
static char * bc_load_source_via_hal(const char * fname_buf) {
    int fnbr = FindFreeFileNbr();
    if (!BasicFileOpen((char *)fname_buf, fnbr, FA_READ)) error("File not found");

    int fsize = (int)hal_fs_size(hal_fds[fnbr]);
    if (fsize < 0 || fsize >= EDIT_BUFFER_SIZE - 2048) {
        FileClose(fnbr);
        error("File too large");
    }

    char * source = (char *)GetMemory(fsize + 1);
    if (!source) {
        FileClose(fnbr);
        error("NEM[frun:src] want=%", fsize + 1);
    }

    char * p = source;
    while (!FileEOF(fnbr)) {
        if ((p - source) >= fsize) break;
        int c = FileGetChar(fnbr) & 0x7f;
        if (isprint(c) || c == '\r' || c == '\n' || c == '\t') {
            if (c == '\t') c = ' ';
            *p++ = (char)c;
        }
    }
    *p = '\0';
    FileClose(fnbr);
    return source;
}

/* One FRUN: the file name, or ("") the program in memory, on the VM. */
static void bc_frun_start(char * name) {
    if (!*name) {
        PrepareProgram(true);
        if (*ProgMemory != T_NEWLINE) error("No program to run");
        char * source = bc_list_program_memory();
        if (!source) error("Not enough memory");
        bc_run_core(source, "FRUN", BC_RUN_PROGRAM, name, NULL, 0);
        return;
    }
    char * source = bc_load_source_via_hal(name);
    if (!bc_run_core(source, name, 0, name, NULL, 0)) {
        FreeMemory((unsigned char *)source);
    }
}

/* The RUN or CHAIN a program FRUN ran ends with, and the ones those end
 * with: RUN starts the file it names (or name again) afresh, CHAIN keeps
 * the variables. name is updated to the file each one runs. */
static void bc_frun_requests(char * name) {
    char buf[MAXSTRLEN + 1];
    int args_at, kind;
    while ((kind = bc_run_take_request(buf, &args_at)) != 0) {
        char * args = buf + args_at;
        buf[args_at - 2] = 0; /* the file name's closing quote */
        if (buf[1]) {
            strncpy(name, buf + 1, STRINGSIZE - 5);
            name[STRINGSIZE - 5] = '\0';
            if (!strchr(name, '.')) strcat(name, ".bas");
        } else if (kind == BC_REQUEST_FRUN) {
            name[0] = '\0'; /* the program in memory */
        }
        if (kind == BC_REQUEST_CHAIN)
            do_end(false);
        else
            ClearRuntime(true);
        CtoM((unsigned char *)args);
        Mstrcpy(cmdlinebuff, (unsigned char *)args);
        bc_frun_start(name);
        if (g_run_errored) longjmp(mark, 1);
    }
}

/*
 * cmd_frun() — The FRUN command
 *
 * Loads a BASIC source file (or, with no file name, lists the program in
 * memory) and executes it via the bytecode VM.
 * Called from the interpreter prompt like any command.
 */
void cmd_frun(void) {
    skipspace(cmdline);
    unsigned char * filename = (*cmdline && *cmdline != '\'') ? getCstring(cmdline) : (unsigned char *)"";
    /* In a program the VM runs, the VM leaves it first and what started it
     * runs this one, as for RUN. */
    if (bc_vm_running()) bc_run_request(BC_REQUEST_FRUN, (const char *)filename, "");
    const int in_program = CurrentLinePtr != NULL;
    bc_frun_file((const char *)filename);
    if (in_program) {
        /* FRUN does not come back to the program it was in, as RUN does not */
        do_end(false);
        longjmp(mark, 1);
    }
}

void bc_frun_file(const char * file) {
    char name[STRINGSIZE];
    name[0] = '\0';
    if (*file) {
        strncpy(name, file, STRINGSIZE - 5);
        name[STRINGSIZE - 5] = '\0';
        if (!strchr(name, '.')) strcat(name, ".bas");
    }

    /* Match RUN's clean execution state.  FRUN compiles source through
     * the interpreter bridge, so stale prompt/program options such as
     * OPTION EXPLICIT must not leak into the next file. */
    ClearRuntime(true);
    bc_frun_start(name);
    if (g_run_errored) longjmp(mark, 1); /* to the prompt, as RUN's error does */
    bc_frun_requests(name);
}
