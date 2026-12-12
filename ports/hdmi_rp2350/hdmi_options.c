#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "hdmi_options.h"
#include "audio_option_common.h"
#include "tusb.h"
#include "pico/bootrom.h"

void cmd_update(void) {
    reset_usb_boot(0, 0);
}

/* Latch ownership once. OPTION changes, resets and repeated LoadOptions()
 * must never activate a driver whose storage is live BASIC memory. */
static bool wifi_enabled, usb_console, cdc_ready;
bool port_radio_enabled(void) {
    return wifi_enabled;
}
bool hdmi_usb_console(void) {
    return usb_console;
}

extern unsigned char __hdmi_wifi_start[], __hdmi_hid_start[], __hdmi_hid_end[];

void port_configure_boot_memory(void) {
    _Static_assert(HAL_PORT_HEAP_EXTRA_BYTES == 65536, "Match the HDMI linker budget");
    wifi_enabled = HDMI_WIFI_ENABLED;
    usb_console = !HDMI_USB_HOST;
    if (wifi_enabled) {
        /* Some pin setters consult ExtCurrentConfig directly. */
        for (int pin = 41; pin <= 44; pin++) ExtCurrentConfig[pin] = EXT_BOOT_RESERVED;
    } else {
        MMHeap = __hdmi_wifi_start;
        heap_memory_size += (uintptr_t)AllMemory - (uintptr_t)MMHeap;
    }
    if (usb_console) {
        heap_memory_size += (uintptr_t)__hdmi_hid_end - (uintptr_t)__hdmi_hid_start;
    }
    if (Option.PSRAM_CS_PIN) {
        psmap = (unsigned int *)MMHeap;
        MMHeap += psmap_size_bytes;
        heap_memory_size -= psmap_size_bytes;
    }
    /* 400x300x16 leaves a half page. Keep allocation and video page-aligned. */
    heap_memory_size &= ~(PAGESIZE - 1);
    FRAMEBUFFER = MMHeap + heap_memory_size + 256;
    WriteBuf = DisplayBuf = LayerBuf = FrameBuf = SecondLayer = SecondFrame = FRAMEBUFFER;
}

/* The HDMI port owns these bytes of Option.extensions. OFF moves the
 * active pin assignments here. ResetOptions clears both sets. Use the
 * same saved-option layout regardless of which drivers are running. */
enum { SD_SAVED = 0,
       AUDIO_SAVED = 8 };
static bool audio_configured(void) {
    return Option.AUDIO_L || Option.AUDIO_CLK_PIN || Option.audio_i2s_bclk;
}

uint32_t port_program_capacity(void) {
    return MAX_PROG_SIZE;
}

void port_memory_report_extra(void) {
    MMPrintString("\r\nOn-chip BASIC heap: ");
    PInt(heap_memory_size);
    MMPrintString(" bytes\r\n");
}

void port_print_boot_options(void) {
    MMPrintString(!HDMI_USB_HOST ? "OPTION USB CONSOLE\r\n" : "OPTION USB KEYBOARD\r\n");
    MMPrintString(!HDMI_WIFI_ENABLED ? "OPTION WIFI OFF\r\n" : "OPTION WIFI ON\r\n");
    if (!Option.SD_CS && Option.extensions[SD_SAVED]) MMPrintString("OPTION SDCARD OFF\r\n");
    if (!audio_configured() && Option.extensions[AUDIO_SAVED]) MMPrintString("OPTION AUDIO OFF\r\n");
}

static void require_free_pin(int pin) {
    if (!pin) return;
    CheckPin(pin, 0);
    if (ExtCurrentConfig[pin] != EXT_NOT_CONFIG) error("Pin %/| is in use", pin, pin);
}

// Mirror the boot drivers' hardware SPI selection. Dedicated bit-bang
// SD wiring does not own a controller, even on SPI-capable pins.
static void require_free_spi(int clk, int tx, int rx) {
    if (!clk || !tx) return;
    if ((SPI0locked && (PinDef[clk].mode & SPI0SCK) && (PinDef[tx].mode & SPI0TX) &&
         (!rx || (PinDef[rx].mode & SPI0RX))) ||
        (SPI1locked && (PinDef[clk].mode & SPI1SCK) && (PinDef[tx].mode & SPI1TX) &&
         (!rx || (PinDef[rx].mode & SPI1RX))))
        error("SPI channel already in use");
}

static void toggle_sd(bool on) {
    unsigned char * saved = &Option.extensions[SD_SAVED];
    if (on == !!Option.SD_CS) return;
    if (!on) {
        saved[0] = Option.SD_CS;
        saved[1] = Option.SD_CLK_PIN;
        saved[2] = Option.SD_MOSI_PIN;
        saved[3] = Option.SD_MISO_PIN;
        Option.SD_CS = Option.SD_CLK_PIN = Option.SD_MOSI_PIN = Option.SD_MISO_PIN = 0;
        if (!saved[1]) {
            /* Hardware SPI was set up for this card. A dedicated bit-bang
             * card leaves any independent SYSTEM SPI bus untouched. */
            saved[4] = Option.SYSTEM_CLK;
            saved[5] = Option.SYSTEM_MOSI;
            saved[6] = Option.SYSTEM_MISO;
            Option.SYSTEM_CLK = Option.SYSTEM_MOSI = Option.SYSTEM_MISO = 0;
        }
        return;
    }
    if (!saved[0]) error("Configure SDCARD pins first");
    for (int i = 0; i < 4; i++) require_free_pin(saved[i]);
    if (!saved[1]) {
        if (Option.SYSTEM_CLK) error("System SPI in use");
        for (int i = 4; i < 7; i++) require_free_pin(saved[i]);
        require_free_spi(saved[4], saved[5], saved[6]);
        Option.SYSTEM_CLK = saved[4];
        Option.SYSTEM_MOSI = saved[5];
        Option.SYSTEM_MISO = saved[6];
    }
    Option.SD_CS = saved[0];
    Option.SD_CLK_PIN = saved[1];
    Option.SD_MOSI_PIN = saved[2];
    Option.SD_MISO_PIN = saved[3];
    memset(saved, 0, 7);
}

static void toggle_audio(bool on) {
    unsigned char * saved = &Option.extensions[AUDIO_SAVED];
    unsigned char * pins[] = {
        &Option.AUDIO_L, &Option.AUDIO_R, &Option.AUDIO_CLK_PIN, &Option.AUDIO_CS_PIN,
        &Option.AUDIO_MOSI_PIN, &Option.AUDIO_MISO_PIN, &Option.AUDIO_DCS_PIN,
        &Option.AUDIO_DREQ_PIN, &Option.AUDIO_RESET_PIN, &Option.audio_i2s_data,
        &Option.audio_i2s_bclk};
    const int count = sizeof(pins) / sizeof(pins[0]);
    if (on == audio_configured()) return;
    if (!on) {
        saved[0] = Option.AUDIO_SLICE + 1;
        for (int i = 0; i < count; i++) saved[i + 1] = *pins[i];
        saved[count + 1] = audio_option_i2s_lrck_pin();
        audio_option_clear_common_fields(AUDIO_OPTION_SLICE_DISABLED);
        return;
    }
    if (!saved[0]) error("Configure AUDIO pins first");
    for (int i = 1; i <= count + 1; i++) require_free_pin(saved[i]);
    require_free_spi(saved[3], saved[5], 0); // AUDIO_CLK_PIN, AUDIO_MOSI_PIN
    Option.AUDIO_SLICE = saved[0] - 1;
    for (int i = 0; i < count; i++) *pins[i] = saved[i + 1];
    memset(saved, 0, count + 2);
}

int port_boot_option(unsigned char * line) {
    unsigned char * arg;
    if (!usb_console && (checkstring(line, (unsigned char *)"PS2 PINS") ||
                         checkstring(line, (unsigned char *)"KEYBOARD PINS") ||
                         checkstring(line, (unsigned char *)"MOUSE")))
        error("Use OPTION USB CONSOLE first");
    if ((arg = checkstring(line, (unsigned char *)"USB"))) {
        if (CurrentLinePtr) error("Invalid in a program");
        if (!strcasecmp((char *)arg, "KEYBOARD")) {
            if (Option.KeyboardConfig || Option.MOUSE_CLOCK)
                error("Disable PS/2 keyboard and mouse first");
            HDMI_USB_HOST = 1;
        } else if (!strcasecmp((char *)arg, "CONSOLE") || !strcasecmp((char *)arg, "CDC"))
            HDMI_USB_HOST = 0;
        else
            error("Syntax");
    } else if ((arg = checkstring(line, (unsigned char *)"WIFI"))) {
        if (CurrentLinePtr) error("Invalid in a program");
        bool disable = !strcasecmp((char *)arg, "OFF") || !strcasecmp((char *)arg, "DISABLE");
        bool enable = !strcasecmp((char *)arg, "ON") || !strcasecmp((char *)arg, "ENABLE");
        if (!disable && !enable) {
            if (!wifi_enabled) error("Use OPTION WIFI ON first");
            return 0; /* existing SSID, password and optional addresses */
        }
        if (enable && !wifi_enabled) {
            for (int pin = 41; pin <= 44; pin++) require_free_pin(pin);
        }
        HDMI_WIFI_ENABLED = enable;
    } else {
        bool sd = (arg = checkstring(line, (unsigned char *)"SDCARD")) != NULL;
        if (!sd && !(arg = checkstring(line, (unsigned char *)"AUDIO"))) return 0;
        if (CurrentLinePtr) error("Invalid in a program");
        bool on = !strcasecmp((char *)arg, "ON");
        if (!on && strcasecmp((char *)arg, "OFF")) {
            if (!strcasecmp((char *)arg, "DISABLE"))
                Option.extensions[sd ? SD_SAVED : AUDIO_SAVED] = 0;
            return 0; /* existing pin setters and DISABLE */
        }
        if (sd)
            toggle_sd(on);
        else
            toggle_audio(on);
    }
    SaveOptions();
    _excep_code = RESET_COMMAND;
    SoftReset();
    return 1;
}

void hdmi_cdc_init(void) {
    cdc_ready = tud_init(0);
    if (!cdc_ready || Option.SerialConsole) return;
    uint64_t start = time_us_64();
    while (!tud_cdc_connected() && time_us_64() - start < 5000000) tud_task_ext(0, false);
}

void hdmi_cdc_poll(void) {
    if (!cdc_ready) return;
    tud_task_ext(0, false);
    tud_cdc_write_flush();
    int c;
    while ((c = tud_cdc_read_char()) != -1) {
        ConsoleRxBuf[ConsoleRxBufHead] = c;
        if (BreakKey && c == BreakKey) {
            MMAbort = true;
            ConsoleRxBufHead = ConsoleRxBufTail;
        } else if (c == keyselect && KeyInterrupt != NULL) {
            Keycomplete = true;
        } else {
            ConsoleRxBufHead = (ConsoleRxBufHead + 1) % CONSOLE_RX_BUF_SIZE;
            if (ConsoleRxBufHead == ConsoleRxBufTail)
                ConsoleRxBufTail = (ConsoleRxBufTail + 1) % CONSOLE_RX_BUF_SIZE;
        }
    }
}

void hdmi_cdc_putc(char c, int flush) {
    if (!cdc_ready || !tud_cdc_connected()) return;
    uint64_t start = time_us_64();
    while (!tud_cdc_write_available()) {
        tud_cdc_write_flush();
        tud_task_ext(0, false);
        if (!tud_cdc_connected() || time_us_64() - start > 100000) return;
    }
    tud_cdc_write_char(c);
    if (flush || c == '\n') tud_cdc_write_flush();
}
