/*
 * ports/linux_rp2350/linux_main.c — MMBasic as a program on native RP2350
 * Linux: a console on the terminal it runs in (the serial console, ssh,
 * telnet), with the board's pins through Linux's drivers.
 *
 * Usage:
 *   mmbasic                   the prompt
 *   mmbasic program.bas       run it with the bytecode VM, then exit
 *   mmbasic --interp prog.bas run it with the interpreter
 *   mmbasic --x11 ...         graphics in an X window, even on the HDMI display
 *
 * The current directory is the A: drive. Saved OPTIONs go to
 * $MMBASIC_OPTIONS, or ~/.mmbasic.ini (the board's /home keeps it across
 * reboots), or beside the program when there is no HOME.
 *
 * Graphics, from the first drawing command: on one of the HDMI display's
 * consoles, drawn straight into the display (drivers/glass_display; MODE 1
 * 640x480 in 16 colours, MODE 2 320x240 in 256), and the console with
 * them. Elsewhere, or with --x11, in an X window (drivers/x11_display) on
 * $DISPLAY, or on the board's HDMI console the crystalx server x11.h starts
 * there; its size is $GLASS's (WxH, as crystalx takes it), or 640x480.
 */

#include <errno.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char * getcwd(char * buf, size_t size);
int isatty(int fd);

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "bytecode.h"
#include "hal/hal_stack.h"
#include "runtime/runtime.h"

#include "host_fs.h"
#include "host_terminal.h"
#include "linux_audio.h"
#include "linux_display.h"
#include "linux_io.h"
#include "linux_terminal.h"

extern jmp_buf mark;
extern void host_runtime_finish(void);
extern int host_repl_mode;
extern const char * host_sd_root;
extern void MMBasic_PrintBanner(void);
extern unsigned char OptionConsole;
extern short gui_font_width, gui_font_height;
extern int gui_fcolour, gui_bcolour;
extern void host_options_snapshot(void);
extern void (*host_runtime_poll_hook)(void);
extern void (*host_runtime_wait_hook)(void);
extern void vm_host_fat_reset(void);
extern void vm_sys_file_reset(void);
extern void vm_sys_pin_reset(void);
extern int bc_run_source_string(const char * source, const char * source_name);

/* Program memory: the first half the program (zeroed), the second the
 * CFunction area (0xFF, erased flash). */
extern const uint8_t * flash_progmemory;
uint8_t flash_prog_buf[2 * MAX_PROG_SIZE];

/* All console output goes to stdout (host_runtime.c's SerialConsolePutC
 * and MMfputs to stdout come here). */
static void to_stdout(const char * text, int len) {
    fwrite(text, 1, (size_t)len, stdout);
}
void (*host_output_hook)(const char * text, int len) = to_stdout;

/* CLS and COLOUR on a terminal: its own escape sequences. With the X
 * window up CLS is a graphics command (FASTGFX does one a frame), so only
 * the window is cleared; without it, the terminal too, and the colour the
 * window will open with is set. */
bool port_terminal_handle_cls(void) {
    if (!linux_display_shown()) to_stdout("\033[2J\033[H", 7);
    return false;
}

void port_terminal_emit_colour(int fg, int bg, int has_bg) {
    char buf[64];
    int n = snprintf(buf, sizeof buf, "\033[38;2;%d;%d;%dm",
                     (fg >> 16) & 0xff, (fg >> 8) & 0xff, fg & 0xff);
    if (n > 0 && (size_t)n < sizeof buf) to_stdout(buf, n);
    if (has_bg && bg == Option.DefaultBC) {
        to_stdout("\033[49m", 5);
    } else if (has_bg) {
        n = snprintf(buf, sizeof buf, "\033[48;2;%d;%d;%dm",
                     (bg >> 16) & 0xff, (bg >> 8) & 0xff, bg & 0xff);
        if (n > 0 && (size_t)n < sizeof buf) to_stdout(buf, n);
    }
}

/* MODE 1: native size (640x480); MODE 2: half size (320x240) pixel-doubled
 * 2x to fill the same screen (in 256 colours on the HDMI display). */
void cmd_mode(void) {
    int mode = getint(cmdline, 1, 2);
    linux_display_set_mode(mode);
}

/* QUIT: back to the shell. The exit handlers restore the terminal and
 * release the pins. */
void cmd_quit(void) {
    fflush(stdout);
    exit(0);
}

/* ------------------------------------------------------------------ */
/* The console: the terminal's size, kept up to date.                  */
/* ------------------------------------------------------------------ */

static void set_console_size(int cols, int rows) {
    if (cols <= 0) cols = 80;
    if (rows <= 0) rows = 24;
    if (cols > 127) cols = 127;
    if (rows > 127) rows = 127;
    Option.Width = cols;
    Option.Height = rows;
}

static void follow_terminal_size(int force) {
    if (!force && !linux_terminal_resized) return;
    int rows, cols;
    if (linux_terminal_size(&rows, &cols) != 0) return;
    int w = Option.Width, h = Option.Height;
    set_console_size(cols, rows);
    if (Option.Width != w || Option.Height != h) host_options_snapshot();
}

static void poll_hook(void) {
    follow_terminal_size(0);
    linux_audio_service();
}

static void memory_backing_init(void) {
    memset(flash_prog_buf, 0, MAX_PROG_SIZE);
    memset(flash_prog_buf + MAX_PROG_SIZE, 0xFF, MAX_PROG_SIZE);
    flash_progmemory = flash_prog_buf;
}

static const mm_runtime_adapter boot_adapter = {
    .name = "linux_rp2350",
    .memory_backing_init = memory_backing_init,
};

/* The X window's size: $GLASS's (WxH or WxHxDEPTH), or 640x480. */
static void configure_display(bool x11_only) {
    int w = 640, h = 480;
    const char * glass = getenv("GLASS");
    if (glass && *glass) {
        char * end;
        long gw = strtol(glass, &end, 10), gh = 0;
        if (*end == 'x') gh = strtol(end + 1, &end, 10);
        if (gw >= 80 && gw <= 2048 && gh >= 60 && gh <= 2048) {
            w = (int)gw;
            h = (int)gh;
        }
    }
    linux_display_configure("MMBasic", w, h, x11_only);
}

static int boot(int interactive, bool x11_only) {
    if (mmbasic_runtime_init_common(&boot_adapter,
                                    MMBASIC_RUNTIME_INIT_FLAG_LOAD_OPTIONS |
                                        MMBASIC_RUNTIME_INIT_FLAG_INIT_BASIC |
                                        MMBASIC_RUNTIME_INIT_FLAG_INIT_HEAP |
                                        MMBASIC_RUNTIME_INIT_FLAG_CLEAR_ERROR) != 0)
        return -1;

    Option.DISPLAY_CONSOLE = 0;
    OptionConsole = 1; /* the serial console, which is stdout */
    gui_font = 0x01;
    gui_font_width = 8;
    gui_font_height = 12;
    Option.Tab = 4;
    Option.DefaultFont = 0x01;
    set_console_size(80, 24);
    Option.DefaultFC = 0xFFFFFF;
    Option.DefaultBC = 0x000000;
    gui_fcolour = PromptFC = Option.DefaultFC;
    gui_bcolour = PromptBC = Option.DefaultBC;

    configure_display(x11_only);
    mmbasic_runtime_port_begin();
    host_runtime_poll_hook = poll_hook;
    host_runtime_wait_hook = linux_display_present; /* the prompt waiting on a pipe */
    follow_terminal_size(1);
    if (interactive) {
        linux_terminal_watch_size();
        MMBasic_PrintBanner();
        fflush(stdout);
        host_raw_mode_enter();
    } else if (isatty(0) && isatty(1)) {
        /* a program run from a terminal reads its keys too (INKEY$), and
         * Ctrl-C breaks it as at the prompt */
        host_raw_mode_enter();
    }
    linux_io_init();
    linux_terminal_release_on_exit();
    return 0;
}

/* ------------------------------------------------------------------ */
/* A program from the command line, or the prompt.                      */
/* ------------------------------------------------------------------ */

static char * read_file(const char * filename) {
    FILE * f = fopen(filename, "r");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char * source = size >= 0 ? malloc((size_t)size + 1) : NULL;
    if (!source) {
        fclose(f);
        return NULL;
    }
    size_t n = fread(source, 1, (size_t)size, f);
    source[n] = '\0';
    fclose(f);
    return source;
}

static void use_cwd_as_drive(void) {
    static char root[1024];
    if (getcwd(root, sizeof root) == NULL) strcpy(root, ".");
    host_sd_root = root;
}

static int run_script(const char * filename, int use_interpreter) {
    char * source = read_file(filename);
    if (!source) {
        fprintf(stderr, "mmbasic: cannot read %s: %s\n", filename, strerror(errno));
        return 2;
    }
    volatile int rc = 0; /* set across setjmp */
    use_cwd_as_drive();
    vm_host_fat_reset();
    vm_sys_file_reset();
    vm_sys_pin_reset();
    ClearRuntime(true);
    MMErrMsg[0] = '\0';
    MMerrno = 0;
    /* The exit status is 1 when the program ended on an error. The VM
     * catches its own run-time errors and returns, so MMErrMsg is checked
     * whichever way it comes back. */
    if (use_interpreter) {
        rc = mmbasic_runtime_run_source(NULL, source,
                                        MMBASIC_SOURCE_FLAGS_HOST_LOAD |
                                            MMBASIC_RUNTIME_RUN_FLAG_CLEAR_RUNTIME |
                                            MMBASIC_RUNTIME_RUN_FLAG_PREPARE_PROGRAM);
    } else if (setjmp(mark) == 0) {
        mark_armed = 1;
        bc_run_source_string(source, filename);
        rc = MMErrMsg[0] ? 1 : 0;
    } else {
        error_in_recovery = 0;
        rc = MMErrMsg[0] ? 1 : 0;
    }
    free(source);
    host_runtime_finish();
    fflush(stdout);
    /* what it drew stays up until a key or the close button */
    linux_display_hold();
    return rc;
}

static int run_prompt(void) {
    use_cwd_as_drive();
    host_repl_mode = 1;
    vm_host_fat_reset();
    vm_sys_file_reset();
    vm_sys_pin_reset();
    ClearRuntime(true);
    mmbasic_runtime_enter_repl(NULL, 0); /* returns only on exit */
    host_runtime_finish();
    return 0;
}

static void choose_options_file(const char * argv0) {
    const char * path = getenv("MMBASIC_OPTIONS");
    if (path && *path) {
        host_options_set_ini_path(path);
        return;
    }
    const char * home = getenv("HOME");
    if (home && *home) {
        char buf[1024];
        snprintf(buf, sizeof buf, "%s/.mmbasic.ini", home);
        host_options_set_ini_path(buf);
        return;
    }
    host_options_set_executable_path(argv0);
}

/* ATRANS reserves [0x11000020, data start) for the main thread's
 * fixed stack (128 KiB by default). Leave 16 KiB for libc and error
 * handling. Desktop musl's mapping probe cannot discover this bound. */
uintptr_t hal_stack_floor(void) {
    return 0x11000020u + 16 * 1024;
}

static void usage(const char * argv0) {
    printf("Usage: %s [--interp | --vm] [--x11] [program.bas]\n"
           "\n"
           "With no program, the MMBasic prompt (QUIT or Ctrl-D to leave).\n"
           "  --vm        run the program with the bytecode VM (the default)\n"
           "  --interp    run it with the interpreter\n"
           "  --x11       graphics in an X window, even on the HDMI display\n"
           "\n"
           "The current directory is drive A:. Options are saved in\n"
           "$MMBASIC_OPTIONS, or ~/.mmbasic.ini.\n",
           argv0);
}

int main(int argc, char ** argv) {
    const char * filename = NULL;
    int use_interpreter = 0;
    bool x11_only = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--interp") == 0) {
            use_interpreter = 1;
        } else if (strcmp(argv[i], "--vm") == 0) {
            use_interpreter = 0;
        } else if (strcmp(argv[i], "--x11") == 0) {
            x11_only = true;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            usage(argv[0]);
            return 0;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "mmbasic: unknown option %s (try --help)\n", argv[i]);
            return 2;
        } else if (!filename) {
            filename = argv[i];
        } else {
            fprintf(stderr, "mmbasic: one program at a time\n");
            return 2;
        }
    }

    choose_options_file(argc > 0 ? argv[0] : NULL);
    if (boot(filename == NULL, x11_only) != 0) return 1;
    return filename ? run_script(filename, use_interpreter) : run_prompt();
}
