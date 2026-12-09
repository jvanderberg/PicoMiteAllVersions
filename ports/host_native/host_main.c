/*
 * host_main.c -- Host test driver for MMBasic interpreter + bytecode VM
 *
 * Loads a .bas file, runs it through the untouched legacy interpreter oracle
 * and the VM-owned raw-source frontend/bytecode VM, captures output from each,
 * and compares the results.
 *
 * Usage:
 *   ./mmbasic_test program.bas          Compare the interpreter oracle with the
 *                                      source VM and with RUN under OPTION COMPILE ON
 *   ./mmbasic_test program.bas --interp Run interpreter oracle only
 *   ./mmbasic_test program.bas --vm     Run raw-source VM only
 *   ./mmbasic_test program.bas --vm-source
 *                                      Alias for --vm
 *   ./mmbasic_test program.bas --run-compiled
 *                                      RUN with OPTION COMPILE ON only
 *   ./mmbasic_test program.bas --source-compare
 *                                      Alias for default compare
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <sys/stat.h>

/* Forward-declared in lieu of pulling in unistd.h. */
char * getcwd(char * buf, size_t size);
#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "bytecode.h"
#include "bc_alloc.h"
#include "bc_compile_option.h"
#include "vm_sys_pin.h"
#include "vm_sys_file.h"
#include "vm_host_fat.h"
#include "host_fs.h"
#include "runtime/runtime.h"

/* All needed externs come from Hardware_Includes.h / MMBasic.h */
extern char MMErrMsg[];
extern int MMerrno;
void host_runtime_configure(int timeout_ms, const char * screenshot_path);
void host_runtime_configure_keys(const char * keys, int delay_ms);
void host_runtime_finish(void);
int host_runtime_timed_out(void);
uint32_t host_runtime_get_pixel(int x, int y);
int host_runtime_width(void);
int host_runtime_height(void);

/* flash_progmemory is NULL on host -- we need to allocate backing storage.
 * flash_prog_buf is non-static so the simulated flash routines can write
 * through to it. */
extern const uint8_t * flash_progmemory;
/* Sized to mirror device program-flash region — MAX_PROG_SIZE for the
 * program area + same for the CFunction tail. Tracks the variant
 * config rather than the old fixed 256 KB so MEMORY output matches
 * device exactly. */
uint8_t flash_prog_buf[2 * MAX_PROG_SIZE];

static void host_memory_backing_init(void) {
    memset(flash_prog_buf, 0, sizeof(flash_prog_buf) / 2);
    memset(flash_prog_buf + sizeof(flash_prog_buf) / 2, 0xFF,
           sizeof(flash_prog_buf) / 2);
    flash_progmemory = flash_prog_buf;
}

static const mm_runtime_adapter host_boot_adapter = {
    .name = "host_native",
    .memory_backing_init = host_memory_backing_init,
};

/* Output capture buffer */
#define CAPTURE_SIZE (64 * 1024)
static char interp_output[CAPTURE_SIZE];
static char vm_output[CAPTURE_SIZE];
static char compiled_output[CAPTURE_SIZE];
static char shadow_output[CAPTURE_SIZE];

/* A program the loader refuses (a line over 255 characters): the error it
 * printed, reported by the interpreter and compiled-RUN legs as their run. */
static int g_load_failed;
static char load_output[CAPTURE_SIZE];
static char * capture_buf = NULL;
static char * capture_ptr = NULL;
static int capture_remaining = 0;

/* Hook into MMPrintString to capture output */
static int capturing = 0;

typedef struct {
    int x;
    int y;
    uint32_t rgb;
} PixelAssert;

typedef struct {
    int width;
    int height;
    uint32_t * pixels;
} FramebufferSnapshot;

#define MAX_PIXEL_ASSERTS 64

/* We override MMPrintString etc in host_stubs.c, so we need a way
 * to redirect output.  We'll use a global function pointer. */
void (*host_output_hook)(const char * text, int len) = NULL;

void host_capture_hook(const char * text, int len) {
    if (len > capture_remaining) len = capture_remaining;
    if (len > 0) {
        memcpy(capture_ptr, text, len);
        capture_ptr += len;
        capture_remaining -= len;
    }
}

static void strip_ansi_sequences(char * buf) {
    char * src = buf;
    char * dst = buf;

    while (*src) {
        if ((unsigned char)src[0] == 0x1B && src[1] == '[') {
            src += 2;
            while (*src && ((*src >= '0' && *src <= '9') || *src == ';' || *src == '?')) {
                src++;
            }
            if (*src) src++;
            continue;
        }
        *dst++ = *src++;
    }
    *dst = '\0';
}

static void start_capture(char * buf, int size) {
    capture_buf = buf;
    capture_ptr = buf;
    capture_remaining = size - 1; /* leave room for null terminator */
    buf[0] = '\0';
    /* Each run starts at the left margin. MMCharPos is global state shared by
     * the interpreter and VM runs; reset it so column-dependent builtins like
     * TAB() compute identically regardless of what the previous run left.
     * Column 1 is the start-of-line value the console maintains (MMputchar sets
     * MMCharPos = 1 on '\r'), so resetting to 1 keeps the first line consistent
     * with every subsequent line and with real-device column math. */
    MMCharPos = 1;
    host_output_hook = host_capture_hook;
    capturing = 1;
}

static void stop_capture(void) {
    if (capture_ptr) *capture_ptr = '\0';
    host_output_hook = NULL;
    capturing = 0;
    if (capture_buf) strip_ansi_sequences(capture_buf);
}

/*
 * A test may declare that BOTH engines are expected to reject its input with a
 * marker comment anywhere in the source:
 *   ' EXPECT_BOTH_ERROR: <substring>
 * In compare mode the test then passes iff both the interpreter and the VM
 * error, and (if a substring is given) it appears in both captured outputs.
 * This is for inputs the language defines as illegal — the normal compare path
 * treats any error as a failure. Returns 1 if the marker is present and copies
 * the optional substring into substr_out.
 */
static int source_expect_both_error(const char * src, char * substr_out, int cap) {
    substr_out[0] = '\0';
    const char * m = strstr(src, "EXPECT_BOTH_ERROR");
    if (!m) return 0;
    m += strlen("EXPECT_BOTH_ERROR");
    if (*m == ':') {
        m++;
        while (*m == ' ' || *m == '\t') m++;
        int n = 0;
        while (*m && *m != '\n' && *m != '\r' && n < cap - 1) substr_out[n++] = *m++;
        while (n > 0 && (substr_out[n - 1] == ' ' || substr_out[n - 1] == '\t')) n--;
        substr_out[n] = '\0';
    }
    return 1;
}

/*
 * With EXPECT_BOTH_ERROR, a test may also pin the program line the error is
 * reported on:
 *   ' EXPECT_ERROR_LINE: <n>
 * The interpreter's and the compiled RUN's output must then show the
 * failing statement as "[n] " (FRUN "file" has no program in memory to
 * quote).
 * Returns 1 and writes that marker when the header is present.
 */
static int source_expect_error_line(const char * src, char * marker_out, int cap) {
    marker_out[0] = '\0';
    const char * m = strstr(src, "EXPECT_ERROR_LINE:");
    if (!m) return 0;
    long line = strtol(m + strlen("EXPECT_ERROR_LINE:"), NULL, 10);
    if (line <= 0) return 0;
    snprintf(marker_out, cap, "[%ld] ", line);
    return 1;
}

static int parse_pixel_assert(const char * spec, PixelAssert * out) {
    char * end;
    long x = strtol(spec, &end, 10);
    if (end == spec || *end != ',') return -1;
    long y = strtol(end + 1, &end, 10);
    if (end == spec || *end != ',') return -1;
    const char * rgb_text = end + 1;
    if (*rgb_text == '#')
        rgb_text++;
    else if (rgb_text[0] == '0' && (rgb_text[1] == 'x' || rgb_text[1] == 'X'))
        rgb_text += 2;
    unsigned long rgb = strtoul(rgb_text, &end, 16);
    if (*rgb_text == '\0' || *end != '\0' || rgb > 0xFFFFFFUL) return -1;
    out->x = (int)x;
    out->y = (int)y;
    out->rgb = (uint32_t)rgb;
    return 0;
}

static int check_pixel_assertions(const char * label, const PixelAssert * asserts, int count) {
    int failures = 0;
    int width = host_runtime_width();
    int height = host_runtime_height();

    for (int i = 0; i < count; ++i) {
        const PixelAssert * pa = &asserts[i];
        if (pa->x < 0 || pa->y < 0 || pa->x >= width || pa->y >= height) {
            printf("%s pixel assertion %d out of bounds: (%d,%d) not in %dx%d\n",
                   label, i + 1, pa->x, pa->y, width, height);
            failures++;
            continue;
        }
        uint32_t actual = host_runtime_get_pixel(pa->x, pa->y);
        if (actual != pa->rgb) {
            printf("%s pixel assertion %d failed at (%d,%d): expected 0x%06X got 0x%06X\n",
                   label, i + 1, pa->x, pa->y,
                   (unsigned)pa->rgb, (unsigned)actual);
            failures++;
        }
    }

    return failures;
}

static int capture_framebuffer(FramebufferSnapshot * snap) {
    if (!snap) return -1;
    snap->width = host_runtime_width();
    snap->height = host_runtime_height();
    snap->pixels = NULL;

    if (snap->width <= 0 || snap->height <= 0) return -1;

    size_t count = (size_t)snap->width * (size_t)snap->height;
    snap->pixels = malloc(count * sizeof(*snap->pixels));
    if (!snap->pixels) return -1;

    for (int y = 0; y < snap->height; ++y) {
        for (int x = 0; x < snap->width; ++x) {
            snap->pixels[(size_t)y * (size_t)snap->width + (size_t)x] =
                host_runtime_get_pixel(x, y);
        }
    }
    return 0;
}

static void free_framebuffer_snapshot(FramebufferSnapshot * snap) {
    if (!snap) return;
    free(snap->pixels);
    snap->pixels = NULL;
    snap->width = 0;
    snap->height = 0;
}

static int compare_framebuffer_snapshot(const FramebufferSnapshot * expected) {
    if (!expected || !expected->pixels) {
        printf("Framebuffer compare failed: no interpreter snapshot\n");
        return 1;
    }

    int width = host_runtime_width();
    int height = host_runtime_height();
    if (width != expected->width || height != expected->height) {
        printf("Framebuffer dimensions differ: interpreter %dx%d, VM %dx%d\n",
               expected->width, expected->height, width, height);
        return 1;
    }

    int failures = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            uint32_t want = expected->pixels[(size_t)y * (size_t)width + (size_t)x];
            uint32_t got = host_runtime_get_pixel(x, y);
            if (want != got) {
                if (failures < 8) {
                    printf("Framebuffer mismatch at (%d,%d): interpreter 0x%06X VM 0x%06X\n",
                           x, y, (unsigned)want, (unsigned)got);
                }
                failures++;
            }
        }
    }

    if (failures) {
        printf("Framebuffer mismatches: %d\n", failures);
    }
    return failures;
}

/*
 * Load a .bas file into a NUL-terminated source buffer.
 * Caller must free the returned buffer.
 */
char * read_basic_source_file(const char * filename) {
    FILE * f = fopen(filename, "r");
    if (!f) {
        fprintf(stderr, "Cannot open %s\n", filename);
        return NULL;
    }

    fseek(f, 0, SEEK_END);
    long fsize = ftell(f);
    fseek(f, 0, SEEK_SET);
    char * source = malloc(fsize + 1);
    if (!source) {
        fclose(f);
        return NULL;
    }
    fread(source, 1, fsize, f);
    source[fsize] = '\0';
    fclose(f);
    return source;
}

/*
 * Run via the old interpreter with output capture.
 * Returns 0 on normal completion, non-zero on error.
 */
extern int host_error_reported; /* host_runtime.c: error() reported an error */

/* Puts the test program in program memory, as LOAD does. The loader
 * reports a refused program through error(), as LOAD does at the prompt. */
static void load_test_program(const char * source_text) {
    mmbasic_runtime_port_begin();
    start_capture(load_output, CAPTURE_SIZE);
    if (setjmp(mark) == 0) {
        mark_armed = 1;
        g_load_failed = mmbasic_tokenise_source_to_progmem(source_text,
                                                           MMBASIC_SOURCE_FLAGS_HOST_LOAD) != 0;
    } else {
        error_in_recovery = 0;
        g_load_failed = 1;
    }
    stop_capture();
    mark_armed = 0;
}

static int run_interpreter(char * output, int outsize) {
    if (g_load_failed) {
        snprintf(output, outsize, "%s", load_output);
        return 1;
    }
    start_capture(output, outsize);
    int result = 0;

    vm_host_fat_reset();
    vm_sys_file_reset();
    vm_sys_pin_reset();
    ClearRuntime(true);
    MMErrMsg[0] = '\0';
    MMerrno = 0;
    host_error_reported = 0;
    mmbasic_runtime_port_begin();
    if (setjmp(mark) == 0) {
        mark_armed = 1;
        PrepareProgram(1); /* its errors (a bad SUB name, say) are the run's errors */
        ExecuteProgram(ProgMemory);
        /* running off the last line is an implied END, as at the prompt */
        if (FindSubFun((unsigned char *)"MM.END", 0) >= 0) RunMMEnd();
        result = host_runtime_timed_out() ? 2 : (host_error_reported ? 1 : 0);
    } else {
        error_in_recovery = 0;
        result = host_runtime_timed_out() ? 2 : (host_error_reported ? 1 : 0);
    }

    host_runtime_finish();
    stop_capture();
    return result;
}

/*
 * Run via the bytecode VM with output capture.
 * Returns 0 on normal completion, non-zero on error.
 */
static int run_bytecode_vm_source(const char * source, const char * source_name,
                                  char * output, int outsize) {
    start_capture(output, outsize);
    int result = 0;

    vm_host_fat_reset();
    vm_sys_file_reset();
    vm_sys_pin_reset();
    ClearRuntime(true);
    MMErrMsg[0] = '\0';
    MMerrno = 0;
    host_error_reported = 0;
    mmbasic_runtime_port_begin();
    if (setjmp(mark) == 0) {
        mark_armed = 1;
        bc_run_source_string(source, source_name);
        result = host_runtime_timed_out() ? 2 : (host_error_reported ? 1 : 0);
    } else {
        error_in_recovery = 0;
        result = host_runtime_timed_out() ? 2 : (host_error_reported ? 1 : 0);
    }

    host_runtime_finish();
    stop_capture();
    return result;
}

/*
 * Run the program in ProgMemory with RUN under OPTION COMPILE ON, the path
 * a device takes: the VM when the program compiles, the interpreter when it
 * doesn't. Returns 0 on normal completion, non-zero on error.
 */
/* The OPTION COMPILE value --run-compiled runs under: ON, or SHADOW for
 * --run-shadow. */
static unsigned char run_compile_mode = OPTION_COMPILE_ON;

/* --shadow-skew: each value OPTION COMPILE SHADOW checks is changed before
 * the check, so a test sees how a difference is reported. */
static void shadow_skew(uint16_t kind, BCValue * v) {
    const uint8_t type = (uint8_t)(kind & 0xFF);
    if (kind & BC_SHADOW_COND) {
        if (type == T_NBR)
            v->f = v->f == 0;
        else
            v->i = v->i == 0;
    } else if (type == T_STR) {
        if (v->s[0] < 255) v->s[++v->s[0]] = '!';
    } else if (type == T_NBR) {
        v->f += 0.25;
    } else {
        v->i += 1;
    }
}

static int run_compiled(char * output, int outsize) {
    if (g_load_failed) {
        snprintf(output, outsize, "%s", load_output);
        return 1;
    }
    start_capture(output, outsize);
    int result = 0;
    unsigned char saved_compile = Option.Compile;

    vm_host_fat_reset();
    vm_sys_file_reset();
    vm_sys_pin_reset();
    ClearRuntime(true);
    MMErrMsg[0] = '\0';
    MMerrno = 0;
    host_error_reported = 0;
    mmbasic_runtime_port_begin();
    Option.Compile = run_compile_mode;
    if (setjmp(mark) == 0) {
        mark_armed = 1;
        CurrentLinePtr = NULL;
        strcpy((char *)inpbuf, "RUN");
        tokenise(true);
        ProgramRunStarted = false;
        ExecuteProgram(tknbuf);
        /* running off the last line is an implied END, as at the prompt */
        if (ProgramRunStarted && FindSubFun((unsigned char *)"MM.END", 0) >= 0) RunMMEnd();
        result = host_runtime_timed_out() ? 2 : (host_error_reported ? 1 : 0);
    } else {
        error_in_recovery = 0;
        result = host_runtime_timed_out() ? 2 : (host_error_reported ? 1 : 0);
    }
    Option.Compile = saved_compile;

    host_runtime_finish();
    stop_capture();
    return result;
}

typedef enum {
    MODE_SOURCE_COMPARE = 0,
    MODE_INTERP_ONLY,
    MODE_VM_SOURCE_ONLY,
    MODE_RUN_COMPILED_ONLY,
    MODE_IMMEDIATE,
    MODE_TRY_COMPILE,
    MODE_REPL,
    MODE_SIM
} HostMode;

#ifdef MMBASIC_SIM
#include <limits.h>
#include "host_sim_server.h"
#endif

extern int host_repl_mode;
extern void host_raw_mode_enter(void);
extern int host_terminal_get_size(int * rows, int * cols);
extern int MMPromptPos; /* defined in MMBasic_Prompt.c */
extern int gui_fcolour, gui_bcolour;
extern int PromptFC, PromptBC;

/* When non-NULL, file operations in the host stubs (LOAD/SAVE/FILES/…)
 * resolve paths relative to this directory on the real filesystem
 * instead of going through the in-memory FAT that the test harness uses.
 * Set by run_repl from cwd, or overridden with --sd-root. */
extern const char * host_sd_root;

/*
 * Parse `--foo bar` or `--foo=bar`. On match returns the value and advances
 * *pi past the consumed argv entry. Returns NULL if argv[*pi] isn't this
 * option.
 */
static const char * opt_value(char ** argv, int argc, int * pi, const char * name) {
    int i = *pi;
    size_t n = strlen(name);
    if (strcmp(argv[i], name) == 0) {
        if (i + 1 >= argc) return NULL;
        *pi = i + 1;
        return argv[i + 1];
    }
    if (strncmp(argv[i], name, n) == 0 && argv[i][n] == '=') {
        return argv[i] + n + 1;
    }
    return NULL;
}

/*
 * Host entry to the interactive REPL. Sets up host-specific state
 * (filesystem, pin table, terminal geometry, raw-mode stdin) and then
 * hands off to the shared prompt loop in MMBasic_REPL.c — the same one
 * the device calls from main(). Does not return; the loop longjmps
 * internally on every command and never exits normally.
 */
static int run_repl(void) {
    host_repl_mode = 1;

    vm_host_fat_reset();
    vm_sys_file_reset();
    vm_sys_pin_reset();
    ClearRuntime(true);
    MMErrMsg[0] = '\0';
    MMerrno = 0;
    host_error_reported = 0;

    /* Terminal geometry. Option.Height/Width are signed char, so clamp
     * to [SCREENHEIGHT, 127] / [SCREENWIDTH, 127]. Fall back if we can't
     * detect a TTY size.
     *
     * In --sim mode the framebuffer IS the console: keep whatever the sim
     * init already set (40x20 at 8x12 glyphs) — don't auto-resize to the
     * terminal, or the Editor will pick a status-bar string too wide for
     * the 320-pixel display and spill into the content area. */
    extern int host_sim_active;
    if (!host_sim_active) {
        int tty_rows = 0, tty_cols = 0;
        if (host_terminal_get_size(&tty_rows, &tty_cols) != 0) {
            tty_rows = SCREENHEIGHT;
            tty_cols = SCREENWIDTH;
        }
        if (tty_cols < SCREENWIDTH) tty_cols = SCREENWIDTH;
        if (tty_rows < SCREENHEIGHT) tty_rows = SCREENHEIGHT;
        if (tty_cols > 127) tty_cols = 127;
        if (tty_rows > 127) tty_rows = 127;
        Option.Width = (char)tty_cols;
        Option.Height = (char)tty_rows;
    }

    /* mmbasic_runtime_port_begin MUST precede the banner: it wires up
     * DrawPixel / DrawRectangle / DrawBitmap from their DisplayNotSet
     * defaults to host_fb_* implementations. MMBasic_PrintBanner emits
     * glyphs through DrawBitmap; if DrawBitmap is still DisplayNotSet,
     * the banner silently disappears from the framebuffer (stdout still
     * gets it via putConsole's UART leg, which is why the terminal looks
     * fine). This matches the --sim canvas behaviour of the host WASM
     * build (host_wasm_main.c also begins runtime before banner). */
    mmbasic_runtime_port_begin();

    /* Shared REPL banner (MMBasic_REPL.c). */
    extern void MMBasic_PrintBanner(void);
    MMBasic_PrintBanner();
    fflush(stdout);

    /* stdin raw mode so EditInputLine and EDIT read single keys. On
     * piped input (not a TTY) this is a no-op and host MMInkey falls
     * back to cooked line-buffered reads. Do this AFTER the banner —
     * raw mode disables OPOST, so '\n' stops translating to '\r\n'. */
    host_raw_mode_enter();

    mmbasic_runtime_enter_repl(NULL, 0); /* does not return */

    host_runtime_finish();
    return 0;
}

/* --vm-report: the statements compiled with a bridge, why, and how often a
 * bridge ran on their line */
#define VM_REPORT_MAX 256
static struct {
    int line;
    char why[40];
} vm_report[VM_REPORT_MAX];
static int vm_report_count;
static unsigned vm_report_runs[65536];

static void vm_report_bridge(int line, const char * why) {
    for (int i = 0; i < vm_report_count; i++)
        if (vm_report[i].line == line && strcmp(vm_report[i].why, why) == 0) return;
    if (vm_report_count >= VM_REPORT_MAX) return;
    vm_report[vm_report_count].line = line;
    snprintf(vm_report[vm_report_count].why, sizeof(vm_report[0].why), "%s", why);
    vm_report_count++;
}

static void vm_report_run(int line) {
    vm_report_runs[line & 0xFFFF]++;
}

static void vm_report_print(void) {
    int stmts, bridged;
    bc_compile_coverage(&stmts, &bridged);
    printf("\n--- VM report ---\n");
    printf("%d statements, %d compiled, %d bridged", stmts, stmts - bridged, bridged);
    if (stmts) printf(" (%d%% compiled)", (stmts - bridged) * 100 / stmts);
    printf("\n");
    for (int i = 0; i < vm_report_count; i++)
        printf("  line %d: %s, bridged %u times\n", vm_report[i].line, vm_report[i].why,
               vm_report_runs[vm_report[i].line & 0xFFFF]);
}

int main(int argc, char ** argv) {
    HostMode mode = MODE_SOURCE_COMPARE;
    int timeout_ms = 0;
    const char * screenshot_path = NULL;
    int dump_vm_disasm = 0;
    int report_vm = 0;
    int opt_level = 1;
    const char * immediate_line = NULL;
    static BCDebugHooks hooks;
    hooks.disasm = bc_disassemble;
    hooks.state = bc_dump_vm_state;
    bc_debug_hooks = &hooks;
    PixelAssert pixel_asserts[MAX_PIXEL_ASSERTS];
    int pixel_assert_count = 0;
    int compare_framebuffer = 0;

    if (argc < 2) {
        printf("MMBasic Host Test Build\n");
        printf("======================\n\n");
        printf("Usage:\n");
        printf("  %s program.bas          Compare interpreter oracle vs raw-source VM\n", argv[0]);
        printf("  %s program.bas --interp Run interpreter oracle only\n", argv[0]);
        printf("  %s program.bas --vm     Run raw-source VM only\n", argv[0]);
        printf("  %s program.bas --vm-disasm Dump VM disassembly, then run VM\n", argv[0]);
        printf("  %s program.bas --vm-report Run VM, then list the bridged statements\n", argv[0]);
        printf("  %s program.bas --vm -O0 Disable VM frontend peephole opts\n", argv[0]);
        printf("  %s program.bas --vm -O1 Enable VM frontend peephole opts\n", argv[0]);
        printf("  %s program.bas --vm-source Alias for --vm\n", argv[0]);
        printf("  %s program.bas --run-compiled RUN with OPTION COMPILE ON only\n", argv[0]);
        printf("  %s program.bas --run-shadow RUN with OPTION COMPILE SHADOW only\n", argv[0]);
        printf("  %s program.bas --run-shadow --shadow-skew  ...with each checked value changed\n", argv[0]);
        printf("  %s program.bas --source-compare Alias for default compare\n", argv[0]);
        printf("  %s program.bas --interp --timeout-ms 100 --screenshot out.ppm\n", argv[0]);
        printf("  %s program.bas --vm --assert-pixel 10,20,FF0000\n", argv[0]);
        printf("  %s --immediate \"PRINT 2+2\"   Compile+execute one BASIC line\n", argv[0]);
        printf("  %s --try-compile \"PRINT 2+2\" Test if a line compiles (exit 0=yes 1=no)\n", argv[0]);
        printf("  %s program.bas --compare-framebuffer\n", argv[0]);
        printf("  %s program.bas --interp --keys-after-ms 100 q\n", argv[0]);
        return 0;
    }

    const char * filename = NULL;
    const char * key_script = NULL;
    int key_delay_ms = 0;
    const char * sd_root_arg = NULL;
    const char * listen_addr = "127.0.0.1";
    int listen_port = 8080;
    const char * resolution_arg = NULL;
    /* `../web` is the sim UI's canonical home (repo-root `web/`). The
     * `ports/host_wasm/web/` directory now holds the WASM bundle (picomite.wasm,
     * app.mjs for the browser-native port) — if we default to `web`
     * here, the sim serves the WASM UI instead of its own WebSocket-
     * backed page. Keep --web-root as an escape hatch. */
    const char * web_root = "../web";

    /* First pass: scan for --immediate / --try-compile / --repl / --sim
     * (no filename needed for these modes). Accept `--foo=bar` as well as
     * `--foo bar`. */
    for (int i = 1; i < argc; ++i) {
        if (strncmp(argv[i], "--immediate", 11) == 0) {
            if (argv[i][11] == '=') {
                mode = MODE_IMMEDIATE;
                immediate_line = argv[i] + 12;
            } else if (argv[i][11] == '\0' && i + 1 < argc) {
                mode = MODE_IMMEDIATE;
                immediate_line = argv[++i];
            }
        } else if (strncmp(argv[i], "--try-compile", 13) == 0) {
            if (argv[i][13] == '=') {
                mode = MODE_TRY_COMPILE;
                immediate_line = argv[i] + 14;
            } else if (argv[i][13] == '\0' && i + 1 < argc) {
                mode = MODE_TRY_COMPILE;
                immediate_line = argv[++i];
            }
        } else if (strcmp(argv[i], "--repl") == 0) {
            mode = MODE_REPL;
        } else if (strcmp(argv[i], "--sim") == 0) {
            mode = MODE_SIM;
        }
    }

    /* Only the interactive REPL and simulator keep options in options.ini
     * beside the binary. Scripted runs start from the defaults and leave
     * the file alone, so one test's OPTION settings never reach another. */
    if (mode == MODE_REPL || mode == MODE_SIM) {
        host_options_set_executable_path(argc > 0 ? argv[0] : NULL);
    } else {
        host_options_use_defaults();
    }

    /* For non-immediate / non-REPL / non-SIM modes, first positional arg is
     * the filename */
    if (mode != MODE_IMMEDIATE && mode != MODE_TRY_COMPILE &&
        mode != MODE_REPL && mode != MODE_SIM) {
        filename = argv[1];
    }

/* Accept both `--foo bar` and `--foo=bar`. opt_value() returns the
     * value string on match (either the next argv entry, advancing i, or
     * the text after the `=`), or NULL on no match. */
#define OPT_VALUE(name_) opt_value(argv, argc, &i, (name_))

    for (int i = (filename ? 2 : 1); i < argc; ++i) {
        const char * v;
        if (strcmp(argv[i], "--immediate") == 0 && i + 1 < argc) {
            i++;
            continue;
        }
        if (strcmp(argv[i], "--try-compile") == 0 && i + 1 < argc) {
            i++;
            continue;
        }
        if (strncmp(argv[i], "--immediate=", 12) == 0) continue;
        if (strncmp(argv[i], "--try-compile=", 14) == 0) continue;
        if (strcmp(argv[i], "--repl") == 0) continue;
        if (strcmp(argv[i], "--sim") == 0) continue;
        if ((v = OPT_VALUE("--sd-root")) != NULL) {
            sd_root_arg = v;
            continue;
        }
        if ((v = OPT_VALUE("--listen")) != NULL) {
            listen_addr = v;
            continue;
        }
        if ((v = OPT_VALUE("--port")) != NULL) {
            listen_port = atoi(v);
            continue;
        }
        if ((v = OPT_VALUE("--web-root")) != NULL) {
            web_root = v;
            continue;
        }
        if ((v = OPT_VALUE("--resolution")) != NULL) {
            resolution_arg = v;
            continue;
        }
        if ((v = OPT_VALUE("--slowdown")) != NULL) {
            extern int host_sim_slowdown_us;
            host_sim_slowdown_us = atoi(v);
            continue;
        }
        if (strcmp(argv[i], "--interp") == 0)
            mode = MODE_INTERP_ONLY;
        else if (strcmp(argv[i], "--vm") == 0)
            mode = MODE_VM_SOURCE_ONLY;
        else if (strcmp(argv[i], "--vm-disasm") == 0) {
            mode = MODE_VM_SOURCE_ONLY;
            dump_vm_disasm = 1;
        } else if (strcmp(argv[i], "--vm-report") == 0) {
            mode = MODE_VM_SOURCE_ONLY;
            report_vm = 1;
        } else if (strcmp(argv[i], "-O0") == 0)
            opt_level = 0;
        else if (strcmp(argv[i], "-O1") == 0)
            opt_level = 1;
        else if (strcmp(argv[i], "--vm-source") == 0)
            mode = MODE_VM_SOURCE_ONLY;
        else if (strcmp(argv[i], "--run-compiled") == 0)
            mode = MODE_RUN_COMPILED_ONLY;
        else if (strcmp(argv[i], "--run-shadow") == 0) {
            mode = MODE_RUN_COMPILED_ONLY;
            run_compile_mode = OPTION_COMPILE_SHADOW;
        } else if (strcmp(argv[i], "--shadow-skew") == 0)
            hooks.shadow_skew = shadow_skew;
        else if (strcmp(argv[i], "--source-compare") == 0)
            mode = MODE_SOURCE_COMPARE;
        else if (strcmp(argv[i], "--immediate") == 0 && i + 1 < argc) {
            mode = MODE_IMMEDIATE;
            immediate_line = argv[++i];
        } else if (strcmp(argv[i], "--try-compile") == 0 && i + 1 < argc) {
            mode = MODE_TRY_COMPILE;
            immediate_line = argv[++i];
        } else if (strcmp(argv[i], "--compare-framebuffer") == 0)
            compare_framebuffer = 1;
        else if (strcmp(argv[i], "--timeout-ms") == 0 && i + 1 < argc) {
            timeout_ms = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            screenshot_path = argv[++i];
        } else if (strcmp(argv[i], "--keys") == 0 && i + 1 < argc) {
            key_script = argv[++i];
            key_delay_ms = 0;
        } else if (strcmp(argv[i], "--keys-after-ms") == 0 && i + 2 < argc) {
            key_delay_ms = atoi(argv[++i]);
            key_script = argv[++i];
        } else if (strcmp(argv[i], "--assert-pixel") == 0 && i + 1 < argc) {
            if (pixel_assert_count >= MAX_PIXEL_ASSERTS) {
                fprintf(stderr, "Too many --assert-pixel options (max %d)\n", MAX_PIXEL_ASSERTS);
                return 2;
            }
            if (parse_pixel_assert(argv[++i], &pixel_asserts[pixel_assert_count]) != 0) {
                fprintf(stderr, "Invalid --assert-pixel spec: %s\n", argv[i]);
                return 2;
            }
            pixel_assert_count++;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            return 2;
        }
    }

    /* Initialize the MMBasic runtime */
    mmbasic_runtime_init_common(&host_boot_adapter,
                                MMBASIC_RUNTIME_INIT_FLAG_LOAD_OPTIONS |
                                    MMBASIC_RUNTIME_INIT_FLAG_INIT_BASIC);
    bc_opt_level = opt_level;
    host_runtime_configure(timeout_ms, screenshot_path);
    host_runtime_configure_keys(key_script, key_delay_ms);

    /* --sd-root: route file I/O through POSIX (same path web host /
     * --repl / --sim use) instead of the vm_host_fat RAM disk. Applies
     * to every non-REPL / non-SIM mode — script, immediate, try-compile.
     * Tests that exercise the POSIX code path opt in via a --sd-root=
     * entry in RUN_ARGS. Auto-mkdir so tests don't need a shell step. */
    static char script_sd_root[4096];
    if (sd_root_arg && *sd_root_arg &&
        mode != MODE_REPL && mode != MODE_SIM) {
        strncpy(script_sd_root, sd_root_arg, sizeof(script_sd_root) - 1);
        mkdir(script_sd_root, 0755); /* ignore EEXIST */
        extern const char * host_sd_root;
        host_sd_root = script_sd_root;
    }

    /* Immediate mode: compile+execute a single BASIC line */
    if (mode == MODE_IMMEDIATE) {
        int rc;
        start_capture(vm_output, CAPTURE_SIZE);
        vm_host_fat_reset();
        vm_sys_file_reset();
        MMErrMsg[0] = '\0';
        MMerrno = 0;
        host_error_reported = 0;
        mmbasic_runtime_port_begin();
        if (setjmp(mark) == 0) {
            mark_armed = 1;
            bc_run_immediate(immediate_line);
            rc = host_error_reported ? 1 : 0;
        } else {
            error_in_recovery = 0;
            rc = host_error_reported ? 1 : 0;
        }
        host_runtime_finish();
        stop_capture();
        printf("%s", vm_output);
        if (rc && MMErrMsg[0]) fprintf(stderr, "Error: %s\n", MMErrMsg);
        return rc;
    }

    /* Try-compile mode: test if a line compiles, exit 0=yes 1=no */
    if (mode == MODE_TRY_COMPILE) {
        return bc_try_compile_line(immediate_line) ? 0 : 1;
    }

    /* Interactive REPL on the terminal */
    if (mode == MODE_REPL) {
        static char repl_sd_root[4096];
        if (sd_root_arg && *sd_root_arg) {
            strncpy(repl_sd_root, sd_root_arg, sizeof(repl_sd_root) - 1);
        } else if (getcwd(repl_sd_root, sizeof(repl_sd_root)) == NULL) {
            strcpy(repl_sd_root, ".");
        }
        host_sd_root = repl_sd_root;
        return run_repl();
    }

#ifdef MMBASIC_SIM
    /* Simulator: HTTP+WS server + REPL on terminal */
    if (mode == MODE_SIM) {
        static char sim_sd_root[4096];
        if (sd_root_arg && *sd_root_arg) {
            strncpy(sim_sd_root, sd_root_arg, sizeof(sim_sd_root) - 1);
        } else if (getcwd(sim_sd_root, sizeof(sim_sd_root)) == NULL) {
            strcpy(sim_sd_root, ".");
        }
        host_sd_root = sim_sd_root;

        /* Resolve --web-root to an absolute path. Mongoose rejects any
         * path starting with `..` as unsafe (mg_path_is_sane), so relative
         * paths like `../web` must be expanded. If the user didn't override,
         * probe common locations first. */
        static char resolved_web_root[PATH_MAX];
        const char * final_web_root = web_root;
        /* Candidate order: explicit --web-root first, then the sim UI
         * (../web, repo-root), then the WASM bundle as a last resort
         * (mostly so the sim still boots inside a pruned checkout that
         * only has ports/host_wasm/web/). */
        const char * candidates[] = {web_root, "../web", "web", NULL};
        for (int ci = 0; candidates[ci]; ++ci) {
            char probe[PATH_MAX];
            snprintf(probe, sizeof(probe), "%s/index.html", candidates[ci]);
            if (realpath(probe, resolved_web_root)) {
                char * last_slash = strrchr(resolved_web_root, '/');
                if (last_slash) *last_slash = '\0';
                final_web_root = resolved_web_root;
                break;
            }
        }
        if (final_web_root == web_root) {
            fprintf(stderr,
                    "Warning: could not locate web root (tried '%s', 'web', '../web'). "
                    "Pass --web-root DIR.\n",
                    web_root);
        } else {
            fprintf(stderr, "Serving web UI from: %s\n", final_web_root);
        }

        extern int host_sim_active;
        host_sim_active = 1;
        host_sim_tick_start(); /* 1ms housekeeping thread, matches device timer_callback */

        /* --resolution WxH: override the simulated display size. Must run
         * before anything reads HRes/VRes or touches the framebuffer. */
        if (resolution_arg) {
            int rw = 0, rh = 0;
            if (sscanf(resolution_arg, "%dx%d", &rw, &rh) == 2 && rw > 0 && rh > 0) {
                extern void host_sim_set_framebuffer_size(int, int);
                host_sim_set_framebuffer_size(rw, rh);
            } else {
                fprintf(stderr, "Bad --resolution '%s' (expected WxH, e.g. 320x320)\n",
                        resolution_arg);
                return 1;
            }
        }

        /* Turn on the on-screen console so MMputchar → putConsole →
         * DisplayPutC writes text into the framebuffer. OptionConsole bit 1
         * = UART, bit 2 = screen; keep both so the terminal REPL still
         * shows output alongside the browser. */
        extern unsigned char OptionConsole;
        Option.DISPLAY_CONSOLE = 1;
        OptionConsole = 3;

        /* Font encoding: high nibble = font index, low nibble = scale.
         * 0x01 = font 0 (8x12 font1) at 1x scale = 40 cols x 20 rows on
         * the 320x240 framebuffer. Scale MUST be nonzero — on error,
         * MMBasic.c calls SetFont(Option.DefaultFont) during recovery,
         * and a scale of 0 would zero out gui_font_width/height and
         * strand the cursor at column 0 forever. */
        extern short gui_font_width, gui_font_height;
        gui_font = 0x01;
        gui_font_width = 8;
        gui_font_height = 12;
        Option.Width = HRes / gui_font_width;
        Option.Height = VRes / gui_font_height;
        Option.Tab = 4;
        Option.DefaultFont = 0x01;
        /* Enable BASIC-syntax highlighting in EDIT mode, like the real
         * PicoCalc. Editor.c sets gui_fcolour per-token (cyan keywords,
         * yellow comments, magenta strings, green numbers) and the shared
         * GUIPrintChar picks it up. */
        Option.ColourCode = 1;

        /* PicoCalc-style green phosphor palette for the console. Must be
         * mirrored into the Default* fields so MMBasic's ResetDisplay
         * (called from the error path) restores the same look. */
        gui_fcolour = 0x00FF00;
        gui_bcolour = 0x000000;
        PromptFC = 0x00FF00;
        PromptBC = 0x000000;
        Option.DefaultFC = 0x00FF00;
        Option.DefaultBC = 0x000000;

        if (host_sim_server_start(listen_addr, listen_port, final_web_root) != 0) {
            fprintf(stderr, "Failed to start simulator server\n");
            return 1;
        }
        fprintf(stderr, "Open http://%s:%d/ in your browser\r\n", listen_addr, listen_port);
        int rc = run_repl();
        host_sim_tick_stop();
        host_sim_server_stop();
        return rc;
    }
#else
    (void)listen_addr;
    (void)listen_port;
    (void)web_root;
#endif

    char * source_text = read_basic_source_file(filename);
    if (!source_text) return 1;

    if (mode != MODE_VM_SOURCE_ONLY) load_test_program(source_text);

    if (mode == MODE_INTERP_ONLY) {
        /* Interpreter only */
        printf("--- Interpreter ---\n");
        int rc = run_interpreter(interp_output, CAPTURE_SIZE);
        printf("%s", interp_output);
        int pixel_failures = (rc == 0) ? check_pixel_assertions("Interpreter", pixel_asserts, pixel_assert_count) : 0;
        if (rc == 2)
            printf("\n--- Timed Out ---\n");
        else if (pixel_failures)
            printf("\n--- Pixel Assertions Failed ---\n");
        else
            printf("\n--- Done ---\n");
        free(source_text);
        if (rc == 2) return 124;
        return (rc != 0 || pixel_failures) ? 1 : 0;
    }

    if (mode == MODE_VM_SOURCE_ONLY) {
        bc_debug_enabled = dump_vm_disasm ? 1 : 0;
        if (report_vm) {
            hooks.report_bridge = vm_report_bridge;
            hooks.report_run = vm_report_run;
        }
        printf("--- Bytecode VM Source Frontend ---\n");
        int rc = run_bytecode_vm_source(source_text, filename, vm_output, CAPTURE_SIZE);
        bc_debug_enabled = 0;
        printf("%s", vm_output);
        if (report_vm) vm_report_print();
        int pixel_failures = (rc == 0) ? check_pixel_assertions("Bytecode VM Source", pixel_asserts, pixel_assert_count) : 0;
        if (rc == 2)
            printf("\n--- Timed Out ---\n");
        else if (pixel_failures)
            printf("\n--- Pixel Assertions Failed ---\n");
        else
            printf("\n--- Done ---\n");
        free(source_text);
        if (rc == 2) return 124;
        return (rc != 0 || pixel_failures) ? 1 : 0;
    }

    if (mode == MODE_RUN_COMPILED_ONLY) {
        bc_debug_enabled = dump_vm_disasm ? 1 : 0;
        printf("--- Compiled RUN ---\n");
        int rc = run_compiled(compiled_output, CAPTURE_SIZE);
        printf("%s", compiled_output);
        char status[160];
        bc_compile_status(status, sizeof(status));
        printf("\nMM.INFO(COMPILE): %s\n", status);
        int pixel_failures = (rc == 0) ? check_pixel_assertions("Compiled RUN", pixel_asserts, pixel_assert_count) : 0;
        if (rc == 2)
            printf("\n--- Timed Out ---\n");
        else if (pixel_failures)
            printf("\n--- Pixel Assertions Failed ---\n");
        else
            printf("\n--- Done ---\n");
        free(source_text);
        if (rc == 2) return 124;
        return (rc != 0 || pixel_failures) ? 1 : 0;
    }

    if (mode == MODE_SOURCE_COMPARE) {
        FramebufferSnapshot interp_frame = {0, 0, NULL};
        int fb_compare_failures = 0;
        printf("Running source frontend compare: %s\n\n", filename);

        printf("--- Interpreter ---\n");
        int r1 = run_interpreter(interp_output, CAPTURE_SIZE);
        int p1 = (r1 == 0) ? check_pixel_assertions("Interpreter", pixel_asserts, pixel_assert_count) : 0;
        if (compare_framebuffer && r1 == 0) {
            if (capture_framebuffer(&interp_frame) != 0) {
                printf("Framebuffer compare failed: could not capture interpreter framebuffer\n");
                fb_compare_failures = 1;
            }
        }

        printf("--- Bytecode VM Source Frontend ---\n");
        bc_alloc_reset(); /* reset memory tracking before VM run */
        int r2 = run_bytecode_vm_source(source_text, filename, vm_output, CAPTURE_SIZE);
        int p2 = (r2 == 0) ? check_pixel_assertions("Bytecode VM Source", pixel_asserts, pixel_assert_count) : 0;
        if (compare_framebuffer && r1 == 0 && r2 == 0 && fb_compare_failures == 0) {
            fb_compare_failures = compare_framebuffer_snapshot(&interp_frame);
        }

        size_t vm_heap_used = bc_alloc_bytes_used();
        size_t vm_heap_hw = bc_alloc_bytes_high_water();

        printf("--- Compiled RUN ---\n");
        load_test_program(source_text); /* the interpreter's RUN or CHAIN may have replaced it */
        bc_alloc_reset();
        int r3 = run_compiled(compiled_output, CAPTURE_SIZE);
        char compile_status[160];
        bc_compile_status(compile_status, sizeof(compile_status));
        int p3 = (r3 == 0) ? check_pixel_assertions("Compiled RUN", pixel_asserts, pixel_assert_count) : 0;
        int fb3_failures = 0;
        if (compare_framebuffer && r1 == 0 && r3 == 0 && interp_frame.pixels) {
            fb3_failures = compare_framebuffer_snapshot(&interp_frame);
        }

        /* The same RUN under OPTION COMPILE SHADOW: every value it checks
         * agrees with the interpreter, so it does what the compiled RUN did. */
        printf("--- Compiled SHADOW ---\n");
        load_test_program(source_text);
        bc_alloc_reset();
        run_compile_mode = OPTION_COMPILE_SHADOW;
        int r4 = run_compiled(shadow_output, CAPTURE_SIZE);
        run_compile_mode = OPTION_COMPILE_ON;
        const int shadow_ok = r4 == r3 && strcmp(shadow_output, compiled_output) == 0;

        printf("\n--- Results ---\n");
        printf("Interpreter: %s\n", r1 == 0 ? "OK" : (r1 == 2 ? "TIMEOUT" : "ERROR"));
        printf("Bytecode VM Source: %s\n", r2 == 0 ? "OK" : (r2 == 2 ? "TIMEOUT" : "ERROR"));
        printf("Compiled RUN: %s [%s]\n", r3 == 0 ? "OK" : (r3 == 2 ? "TIMEOUT" : "ERROR"), compile_status);
        printf("Compiled SHADOW: %s\n", shadow_ok ? "OK" : "MISMATCH");
        if (!shadow_ok) {
            printf("\nCompiled RUN output:\n---\n%s\n---\n\n", compiled_output);
            printf("Compiled SHADOW output:\n---\n%s\n---\n\n", shadow_output);
            free(source_text);
            free_framebuffer_snapshot(&interp_frame);
            return 1;
        }

        /* Negative test: both engines must reject this input. */
        char expect_substr[256];
        if (source_expect_both_error(source_text, expect_substr, sizeof(expect_substr))) {
            int both_err = (r1 == 1 && r2 == 1 && r3 == 1);
            int substr_ok = (expect_substr[0] == '\0') ||
                            (strstr(interp_output, expect_substr) != NULL &&
                             strstr(vm_output, expect_substr) != NULL &&
                             strstr(compiled_output, expect_substr) != NULL);
            char line_marker[32];
            int line_ok = !source_expect_error_line(source_text, line_marker, sizeof(line_marker)) ||
                          (strstr(interp_output, line_marker) != NULL &&
                           strstr(compiled_output, line_marker) != NULL);
            if (both_err && substr_ok && line_ok) {
                printf("Both engines rejected as expected: MATCH\n");
                free(source_text);
                free_framebuffer_snapshot(&interp_frame);
                return 0;
            }
            printf("EXPECT_BOTH_ERROR not satisfied!\n\n");
            printf("Interpreter output:\n---\n%s\n---\n\n", interp_output);
            printf("Bytecode VM Source output:\n---\n%s\n---\n\n", vm_output);
            printf("Compiled RUN output:\n---\n%s\n---\n\n", compiled_output);
            free(source_text);
            free_framebuffer_snapshot(&interp_frame);
            return 1;
        }

        /* Memory simulation report */
        {
            size_t cap = bc_alloc_bytes_capacity();
            size_t hw = vm_heap_hw;
            size_t cur = vm_heap_used;
            if (cap > 0) {
                printf("VM heap: %zu / %zu bytes (peak %zu, %.0f%%)\n",
                       cur, cap, hw, cap ? (100.0 * hw / cap) : 0.0);
                if (hw > cap) {
                    printf("*** DEVICE OOM: peak %zu exceeds %zu byte heap ***\n", hw, cap);
                }
            }
        }
        if (pixel_assert_count > 0) {
            printf("Interpreter pixels: %s\n", p1 == 0 ? "OK" : "FAIL");
            printf("Bytecode VM Source pixels: %s\n", p2 == 0 ? "OK" : "FAIL");
            printf("Compiled RUN pixels: %s\n", p3 == 0 ? "OK" : "FAIL");
        }
        if (compare_framebuffer) {
            printf("Framebuffer compare: %s\n", fb_compare_failures == 0 ? "OK" : "FAIL");
            printf("Compiled RUN framebuffer compare: %s\n", fb3_failures == 0 ? "OK" : "FAIL");
        }

        if (r1 != 0 || r2 != 0 || r3 != 0 || p1 != 0 || p2 != 0 || p3 != 0 ||
            fb_compare_failures != 0 || fb3_failures != 0) {
            printf("\nInterpreter output:\n---\n%s\n---\n\n", interp_output);
            printf("Bytecode VM Source output:\n---\n%s\n---\n\n", vm_output);
            printf("Compiled RUN output:\n---\n%s\n---\n\n", compiled_output);
            free(source_text);
            free_framebuffer_snapshot(&interp_frame);
            return 1;
        }

        if (strcmp(interp_output, compiled_output) != 0) {
            printf("Output: MISMATCH (compiled RUN)!\n\n");
            printf("Interpreter output:\n---\n%s\n---\n\n", interp_output);
            printf("Compiled RUN output:\n---\n%s\n---\n\n", compiled_output);
            free(source_text);
            free_framebuffer_snapshot(&interp_frame);
            return 1;
        }

        if (strcmp(interp_output, vm_output) == 0) {
            printf("Output: MATCH\n");
            printf("\nOutput (%d chars):\n%s\n", (int)strlen(interp_output), interp_output);
            free(source_text);
            free_framebuffer_snapshot(&interp_frame);
            return 0;
        }

        printf("Output: MISMATCH!\n\n");
        printf("Interpreter output:\n---\n%s\n---\n\n", interp_output);
        printf("Bytecode VM Source output:\n---\n%s\n---\n\n", vm_output);
        free(source_text);
        free_framebuffer_snapshot(&interp_frame);
        return 1;
    }
    free(source_text);
    return 1;
}
