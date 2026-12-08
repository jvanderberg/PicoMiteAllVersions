/*
 * esp32_peripheral_stubs.c — cmd_, fun_, AES_, GPS_, TCP_ symbols core
 * code references but ESP32 stdio scope doesn't expose. Most are no-op
 * bodies; a handful (cmd_pwm, cmd_Servo, cmd_setpin, fun_pin) route
 * through the VM's pin HAL (vm_sys_pin_) so virtual pin ops still work.
 *
 * Generated from ports/host_native/host_peripheral_stubs.c +
 * host_runtime.c via Step A inventory: 117 unique decls covering 124
 * sole-provider symbols. Verbatim copy with two rp2350 ifdefs collapsed
 * to the rp2040 form (cmd_pwm SYNC argc, cmd_setpin PWM mode list).
 *
 * Per the D-decouple plan: ESP32 owns its full port surface. This file
 * is the replacement for the cmd_/fun_/state symbols host_native used
 * to provide during early bring-up.
 */

#include <limits.h>
#include <setjmp.h>
#include "esp_heap_caps.h"
#include "esp_chip_info.h"
#include "esp_mac.h"
#include "esp_private/esp_clk.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lfs.h"
#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "shared/mmbasic/mm_info.h"
#include "shared/peripheral/i2c_config.h"
#include "OptionCommands.h"
#include "runtime/runtime.h"
#include "vm_sys_pin.h"
#include "hal/hal_gui_controls.h"
#include "hal/hal_time.h"
#include "esp32_board_profile.h"
#include "esp32_audio_options.h"
#include "esp32_touch_port.h"
#include "esp32_option_ext.h"
#include "bc_compile_option.h"

extern void port_print_supported_boards(void);
extern int port_factory_reset_board(unsigned char * p);
extern const char * port_pin_reserved_label(int pin);

/* MM.INFO(ID) chip prefix: this file is shared by every ESP32-family port,
 * so the name comes from the silicon, not a compile-time constant. */
static const char * esp32_chip_name(void) {
    esp_chip_info_t info;
    esp_chip_info(&info);
    switch (info.model) {
    case CHIP_ESP32:
        return "ESP32";
    case CHIP_ESP32S2:
        return "ESP32-S2";
    case CHIP_ESP32S3:
        return "ESP32-S3";
    case CHIP_ESP32C3:
        return "ESP32-C3";
    case CHIP_ESP32C6:
        return "ESP32-C6";
    default:
        return "ESP32";
    }
}

/* esp32_parse_pin_arg — converts a "GPn" textual pin argument (or raw pin
 * number) to the VM's internal pin index. Used by cmd_setpin / fun_pin and
 * the OPTION pin setters (SDCARD here, LCDPANEL in esp32_lcd_options.c). */
int esp32_parse_pin_arg(unsigned char * arg) {
    unsigned char * p = arg;
    skipspace(p);
    if ((p[0] == 'G' || p[0] == 'g') && (p[1] == 'P' || p[1] == 'p') && isdigit(p[2]))
        return codemap(getinteger(p + 2));
    return getinteger(p);
}

static const char * esp32_pin_state_label(int cfg) {
    switch (cfg) {
    case EXT_NOT_CONFIG:
        return "OFF";
    case EXT_DIG_IN:
        return "DIN";
    case EXT_DIG_OUT:
        return "DOUT";
    case EXT_ADCRAW:
        return "ARAW";
    default:
        return "Reserved";
    }
}

static int esp32_parse_gpio_info_pin_arg(unsigned char * arg) {
    unsigned char * p = arg;
    skipspace(p);
    int gpio = (p[0] == 'G' || p[0] == 'g') && (p[1] == 'P' || p[1] == 'p') && isdigit(p[2])
                   ? getinteger(p + 2)
                   : getinteger(p);
    if (gpio < 0 || gpio >= NBRPINS) return -1;
    return codemap(gpio);
}

static int esp32_touch_calibrate_option_setter(unsigned char * cmdline) {
    unsigned char * p = checkstring(cmdline, (unsigned char *)"TOUCH CALIBRATE");
    if (!p) return 0;
    int persist = 1;
    if (!Option.TOUCH_CAP)
        esp32_board_profile_reserve_touch_pins();
    if (!Option.TOUCH_CAP)
        error("Touch not configured (OPTION TOUCH)");
    if (checkstring(p, (unsigned char *)"DEFAULT")) {
        esp32_touch_port_set_default_calibration();
    } else if (checkstring(p, (unsigned char *)"OFF")) {
        esp32_touch_port_set_identity_calibration();
        persist = 0;
    } else {
        getargs(&p, 7, (unsigned char *)",");
        if (argc != 7) error("Argument count");
        Option.TOUCH_SWAPXY = 0;
        Option.TOUCH_XZERO = getinteger(argv[0]);
        Option.TOUCH_YZERO = getinteger(argv[2]);
        Option.TOUCH_XSCALE = getnumber(argv[4]) / 10000.0f;
        Option.TOUCH_YSCALE = getnumber(argv[6]) / 10000.0f;
    }
    if (persist) SaveOptions();
    return 1;
}

static void esp32_touch_calibrate_print_option(void) {
    if (!Option.TOUCH_CAP) return;
    char line[96];
    snprintf(line, sizeof(line), "OPTION TOUCH CALIBRATE %d,%d,%.0f,%.0f\r\n",
             Option.TOUCH_XZERO, Option.TOUCH_YZERO,
             (double)(Option.TOUCH_XSCALE * 10000.0f),
             (double)(Option.TOUCH_YSCALE * 10000.0f));
    MMPrintString(line);
}

int port_mminfo_touch_status(unsigned char * out_sret) {
    if (!Option.TOUCH_CS)
        strcpy((char *)out_sret, "Disabled");
    else if (!esp32_touch_port_is_ready())
        strcpy((char *)out_sret, "Not ready");
    else if (Option.TOUCH_XZERO == TOUCH_NOT_CALIBRATED)
        strcpy((char *)out_sret, "Not calibrated");
    else
        strcpy((char *)out_sret, "Ready");
    return 1;
}

/* PNG decoder + CMM2-program loader stubs. PNG support comes from
 * drivers/upng_sprite/ on Pico; not wired on ESP32 stdio. CMM2 program
 * loading is a different format from .bas — also out of scope. */
void LoadPNG(unsigned char * p) {
    (void)p;
    error("PNG not supported on this port");
}
int FileLoadCMM2Program(char * fname, bool message) {
    (void)fname;
    (void)message;
    return 0;
}

/* LIST PINS lists RP2350A GP pins; cmd_list refuses it on this board first. */
void ListPins(void) {
    error("Incompatible board, RP2350A only");
}

/* `RAM FILE LOAD <slot>, "name.bas"` reaches MemLoadProgram via the
 * shared cmd_psram. The real implementation lives in pico_sdk_common's
 * mem_writeblock.c for RP2350. ESP32 doesn't ship the legacy XIP flash
 * walker yet; stub it so the link resolves and surface the limit at
 * runtime if the user tries to use it. */
int MemLoadProgram(unsigned char * fname, unsigned char * ram) {
    (void)fname;
    (void)ram;
    error("RAM FILE LOAD not supported on this port");
    return 0;
}

/* OPTION LIST diagnostic dump — limited to the ESP32 stdio option
 * surface currently owned by this port. */
void printoptions(void) {
    extern void esp32_wifi_print_options(void);
    extern void esp32_vga_print_options(void);
    extern void esp32_usb_role_print_options(void);
    extern void esp32_lcd_print_options(void);
    extern void esp32_touch_print_options(void);
    esp32_board_profile_print_option();
    esp32_wifi_print_options();
    esp32_usb_role_print_options();
    esp32_audio_print_options();
    esp32_vga_print_options();
    esp32_lcd_print_options();
    esp32_touch_print_options();
    esp32_touch_calibrate_print_option();
    hal_gui_controls_print_options();
    i2c_config_print_option();
    option_print_common();
    if (Option.ColourCode == true) MMPrintString("OPTION COLOURCODE ON\r\n");
    if (Option.continuation) MMPrintString("OPTION CONTINUATION LINES ON\r\n");
    if (Option.Tab != 2) {
        char line[24];
        snprintf(line, sizeof(line), "OPTION TAB %d\r\n", Option.Tab);
        MMPrintString(line);
    }
    if (Option.SD_CS) {
        MMPrintString("OPTION SDCARD ");
        MMPrintString((char *)PinDef[Option.SD_CS].pinname);
        if (Option.SD_CLK_PIN) {
            MMPrintString(", ");
            MMPrintString((char *)PinDef[Option.SD_CLK_PIN].pinname);
            MMPrintString(", ");
            MMPrintString((char *)PinDef[Option.SD_MOSI_PIN].pinname);
            MMPrintString(", ");
            MMPrintString((char *)PinDef[Option.SD_MISO_PIN].pinname);
        }
        MMPrintString("\r\n");
    }
    /* PSRAM presence: the slab is set up by hal_psram_init() at boot
     * from heap_caps_aligned_alloc(MALLOC_CAP_SPIRAM). PSRAM_CS_PIN
     * is the rp2350 channel and stays at 0 on ESP32, so emit a
     * dedicated `OPTION PSRAM SIZE <MB>` line instead. Operators
     * read this to confirm the slab made it up; the realign smoke
     * harness pattern-matches on `OPTION PSRAM`. */
    if (PSRAMsize != 0) {
        unsigned mb = (unsigned)((uint32_t)PSRAMsize / (1024u * 1024u));
        if (mb == 0) mb = 1;
        char line[40];
        snprintf(line, sizeof(line), "OPTION PSRAM SIZE %u\r\n", mb);
        MMPrintString(line);
    }
}

/* OPEN COM:N peripheral stubs — UART comms not wired in stdio scope.
 * SerialOpen errors so user code gets feedback; the rest stay silent
 * because SerialRxStatus / SerialTxStatus are polled from FileIO.c
 * regardless of whether a COM port was opened. */
void SerialOpen(unsigned char * spec) {
    (void)spec;
    error("COM: not supported on this port");
}
void SerialClose(int comnbr) {
    (void)comnbr;
}
int SerialGetchar(int comnbr) {
    (void)comnbr;
    return -1;
}
unsigned char SerialPutchar(int comnbr, unsigned char c) {
    (void)comnbr;
    return c;
}
int SerialRxStatus(int comnbr) {
    (void)comnbr;
    return 0;
}
int SerialTxStatus(int comnbr) {
    (void)comnbr;
    return 0;
}

void AES_CBC_decrypt_buffer(void * ctx, uint8_t * buf, int len) {
    (void)ctx;
    (void)buf;
    (void)len;
}

void AES_CBC_encrypt_buffer(void * ctx, uint8_t * buf, int len) {
    (void)ctx;
    (void)buf;
    (void)len;
}

void AES_CTR_xcrypt_buffer(void * ctx, uint8_t * buf, int len) {
    (void)ctx;
    (void)buf;
    (void)len;
}

void AES_ECB_decrypt(void * ctx, uint8_t * buf) {
    (void)ctx;
    (void)buf;
}

void AES_ECB_encrypt(void * ctx, uint8_t * buf) {
    (void)ctx;
    (void)buf;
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

void cleanserver(void) {
    extern void port_web_clear_runtime_state(void);
    port_web_clear_runtime_state();
}

void close_tcpclient(void) {
    extern void esp32_tcp_client_close(void);
    esp32_tcp_client_close();
}

void cmd_adc(void) {}

void cmd_camera(void) {}

/* SSD1306-over-I²C framebuffer ops. The shared I²C bus driver's
 * InitDisplayI2C wires these to the DrawBuffer/DrawPixel function
 * pointers; ESP32 never selects an I²C OLED panel so the path is
 * unreached. The real bodies live in spi_lcd.c, which this port does
 * not link. */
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

void cmd_cfunction(void) {}

static void esp32_configure(unsigned char * p) {
    if (!*p) {
        ResetOptions(false);
        SaveOptions();
        printoptions();
        uSec(100000);
        _excep_code = RESET_COMMAND;
        SoftReset();
    } else {
        if (checkstring(p, (unsigned char *)"LIST")) {
            port_print_supported_boards();
            return;
        }
        if (port_factory_reset_board(p)) return;
        error("Invalid board for this firmware");
    }
}

void cmd_configure(void) {
    esp32_configure(cmdline);
}

void cmd_csubinterrupt(void) {}

void cmd_device(void) {}

void cmd_DHT22(void) {}

void cmd_ds18b20(void) {}

void cmd_endprogram(void) {}

void cmd_files_pump_console_key(int * c) {
    extern int esp32_console_read_byte_nonblock(void);
    extern int esp32_web_console_pop_key(void);
    extern int esp32_usb_keyboard_pop_key(void);

    /* FILES already calls ProcessWeb() before this hook. Consume the
     * resulting web/serial key directly instead of re-entering MMInkey()
     * and its own network poll from inside the pager loop. */
    if (*c == -1) {
        int k = esp32_web_console_pop_key();
        if (k == -1) k = esp32_usb_keyboard_pop_key();
        if (k == -1) k = esp32_console_read_byte_nonblock();
        if (k != -1)
            *c = k;
        else
            hal_time_sleep_us(10000); /* 10ms — don't peg a core */
    }
}

void cmd_files_restore_program_context(void) {}

void cmd_files_save_program_context(void) {}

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

void cmd_load_post_cleanup(void) {
    /* ESP32's source loader tokenises through the shared tknbuf, so a
     * plain LOAD cannot safely resume the immediate command buffer after
     * FileLoadProgram returns. Autorun has already redirected nextstmt to
     * ProgMemory; let that path fall through so LOAD "file",R starts the
     * freshly loaded program. */
    extern unsigned char * nextstmt;
    extern unsigned char * ProgMemory;
    if (nextstmt == ProgMemory) return;
    extern unsigned char inpbuf[];
    extern jmp_buf mark;
    mmbasic_runtime_post_load_longjmp(inpbuf, STRINGSIZE, mark);
}

void cmd_mouse(void) {}

void cmd_mov(void) {}

void cmd_nop(void) {}

void cmd_onewire(void) {}

/* OPTION SDCARD cs, clk, mosi, miso — configure a dedicated-SPI SD card on any
 * board, the same as the other PicoMite ports. Board profiles seed these pins
 * as defaults; this lets an unsupported board wire its own SD socket.
 * OPTION SDCARD DISABLE clears it. Like the Pico setter, this validates the
 * pins, then saves and reboots so the new wiring is reserved at boot. */
int esp32_sdcard_option_setter(unsigned char * cmdline) {
    unsigned char * tp = checkstring(cmdline, (unsigned char *)"SDCARD");
    if (!tp) return 0;
    if (CurrentLinePtr) error("Invalid in a program");
    if (checkstring(tp, (unsigned char *)"DISABLE")) {
        Option.SD_CS = 0;
        Option.SD_CLK_PIN = 0;
        Option.SD_MOSI_PIN = 0;
        Option.SD_MISO_PIN = 0;
        SaveOptions();
        _excep_code = RESET_COMMAND;
        SoftReset();
        return 1;
    }
    if (Option.SD_CS) error("SDcard already configured");
    getargs(&tp, 7, (unsigned char *)",");
    if (argc != 7) error("OPTION SDCARD cs, clk, mosi, miso");
    int pins[4];
    pins[0] = esp32_parse_pin_arg(argv[0]); /* CS */
    pins[1] = esp32_parse_pin_arg(argv[2]); /* CLK */
    pins[2] = esp32_parse_pin_arg(argv[4]); /* MOSI */
    pins[3] = esp32_parse_pin_arg(argv[6]); /* MISO */
    for (int i = 0; i < 4; i++) {
        if (pins[i] < 1 || pins[i] > NBRPINS || (PinDef[pins[i]].mode & UNUSED))
            error("Invalid pin");
        if (ExtCurrentConfig[pins[i]] != EXT_NOT_CONFIG)
            error("Pin %/| is in use", pins[i], pins[i]);
        for (int j = i + 1; j < 4; j++)
            if (pins[i] == pins[j]) error("Pin %/| is in use", pins[i], pins[i]);
    }
    Option.SD_CS = pins[0];
    Option.SD_CLK_PIN = pins[1];
    Option.SD_MOSI_PIN = pins[2];
    Option.SD_MISO_PIN = pins[3];
    SaveOptions();
    _excep_code = RESET_COMMAND;
    SoftReset();
    return 1;
}

void cmd_option(void) {
    extern int esp32_wifi_option_setter(unsigned char * cmdline);
    extern int esp32_vga_option_setter(unsigned char * cmdline);
    extern int esp32_usb_role_option_setter(unsigned char * cmdline);
    extern int esp32_lcdpanel_option_setter(unsigned char * cmdline);
    unsigned char * tp;
    if (checkstring(cmdline, (unsigned char *)"LIST")) {
        printoptions();
        return;
    }
    tp = checkstring(cmdline, (unsigned char *)"RESET");
    if (tp) {
        if (CurrentLinePtr) error("Invalid in a program");
        esp32_configure(tp);
        return;
    }
    extern int esp32_touch_option_setter(unsigned char * cmdline);
    if (esp32_usb_role_option_setter(cmdline)) return;
    if (esp32_audio_option_setter(cmdline)) return;
    if (esp32_vga_option_setter(cmdline)) return;
    if (esp32_touch_calibrate_option_setter(cmdline)) return;
    if (esp32_touch_option_setter(cmdline)) return;
    if (hal_gui_controls_option_set(cmdline)) return;
    if (esp32_lcdpanel_option_setter(cmdline)) return;
    if (esp32_sdcard_option_setter(cmdline)) return;
    if (option_command_handle_common(cmdline, false)) return;
    if (esp32_wifi_option_setter(cmdline)) return;
    error("Option not supported on this port");
}

void cmd_out(void) {}

void cmd_pin(void) {
    int pin = esp32_parse_pin_arg(cmdline);
    int value;
    while (*cmdline && tokenfunction(*cmdline) != op_equal) cmdline++;
    if (!*cmdline) error("Invalid syntax");
    cmdline++;
    if (!*cmdline) error("Invalid syntax");
    value = getinteger(cmdline);
    vm_sys_pin_write(pin, value);
}

void cmd_pio(void) {}

void cmd_PIOline(void) {}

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
    pin = esp32_parse_pin_arg(argv[0]);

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

/* External.c's pin reservation hook, routed onto the VM pin HAL. The
 * shared I²C bus driver calls ExtCfg to reserve / release SDA/SCL; the
 * EXT_COM_RESERVED reservation marker has no VM pin-mode and is a no-op
 * here. */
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

void cmd_sideset(void) {}

void cmd_spi(void) {}

void cmd_spi2(void) {}

void cmd_sync(void) {}

void cmd_update(void) {}

void cmd_wait(void) {}

void cmd_watchdog(void) {}

void cmd_wrap(void) {}

void cmd_wraptarget(void) {}

void disable_sd(void) {}

void disable_systemspi(void) {}

void fun_dev(void) {}

void fun_device(void) {
    sret = GetTempMemory(STRINGSIZE);
    strcpy((char *)sret, esp32_board_profile_device_name());
    CtoM(sret);
    targ = T_STR;
}

void fun_distance(void) {}

void fun_ds18b20(void) {}

void fun_GPS(void) {}

/* MM.INFO(ID) is answered by mminfo_board_key from the chip and its MAC. */
char id_out[12] = {0};

/* MM.INFO() keys this board answers its own way; the shared fun_info
 * answers the rest. */
int mminfo_board_key(unsigned char * ep) {
    extern lfs_t lfs;
    extern struct lfs_config pico_lfs_cfg;
    unsigned char * tp;
    if (checkstring(ep, (unsigned char *)"BOOT COUNT")) {
        iret = 0;
        targ = T_INT;
        return 1;
    }
    if (checkstring(ep, (unsigned char *)"CPUSPEED")) {
        IntToStr((char *)sret, (int64_t)esp_clk_cpu_freq(), 10);
        CtoM(sret);
        targ = T_STR;
        return 1;
    }
    if (FatFSFileSystem == 0 && checkstring(ep, (unsigned char *)"FREE SPACE")) {
        lfs_ssize_t used = lfs_fs_size(&lfs);
        if (used < 0) used = 0;
        iret = ((int64_t)pico_lfs_cfg.block_count - used) * pico_lfs_cfg.block_size;
        if (iret < 0) iret = 0;
        targ = T_INT;
        return 1;
    }
    if (FatFSFileSystem == 0 && checkstring(ep, (unsigned char *)"DISK SIZE")) {
        iret = (int64_t)pico_lfs_cfg.block_count * pico_lfs_cfg.block_size;
        targ = T_INT;
        return 1;
    }
    if (checkstring(ep, (unsigned char *)"ID")) {
        const char * chip = esp32_chip_name();
        uint8_t mac[6] = {0};
        if (esp_efuse_mac_get_default(mac) == ESP_OK) {
            snprintf((char *)sret, STRINGSIZE, "%s %02X:%02X:%02X:%02X:%02X:%02X",
                     chip, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        } else {
            strcpy((char *)sret, chip);
        }
        CtoM(sret);
        targ = T_STR;
        return 1;
    }
    if ((tp = checkstring(ep, (unsigned char *)"PIN"))) {
        int pin = esp32_parse_gpio_info_pin_arg(tp);
        const char * reserved = port_pin_reserved_label(pin);
        if (pin < 1 || pin > NBRPINS)
            strcpy((char *)sret, "Invalid");
        else if (reserved)
            strcpy((char *)sret, reserved);
        else if (PinDef[pin].mode & UNUSED)
            strcpy((char *)sret, "Invalid");
        else
            strcpy((char *)sret, esp32_pin_state_label(ExtCurrentConfig[pin] & 0xFF));
        CtoM(sret);
        targ = T_STR;
        return 1;
    }
    if (esp32_audio_mminfo(ep, sret, &targ)) return 1;
    return 0;
}

uintptr_t mminfo_stack_pointer(void) {
    return (uintptr_t)__builtin_frame_address(0);
}

/* PEEK() / POKE: no board keys beyond the shared ones, and no display
 * panel settings for POKE DISPLAY. */
int peek_board_key(int argc, unsigned char ** argv) {
    (void)argc;
    (void)argv;
    return 0;
}
int poke_board_key(int argc, unsigned char ** argv) {
    (void)argc;
    (void)argv;
    return 0;
}
int port_poke_display_panel(unsigned char * p) {
    (void)p;
    return 0;
}

void fun_pin(void) {
    int pin;
    pin = esp32_parse_pin_arg(ep);
    iret = vm_sys_pin_read(pin);
    targ = T_INT;
}

void fun_pio(void) {}

void fun_port(void) {}

void fun_pulsin(void) {}

void fun_spi(void) {}

void fun_spi2(void) {}

int GPSvalid = 0, GPSfix = 0, GPSadjust = 0, GPSsatellites = 0;

MMFLOAT GPSdop = 0, GPSaltitude = 0;

volatile char * volatile gpsbuf = NULL;

volatile char gpsbuf1[128] = {0};

int GPSchannel = 0;

volatile char gpscount = 0;

volatile int gpscurrent = 0;

char GPSdate[11] = {0};

MMFLOAT GPSlatitude = 0, GPSlongitude = 0, GPSspeed = 0, GPStrack = 0;

volatile int gpsmonitor = 0;

char GPStime[9] = {0};

uint8_t I2C0locked = 0;

uint8_t I2C1locked = 0;

uint8_t SPI0locked = 0;

uint8_t SPI1locked = 0;

/* RTC poll throttle counter the shared RTC code resets; no tick decrements
 * it on this port yet. */
volatile unsigned int clocktimer = 0;

unsigned char IgnorePIN = 0;

void initMouse0(int sensitivity) {
    (void)sensitivity;
}

int mmOWvalue = 0;

bool mouse0 = 0;

unsigned char * OnKeyGOSUB = NULL;

unsigned char * OnPS2GOSUB = NULL;

volatile int PS2code = 0;

unsigned char SPIatRisk = 0;

bool optionsuppressstatus = false;
