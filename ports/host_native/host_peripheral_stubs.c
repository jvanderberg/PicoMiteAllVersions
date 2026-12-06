/*
 * host_peripheral_stubs.c — no-op stubs for commands/functions tied to
 * hardware the host build doesn't carry (I2C, SPI, PWM, PIO, GPS, UART,
 * CPU-specific pins, IR, watchdog, AES, xregex, etc.).
 *
 * Every symbol either returns a safe zero, silently no-ops, or errors
 * out if the user invokes a clearly-unsupported command on host.
 *
 * cmd_pwm / cmd_Servo / cmd_setpin / fun_pin / fun_keydown are NOT
 * no-ops — they route through the VM's pin HAL (vm_sys_pin.c) so that
 * a host program can still address virtual "pins" for testing. The
 * real peripheral-driving branches compile out under MMBASIC_HOST.
 */

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "vm_sys_pin.h"
#include "host_fb.h"
#include "host_keys.h"
#include "host_time.h"
#include "SPI-LCD.h"
#include "OptionCommands.h"
#include "hal/hal_pwm.h"

/* host_parse_pin_arg converts a GPn textual pin argument (or a raw pin
 * number) to the VM's internal pin index. Used by cmd_setpin / fun_pin. */
static int host_parse_pin_arg(unsigned char * arg) {
    unsigned char * p = arg;
    skipspace(p);
    if ((p[0] == 'G' || p[0] == 'g') && (p[1] == 'P' || p[1] == 'p'))
        return codemap(getinteger(p + 2));
    return getinteger(p);
}

/* =========================================================================
 * cmd_* no-op stubs
 *
 * cmd_3D, cmd_arc, cmd_blit, cmd_blitmemory, cmd_box come from Draw.c.
 * cmd_autosave, cmd_chdir, cmd_close, cmd_copy, cmd_disk, cmd_edit,
 * cmd_editfile, cmd_files, cmd_flash, cmd_flush, cmd_kill, cmd_load,
 * cmd_mkdir, cmd_name, cmd_open, cmd_rmdir, cmd_save, cmd_seek, cmd_var
 * come from FileIO.c. cmd_date / cmd_time / cmd_timer / cmd_pause /
 * cmd_sort / cmd_longString come from mm_misc_shared.c.
 * ======================================================================= */
void cmd_adc(void) {}
void cmd_backlight(void) {}
void cmd_camera(void) {}
void cmd_cfunction(void) {}
void cmd_configure(void) {}
void cmd_cpu(void) {}
void cmd_csubinterrupt(void) {}
void cmd_device(void) {}
void cmd_DHT22(void) {}
void cmd_ds18b20(void) {}
void cmd_endprogram(void) {}
void cmd_in(void) {}
void cmd_ir(void) {}
void cmd_irq(void) {}
void cmd_irqclear(void) {}
void cmd_irqnowait(void) {}
void cmd_irqset(void) {}
void cmd_irqwait(void) {}
void cmd_jmp(void) {}
void cmd_keypad(void) {}
void cmd_label(void) {}
void cmd_lcd(void) {}
void cmd_library(void) {}
void cmd_mouse(void) {}
void cmd_mov(void) {}
void cmd_nop(void) {}
void cmd_onewire(void) {}
void cmd_option(void) {
    extern int port_web_option_setter(unsigned char * cmdline);
    extern int hal_gui_controls_option_set(unsigned char * cmdline);
    extern void printoptions(void);
    if (checkstring(cmdline, (unsigned char *)"LIST")) {
        printoptions();
        return;
    }
    if (option_command_handle_common(cmdline, false)) return;
    if (hal_gui_controls_option_set(cmdline)) return; /* OPTION GUI CONTROLS N (no-op on stub ports) */
    if (port_web_option_setter(cmdline)) return;
    error("Option not supported on this port");
}
void cmd_out(void) {}
void cmd_pio(void) {}
void cmd_PIOline(void) {}
static bool host_addr_in_range(uintptr_t a, const void * base, size_t len, size_t width) {
    uintptr_t lo;
    if (!base || width == 0 || len < width) return false;
    lo = (uintptr_t)base;
    return a >= lo && (a - lo) <= (len - width);
}

static bool host_addr_writable(uintptr_t a, size_t width) {
    return host_addr_in_range(a, MMHeap, (size_t)heap_memory_size, width) ||
           host_addr_in_range(a, g_vartbl, (size_t)MAXVARS * sizeof(struct s_vartbl), width);
}

static bool host_addr_readable(uintptr_t a, size_t width) {
    extern const uint8_t * flash_target_contents;
    extern const uint8_t * flash_progmemory;
    if (host_addr_writable(a, width)) return true;
    return host_addr_in_range(a, flash_target_contents, (size_t)MAXFLASHSLOTS * MAX_PROG_SIZE, width) ||
           host_addr_in_range(a, flash_progmemory, (size_t)MAX_PROG_SIZE, width);
}

static uintptr_t poke_address(unsigned char * p, size_t width) {
    uintptr_t a = (uintptr_t)getinteger(p);
    if (!host_addr_writable(a, width)) error("Address");
    return a;
}

static uintptr_t peek_address(unsigned char * p, size_t align, size_t width) {
    uintptr_t a = (uintptr_t)getinteger(p) & ~(uintptr_t)(align - 1);
    if (!host_addr_readable(a, width)) error("Address");
    return a;
}

/* POKE BYTE / SHORT / WORD / INTEGER / FLOAT addr, value, and POKE VAR
 * var, offset, byte: restricted to MMBasic-owned variable/heap storage so
 * a bad address raises an MMBasic error instead of corrupting the host. */
void cmd_poke(void) {
    unsigned char * p;
    uintptr_t a;
    getargs(&cmdline, 5, (unsigned char *)",");
    if ((p = checkstring(argv[0], (unsigned char *)"VAR"))) {
        void * pp;
        int64_t off;
        uintptr_t target;
        if (argc != 5) error("Argument count");
        pp = findvar(p, V_FIND | V_EMPTY_OK | V_NOFIND_ERR);
        if (g_vartbl[g_VarIndex].type & T_CONST) error("Cannot change a constant");
        off = getinteger(argv[2]);
        if (off < 0 || (uint64_t)off > SIZE_MAX) error("Number out of bounds");
        target = (uintptr_t)pp + (size_t)off;
        if (target < (uintptr_t)pp || !host_addr_writable(target, 1)) error("Address");
        *(unsigned char *)target = (unsigned char)getinteger(argv[4]);
        return;
    }
    if (argc != 3) error("Argument count");
    if ((p = checkstring(argv[0], (unsigned char *)"BYTE"))) {
        *(uint8_t *)poke_address(p, 1) = (uint8_t)getinteger(argv[2]);
        return;
    }
    if ((p = checkstring(argv[0], (unsigned char *)"SHORT"))) {
        a = poke_address(p, 2);
        if (a % 2) error("Address not divisible by 2");
        *(uint16_t *)a = (uint16_t)getinteger(argv[2]);
        return;
    }
    if ((p = checkstring(argv[0], (unsigned char *)"WORD"))) {
        a = poke_address(p, 4);
        if (a % 4) error("Address not divisible by 4");
        *(uint32_t *)a = (uint32_t)getinteger(argv[2]);
        return;
    }
    if ((p = checkstring(argv[0], (unsigned char *)"INTEGER"))) {
        a = poke_address(p, 8);
        if (a % 8) error("Address not divisible by 8");
        *(uint64_t *)a = (uint64_t)getinteger(argv[2]);
        return;
    }
    if ((p = checkstring(argv[0], (unsigned char *)"FLOAT"))) {
        a = poke_address(p, sizeof(MMFLOAT));
        if (a % 8) error("Address not divisible by 8");
        *(MMFLOAT *)a = getnumber(argv[2]);
        return;
    }
    error("Syntax");
}
void cmd_port(void) {}
void cmd_program(void) {}
void cmd_pull(void) {}
void cmd_pulse(void) {}
void cmd_push(void) {}

void cmd_set(void) {}

void cmd_setpin(void) {
    int pin;
    int mode = -1;
    int option = VM_PIN_OPT_NONE;

    getargs(&cmdline, 7, (unsigned char *)",");
    if (argc % 2 == 0 || argc < 3) error("Argument count");
    pin = host_parse_pin_arg(argv[0]);

    if (checkstring(argv[2], (unsigned char *)"OFF") || checkstring(argv[2], (unsigned char *)"0"))
        mode = VM_PIN_MODE_OFF;
    else if (checkstring(argv[2], (unsigned char *)"DIN"))
        mode = VM_PIN_MODE_DIN;
    else if (checkstring(argv[2], (unsigned char *)"DOUT"))
        mode = VM_PIN_MODE_DOUT;
    else if (checkstring(argv[2], (unsigned char *)"ARAW"))
        mode = VM_PIN_MODE_ARAW;
    else if (checkstring(argv[2], (unsigned char *)"PWM"))
        mode = VM_PIN_MODE_PWM_AUTO;
    else if (checkstring(argv[2], (unsigned char *)"PWM0A"))
        mode = VM_PIN_MODE_PWM0A;
    else if (checkstring(argv[2], (unsigned char *)"PWM0B"))
        mode = VM_PIN_MODE_PWM0B;
    else if (checkstring(argv[2], (unsigned char *)"PWM1A"))
        mode = VM_PIN_MODE_PWM1A;
    else if (checkstring(argv[2], (unsigned char *)"PWM1B"))
        mode = VM_PIN_MODE_PWM1B;
    else if (checkstring(argv[2], (unsigned char *)"PWM2A"))
        mode = VM_PIN_MODE_PWM2A;
    else if (checkstring(argv[2], (unsigned char *)"PWM2B"))
        mode = VM_PIN_MODE_PWM2B;
    else if (checkstring(argv[2], (unsigned char *)"PWM3A"))
        mode = VM_PIN_MODE_PWM3A;
    else if (checkstring(argv[2], (unsigned char *)"PWM3B"))
        mode = VM_PIN_MODE_PWM3B;
    else if (checkstring(argv[2], (unsigned char *)"PWM4A"))
        mode = VM_PIN_MODE_PWM4A;
    else if (checkstring(argv[2], (unsigned char *)"PWM4B"))
        mode = VM_PIN_MODE_PWM4B;
    else if (checkstring(argv[2], (unsigned char *)"PWM5A"))
        mode = VM_PIN_MODE_PWM5A;
    else if (checkstring(argv[2], (unsigned char *)"PWM5B"))
        mode = VM_PIN_MODE_PWM5B;
    else if (checkstring(argv[2], (unsigned char *)"PWM6A"))
        mode = VM_PIN_MODE_PWM6A;
    else if (checkstring(argv[2], (unsigned char *)"PWM6B"))
        mode = VM_PIN_MODE_PWM6B;
    else if (checkstring(argv[2], (unsigned char *)"PWM7A"))
        mode = VM_PIN_MODE_PWM7A;
    else if (checkstring(argv[2], (unsigned char *)"PWM7B"))
        mode = VM_PIN_MODE_PWM7B;
    else if (checkstring(argv[2], (unsigned char *)"I2C0SDA"))
        mode = VM_PIN_MODE_I2C0SDA;
    else if (checkstring(argv[2], (unsigned char *)"I2C0SCL"))
        mode = VM_PIN_MODE_I2C0SCL;
    else if (checkstring(argv[2], (unsigned char *)"I2C1SDA"))
        mode = VM_PIN_MODE_I2C1SDA;
    else if (checkstring(argv[2], (unsigned char *)"I2C1SCL"))
        mode = VM_PIN_MODE_I2C1SCL;
    else if (checkstring(argv[2], (unsigned char *)"UART0TX"))
        mode = VM_PIN_MODE_UART0TX;
    else if (checkstring(argv[2], (unsigned char *)"UART0RX"))
        mode = VM_PIN_MODE_UART0RX;
    else if (checkstring(argv[2], (unsigned char *)"UART1TX"))
        mode = VM_PIN_MODE_UART1TX;
    else if (checkstring(argv[2], (unsigned char *)"UART1RX"))
        mode = VM_PIN_MODE_UART1RX;
    else if (checkstring(argv[2], (unsigned char *)"SPI0RX"))
        mode = VM_PIN_MODE_SPI0RX;
    else if (checkstring(argv[2], (unsigned char *)"SPI0TX"))
        mode = VM_PIN_MODE_SPI0TX;
    else if (checkstring(argv[2], (unsigned char *)"SPI0SCK"))
        mode = VM_PIN_MODE_SPI0SCK;
    else if (checkstring(argv[2], (unsigned char *)"SPI1RX"))
        mode = VM_PIN_MODE_SPI1RX;
    else if (checkstring(argv[2], (unsigned char *)"SPI1TX"))
        mode = VM_PIN_MODE_SPI1TX;
    else if (checkstring(argv[2], (unsigned char *)"SPI1SCK"))
        mode = VM_PIN_MODE_SPI1SCK;
    /* Extra PWM slices exist only when the PWM HAL exposes them. */
    else if (hal_pwm_channels() > 8 && checkstring(argv[2], (unsigned char *)"PWM8A"))
        mode = VM_PIN_MODE_PWM8A;
    else if (hal_pwm_channels() > 8 && checkstring(argv[2], (unsigned char *)"PWM8B"))
        mode = VM_PIN_MODE_PWM8B;
    else if (hal_pwm_channels() > 9 && checkstring(argv[2], (unsigned char *)"PWM9A"))
        mode = VM_PIN_MODE_PWM9A;
    else if (hal_pwm_channels() > 9 && checkstring(argv[2], (unsigned char *)"PWM9B"))
        mode = VM_PIN_MODE_PWM9B;
    else if (hal_pwm_channels() > 10 && checkstring(argv[2], (unsigned char *)"PWM10A"))
        mode = VM_PIN_MODE_PWM10A;
    else if (hal_pwm_channels() > 10 && checkstring(argv[2], (unsigned char *)"PWM10B"))
        mode = VM_PIN_MODE_PWM10B;
    else if (hal_pwm_channels() > 11 && checkstring(argv[2], (unsigned char *)"PWM11A"))
        mode = VM_PIN_MODE_PWM11A;
    else if (hal_pwm_channels() > 11 && checkstring(argv[2], (unsigned char *)"PWM11B"))
        mode = VM_PIN_MODE_PWM11B;
    else
        error("Unsupported SETPIN mode");

    if (argc >= 5 && *argv[4]) {
        if (checkstring(argv[4], (unsigned char *)"PULLUP"))
            option = VM_PIN_OPT_PULLUP;
        else if (checkstring(argv[4], (unsigned char *)"PULLDOWN"))
            option = VM_PIN_OPT_PULLDOWN;
        else
            error("Unsupported SETPIN option");
    }
    vm_sys_pin_setpin(pin, mode, option);
}

void cmd_settick(void) {}
void cmd_sideset(void) {}
void cmd_spi(void) {}
void cmd_spi2(void) {}
void cmd_sync(void) {}
void cmd_update(void) {}
void cmd_wait(void) {}
void cmd_watchdog(void) {}
void cmd_wrap(void) {}
void cmd_wraptarget(void) {}
void cmd_WS2812(void) {}
void cmd_xmodem(void) {}

/* =========================================================================
 * fun_* no-op stubs
 *
 * fun_cwd / fun_dir / fun_eof / fun_inputstr / fun_loc / fun_lof come
 * from FileIO.c. fun_date / fun_datetime / fun_day / fun_epoch /
 * fun_format / fun_time / fun_timer / fun_LCompare / fun_LGetByte /
 * fun_LGetStr / fun_LInstr / fun_LLen come from mm_misc_shared.c.
 * ======================================================================= */
void fun_dev(void) {}
/* MM.DEVICE$: the port's name (HAL_PORT_DEVICE_NAME). */
void fun_device(void) {
    sret = GetTempMemory(STRINGSIZE);
    strcpy((char *)sret, HAL_PORT_DEVICE_NAME);
    CtoM(sret);
    targ = T_STR;
}
void fun_distance(void) {}
void fun_ds18b20(void) {}
void fun_GPS(void) {}

/* Host stub for MM.INFO(...). Handles the subset device programs reach for
 * on a screen-only build: geometry, current font metrics, and foreground/
 * background colour. Anything unsupported returns 0 so callers don't crash
 * — matrix.bas's `Const CHR_W = mm.info(fontwidth)` etc. needed real font
 * numbers instead of 0 (Const CHR_W = 0 meant every `print @(col_x, y)`
 * landed at column 0). */
void fun_info(void) {
    extern short gui_font_width, gui_font_height;
    extern int gui_fcolour, gui_bcolour;
    extern const uint8_t * flash_target_contents;
    extern int port_web_mminfo(unsigned char * ep, int64_t * out_iret,
                               unsigned char * out_sret, int * out_targ);
    unsigned char * tp;
    sret = GetTempMemory(STRINGSIZE);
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
    if ((tp = checkstring(ep, (unsigned char *)"FLASH ADDRESS"))) {
        /* uintptr_t round-trip — `(unsigned int)` would truncate the
         * pointer on 64-bit hosts and silently zero the upper bits. */
        iret = (int64_t)(uintptr_t)(flash_target_contents +
                                    (getint(tp, 1, MAXFLASHSLOTS) - 1) * MAX_PROG_SIZE);
        targ = T_INT;
        return;
    }
    if (port_web_mminfo(ep, &iret, sret, &targ)) return;
    iret = 0;
    targ = T_INT;
}

/* fun_keydown moved to MM_Misc.c — routes through hal_keyboard_* now. */

/* Minimal PEEK on host — enough to support flash-slot inspection from
 * test programs (PEEK(BYTE addr) / PEEK(INT8 addr) / WORD / SHORT /
 * INTEGER / FLOAT), and VARADDR, which gives the address those read
 * (and BLIT MEMORY draws from). On device the full PEEK lives in
 * MM_Misc.c with peripheral-bus subkeys (PIO, ADC, etc.); none of those
 * are reachable on host, so we keep this surface narrow. */
void fun_peek(void) {
    unsigned char * p;
    getargs(&ep, 3, (unsigned char *)",");
    if ((p = checkstring(argv[0], (unsigned char *)"VARADDR"))) {
        if (argc != 1) error("Syntax");
        iret = (int64_t)(uintptr_t)findvar(p, V_FIND | V_EMPTY_OK | V_NOFIND_ERR);
        targ = T_INT;
        return;
    }
    if ((p = checkstring(argv[0], (unsigned char *)"INT8")) ||
        (p = checkstring(argv[0], (unsigned char *)"BYTE"))) {
        if (argc != 1) error("Syntax");
        iret = *(unsigned char *)peek_address(p, 1, 1);
        targ = T_INT;
        return;
    }
    if ((p = checkstring(argv[0], (unsigned char *)"WORD"))) {
        if (argc != 1) error("Syntax");
        iret = *(uint32_t *)peek_address(p, 4, 4);
        targ = T_INT;
        return;
    }
    if ((p = checkstring(argv[0], (unsigned char *)"SHORT"))) {
        if (argc != 1) error("Syntax");
        iret = *(uint16_t *)peek_address(p, 2, 2);
        targ = T_INT;
        return;
    }
    if ((p = checkstring(argv[0], (unsigned char *)"INTEGER"))) {
        if (argc != 1) error("Syntax");
        iret = *(uint64_t *)peek_address(p, 8, 8);
        targ = T_INT;
        return;
    }
    if ((p = checkstring(argv[0], (unsigned char *)"FLOAT"))) {
        if (argc != 1) error("Syntax");
        fret = *(MMFLOAT *)peek_address(p, 8, sizeof(MMFLOAT));
        targ = T_NBR;
        return;
    }
    /* PEEK(addr) shorthand → byte read */
    if (argc == 1) {
        iret = *(unsigned char *)peek_address(argv[0], 1, 1);
        targ = T_INT;
        return;
    }
    error("Syntax");
}

void fun_pin(void) {
    int pin;
    pin = host_parse_pin_arg(ep);
    iret = vm_sys_pin_read(pin);
    targ = T_INT;
}

void fun_pio(void) {}
void fun_port(void) {}
void fun_pulsin(void) {}
void fun_spi(void) {}
void fun_spi2(void) {}
#if !HAL_PORT_HAS_GUICONTROLS
void fun_touch(void) {} /* WASM provides a real fun_touch in host_wasm_touch.c */
#endif

/* =========================================================================
 * Drawing stubs — Draw.c still references these transitively for
 * legacy device code paths that never fire on host.
 * ======================================================================= */
void UnloadFont(int f) {
    (void)f;
}

/* Host stub for FileLoadCMM2Program — only the rp2350 non-WEB path
 * in ports/pico_sdk_common/defines_loader.c has a real body; host
 * doesn't link that file. Commands.c::do_run calls this from its
 * CMM2mode branch; returning 0 is the failure sentinel the caller
 * already handles. */
int FileLoadCMM2Program(char * fname, bool message) {
    (void)fname;
    (void)message;
    return 0;
}
/* setmode stub moved to drivers/vga_pio/vga_ops_stub.c (which host
 * links as part of the CORE_SRCS) so Commands.c / Draw.c can call it
 * without a target-macro gate. */
/* copyframetoscreen: host has no LCD to push to — this stub covers
 * Draw.c's docompressed / cmd_blitmemory fallback paths that run on
 * every target but are guarded at runtime by a NULL buffer check. */
void copyframetoscreen(uint8_t * s, int xstart, int xend, int ystart, int yend, int odd) {
    (void)s;
    (void)xstart;
    (void)xend;
    (void)ystart;
    (void)yend;
    (void)odd;
}
void copybuffertoscreen(unsigned char * s, int lx, int ly, int hx, int hy) {
    (void)s;
    (void)lx;
    (void)ly;
    (void)hx;
    (void)hy;
}
void merge(uint8_t colour) {
    (void)colour;
}
void blitmerge(int x0, int y0, int w, int h, uint8_t colour) {
    (void)x0;
    (void)y0;
    (void)w;
    (void)h;
    (void)colour;
}
/* cmd_blit MERGE calls setframebuffer + hal_display_merge_post_blit_bg;
 * host gets here via the dead branch after has_pipeline() returns 0. */
void setframebuffer(void) {}

/* SSD1306-over-I²C framebuffer ops. I2C.c's InitDisplayI2C wires these
 * to the DrawBuffer/DrawPixel function pointers, but host never selects
 * an I²C OLED panel so the path is unreached; the stubs satisfy the
 * link. */
void DrawRectangleMEM(int x1, int y1, int x2, int y2, int c) {
    (void)x1;
    (void)y1;
    (void)x2;
    (void)y2;
    (void)c;
}
void DrawBitmapMEM(int x1, int y1, int width, int height, int scale, int fc, int bc, unsigned char * bitmap) {
    (void)x1;
    (void)y1;
    (void)width;
    (void)height;
    (void)scale;
    (void)fc;
    (void)bc;
    (void)bitmap;
}
void DrawBufferMEM(int x1, int y1, int x2, int y2, unsigned char * p) {
    (void)x1;
    (void)y1;
    (void)x2;
    (void)y2;
    (void)p;
}
void ReadBufferMEM(int x1, int y1, int x2, int y2, unsigned char * buff) {
    (void)x1;
    (void)y1;
    (void)x2;
    (void)y2;
    (void)buff;
}
void DrawPixelMEM(int x1, int y1, int c) {
    (void)x1;
    (void)y1;
    (void)c;
}

/* =========================================================================
 * SPI / Serial / Audio stubs
 * ======================================================================= */
void spi_write_command(unsigned char data) {
    (void)data;
}
void spi_write_data(unsigned char data) {
    (void)data;
}
unsigned char SerialPutchar(int comnbr, unsigned char c) {
    (void)comnbr;
    (void)c;
    return c;
}
void WriteComand(int cmd) {
    (void)cmd;
}
void WriteData(int data) {
    (void)data;
}
void SPIClose(void) {}
void SPI2Close(void) {}

void SerialOpen(unsigned char * spec) {
    (void)spec;
    error("COM: not supported on host");
}
void SerialClose(int comnbr) {
    (void)comnbr;
}
int SerialGetchar(int comnbr) {
    (void)comnbr;
    return -1;
}
int SerialRxStatus(int comnbr) {
    (void)comnbr;
    return 0;
}
int SerialTxStatus(int comnbr) {
    (void)comnbr;
    return 0;
}
void disable_audio(void) {}

/* =========================================================================
 * GPS globals — FileIO.c externs them for DATE$/TIME$ with GPS=N.
 * ======================================================================= */
volatile char gpsbuf1[128] = {0};
volatile char gpsbuf2[128] = {0};
volatile char * volatile gpsbuf = NULL;
volatile char gpscount = 0;
volatile int gpscurrent = 0;
volatile int gpsmonitor = 0;
MMFLOAT GPSlatitude = 0, GPSlongitude = 0, GPSspeed = 0, GPStrack = 0;
MMFLOAT GPSdop = 0, GPSaltitude = 0;
int GPSvalid = 0, GPSfix = 0, GPSadjust = 0, GPSsatellites = 0;
char GPStime[9] = {0};
char GPSdate[11] = {0};

/* =========================================================================
 * Memory / regex / AES stubs
 * ======================================================================= */
/* An address from the program (PEEK(VARADDR ...) / MM.INFO(FLASH ADDRESS)
 * gives them). These return 32 bits, as on the device: on 64-bit hosts an
 * address that doesn't fit, or any address outside MMBasic's own storage,
 * is an error rather than a crash. */
unsigned int GetPeekAddr(unsigned char * p) {
    uintptr_t a = (uintptr_t)getinteger(p);
    if (a != (uintptr_t)(unsigned int)a || !host_addr_readable(a, 1)) error("Address");
    return (unsigned int)a;
}
unsigned int GetPokeAddr(unsigned char * p) {
    uintptr_t a = (uintptr_t)getinteger(p);
    if (a != (uintptr_t)(unsigned int)a || !host_addr_writable(a, 1)) error("Address");
    return (unsigned int)a;
}
unsigned char * GetIntAddress(unsigned char * p) {
    if (isnamestart((uint8_t)*p)) {
        int i = FindSubFun(p, 0);
        if (i == -1) return findlabel(p);
        return subfun[i];
    }
    return findline(getinteger(p), true);
}
int64_t * GetReceiveDataBuffer(unsigned char * p, unsigned int * nbr) {
    (void)p;
    (void)nbr;
    return NULL;
}
uint32_t getFreeHeap(void) {
    return 0;
}

int xregcomp(void * preg, const char * pattern, int cflags) {
    (void)preg;
    (void)pattern;
    (void)cflags;
    return -1;
}
int xregexec(void * preg, const char * string, int nmatch, void * pmatch, int eflags) {
    (void)preg;
    (void)string;
    (void)nmatch;
    (void)pmatch;
    (void)eflags;
    return -1;
}
void xregfree(void * preg) {
    (void)preg;
}

void AES_init_ctx(void * ctx, const uint8_t * key) {
    (void)ctx;
    (void)key;
}
void AES_init_ctx_iv(void * ctx, const uint8_t * key, const uint8_t * iv) {
    (void)ctx;
    (void)key;
    (void)iv;
}
void AES_ECB_encrypt(void * ctx, uint8_t * buf) {
    (void)ctx;
    (void)buf;
}
void AES_ECB_decrypt(void * ctx, uint8_t * buf) {
    (void)ctx;
    (void)buf;
}
void AES_CBC_encrypt_buffer(void * ctx, uint8_t * buf, int len) {
    (void)ctx;
    (void)buf;
    (void)len;
}
void AES_CBC_decrypt_buffer(void * ctx, uint8_t * buf, int len) {
    (void)ctx;
    (void)buf;
    (void)len;
}
void AES_CTR_xcrypt_buffer(void * ctx, uint8_t * buf, int len) {
    (void)ctx;
    (void)buf;
    (void)len;
}

/* =========================================================================
 * External.c / GPIO / interrupt stubs
 * ======================================================================= */
void PinSetBit(int pin, unsigned int offset) {
    (void)pin;
    (void)offset;
}
unsigned int GetPinStatus(int pin) {
    (void)pin;
    return 0;
}
int GetPinBit(int pin) {
    (void)pin;
    return 0;
}
void WriteCoreTimer(unsigned long timeset) {
    (void)timeset;
}
unsigned long ReadCoreTimer(void) {
    return 0;
}
uint64_t readusclock(void) {
    return host_time_us_64();
}
void writeusclock(uint64_t timeset) {
    (void)timeset;
}
uint64_t readIRclock(void) {
    return 0;
}
void writeIRclock(uint64_t timeset) {
    (void)timeset;
}
void initExtIO(void) {}

void ExtCfg(int pin, int cfg, int option) {
    if (cfg == EXT_NOT_CONFIG) {
        vm_sys_pin_setpin(pin, VM_PIN_MODE_OFF, VM_PIN_OPT_NONE);
    } else if (cfg == EXT_DIG_IN) {
        int vm_option = VM_PIN_OPT_NONE;
        if (option == CNPUSET)
            vm_option = VM_PIN_OPT_PULLUP;
        else if (option == CNPDSET)
            vm_option = VM_PIN_OPT_PULLDOWN;
        vm_sys_pin_setpin(pin, VM_PIN_MODE_DIN, vm_option);
    } else if (cfg == EXT_DIG_OUT) {
        vm_sys_pin_setpin(pin, VM_PIN_MODE_DOUT, VM_PIN_OPT_NONE);
    } else if (cfg == EXT_ADCRAW) {
        vm_sys_pin_setpin(pin, VM_PIN_MODE_ARAW, VM_PIN_OPT_NONE);
    }
}
void ExtSet(int pin, int val) {
    vm_sys_pin_write(pin, val);
}
int64_t ExtInp(int pin) {
    return vm_sys_pin_read(pin);
}
int IsInvalidPin(int pin) {
    (void)pin;
    return 1;
}
unsigned long ReadCount5(void) {
    return 0;
}
void WriteCount5(unsigned long timeset) {
    (void)timeset;
}
/* Host has no backlight to drive; the stub just consumes the args.
 * The non-keypad signature is the canonical one — keypad ports
 * provide their own setBacklight via picocalc_features_real.c. */
void setBacklight(int level, int frequency) {
    (void)level;
    (void)frequency;
}

/* SPI byte-exchange function pointer — defined in mmc_stm32.c on
 * device ports, never assigned on host. The MEM332 stub's
 * GetLineILI9341 fallback would dereference it; provide a do-nothing
 * default so the link succeeds. The function is never called on
 * host because the runtime never sets DISPLAY_TYPE to ILI9341. */
typedef unsigned char BYTE;
static BYTE host_xchg_byte_noop(BYTE data_out) {
    (void)data_out;
    return 0;
}
BYTE (*xchg_byte)(BYTE data_out) = host_xchg_byte_noop;
void gpio_callback(uint gpio, uint32_t events) {
    (void)gpio;
    (void)events;
}
int CheckPin(int pin, int action) {
    (void)pin;
    (void)action;
    return 0;
}
void CallCFuncInt1(void) {}
void CallCFuncInt2(void) {}
void CallCFuncInt3(void) {}
void CallCFuncInt4(void) {}
void IrInit(void) {}
void IrReset(void) {}
void IRSendSignal(int pin, int half_cycles) {
    (void)pin;
    (void)half_cycles;
}
void TM_EXTI_Handler_5(char * buf, uint32_t events) {
    (void)buf;
    (void)events;
}
int KeypadCheck(void) {
    return 0;
}
int codecheck(unsigned char * line) {
    (void)line;
    return 0;
}
int getslice(int pin) {
    (void)pin;
    return 0;
}
void setpwm(int pin, int * PWMChannel, int * PWMSlice, MMFLOAT frequency, MMFLOAT duty) {
    (void)pin;
    (void)PWMChannel;
    (void)PWMSlice;
    (void)frequency;
    (void)duty;
}

/* =========================================================================
 * Terminal / misc stubs
 * ======================================================================= */
void setterminal(int height, int width) {
    (void)height;
    (void)width;
}
void OtherOptions(void) {}
void disable_sd(void) {}
void disable_systemspi(void) {}
void mT4IntEnable(int status) {
    (void)status;
}
void InitReservedIO(void) {}

void DisplayNotSet(void) {}
void ScrollLCDSPISCR(int lines) {
    (void)lines;
}
void Display_Refresh(void) {}

void cmd_guiBasic(void) {}

/* =========================================================================
 * Display-table placeholder — DISPLAY_TYPE is DISP_USER on host so
 * display_details[] is never indexed in practice, but Draw.c references
 * the symbol. BmpDecoder.c (BMP_bDecode / BMP_bDecode_memory /
 * BDEC_bReadHeader) is now linked into the host build directly; the
 * earlier error-stubs were removed.
 * ======================================================================= */
const struct Displays display_details[1] = {{.ref = 0, .name = {0}, .speed = 0, .horizontal = 0, .vertical = 0, .bits = 0, .buffered = 0, .CPOL = 0, .CPHASE = 0}};

/* PSRAM-cache save/restore now lives behind hal_psram.h; the host build
 * pulls in drivers/psram_heap/hal_psram_stub.c which provides no-op
 * bodies for hal_psram_save_settings / _restore_settings and the
 * cache_sync / nocache_alias entry points. */

/* Per-port factory-default Option setup. Real implementations live in
 * ports/<board>/port_defaults.c; host doesn't pre-set hardware-tied pins
 * (LCD_CS, AUDIO_L, …) because none of them mean anything. */
void port_set_default_options(void) {}

int startupcomplete = 0;

void port_runtime_abort_dma(void) {}
void port_runtime_disable_watchdog(void) {}

/* PSRAMsize / PSRAMbase are extern'd unconditionally in
 * Hardware_Includes.h and read as runtime values by MMBasic.c (the
 * PSRAM-range check in ClearVars) and Memory.c; PicoMite.c defines
 * them on device. Host has no PSRAM, so both stay 0 and the
 * `if (PSRAMsize)` guards in core code keep the PSRAM paths dormant. */
uint32_t PSRAMsize = 0;
uintptr_t PSRAMbase = 0;

/* PWM-slice claim for the PicoCalc keyboard-backlight LED, owned by
 * drivers/sd_spi/mmc_stm32.c on device. Host doesn't link that
 * driver; stub to the "unclaimed" sentinel so vm_sys_pin.c's
 * `slice == KeyboardlightSlice` check is a no-op on host. */
int KeyboardlightSlice = -1;

/* MMBasic_REPL.c WiFi-init hook is a no-op on host (no WiFi stack).
 * port_repl_post_clear_display_refresh is provided by
 * drivers/display_merge/display_merge_stub.c, which the host build
 * also links. */
void port_repl_wifi_arch_init_and_connect(void) {}

/* OPTION LIST keyboard-section printers. Host has no keyboard
 * hardware, so both hooks are no-ops. */
void port_print_kb_layout(void) {}
void port_print_kb_repeat(void) {}

/* LoadPNG promoted to a universal symbol in batch 18 (FileIO.c calls
 * it unconditionally now); host has no upng-class decoder so the stub
 * matches the rp2040 "PNG not supported" behaviour. */
void LoadPNG(unsigned char * p) {
    (void)p;
    error("PNG not supported on this port");
}

/* MM_Misc.c batch-18 hooks — host. No physical bus, all stubs. */
void port_print_system_spi(void) {}
void port_disable_sd_release_system_spi(void) {}
int port_setter_sdcard_combined_cs(unsigned char * tp) {
    (void)tp;
    return 0;
}
void port_setter_sdcard_argc_check(int argc) {
    (void)argc;
}
int port_setter_sdcard_via_system_spi(int p1, int p2, int p3) {
    (void)p1;
    (void)p2;
    (void)p3;
    return 0;
}
int port_mminfo_lcdpanel(unsigned char * ep, unsigned char * sret, int * t) {
    (void)ep;
    (void)sret;
    (void)t;
    return 0;
}
int port_mminfo_lcd320(unsigned char * ep, int64_t * iret, int * t) {
    (void)ep;
    (void)iret;
    (void)t;
    return 0;
}

/* Host doesn't have a port_audio_default_pwm_slice / port_chip_variant_suffix
 * caller (MM_Misc.c is gated to !MMBASIC_HOST). Stubs not needed. */
