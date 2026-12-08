/***********************************************************************************************************************
PicoMite MMBasic

mm_info_shared.c

<COPYRIGHT HOLDERS>  Geoff Graham, Peter Mather
Copyright (c) 2021, <COPYRIGHT HOLDERS> All rights reserved.
Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:
1.	Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
2.	Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer
    in the documentation and/or other materials provided with the distribution.
3.	The name MMBasic be used when referring to the interpreter in any documentation and promotional material and the original copyright message be displayed
    on the console at startup (additional copyright messages may be added).
4.	All advertising materials mentioning features or use of this software must display the following acknowledgement: This product includes software developed
    by the <copyright holder>.
5.	Neither the name of the <copyright holder> nor the names of its contributors may be used to endorse or promote products derived from this software
    without specific prior written permission.
THIS SOFTWARE IS PROVIDED BY <COPYRIGHT HOLDERS> AS IS AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL <COPYRIGHT HOLDERS> BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR
BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
************************************************************************************************************************/

/* MM.INFO(): one implementation for every port. Board-specific answers come
 * from the hooks in mm_info.h. */

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "hal/hal_adc.h"
#include "hal/hal_cycle_counter.h"
#include "hal/hal_flash.h"
#include "hal/hal_time.h"
#include "hal/hal_pin.h"
#include "hal/hal_pwm.h"
#include "bc_compile_option.h"
#include "shared/mmbasic/mm_info.h"

extern const void * const CallTable[];
extern const char * const FErrorMsg[];
extern const uint8_t * flash_target_contents;

const char * KBrdList[] = {"", "US", "FR", "GR", "IT", "BE", "UK", "ES"};

/* MM.INFO(PIN n) and LIST PINS: the name of each ExtCurrentConfig use. */
const char * PinFunction[] = {
    "OFF",
    "AIN",
    "DIN",
    "FIN",
    "PER",
    "CIN",
    "INTH",
    "INTL",
    "DOUT",
    "HEARTBEAT",
    "INTB",
    "UART0TX",
    "UART0RX",
    "UART1TX",
    "UART1RX",
    "I2C0SDA",
    "I2C0SCL",
    "I2C1SDA",
    "I2C1SCL",
    "SPI0RX",
    "SPI0TX",
    "SPI0SCK",
    "SPI1RX",
    "SPI1TX",
    "SPI1SCK",
    "IR",
    "INT1",
    "INT2",
    "INT3",
    "INT4",
    "PWM0A",
    "PWM0B",
    "PWM1A",
    "PWM1B",
    "PWM2A",
    "PWM2B",
    "PWM3A",
    "PWM3B",
    "PWM4A",
    "PWM4B",
    "PWM5A",
    "PWM5B",
    "PWM6A",
    "PWM6B",
    "PWM7A",
    "PWM7B",
    "ADCRAW",
    "PWM8A",
    "PWM8B",
    "PWM9A",
    "PWM9B",
    "PWM10A",
    "PWM10B",
    "PWM11A",
    "PWM11B",
    "PIO0",
    "PIO1",
    "PIO2",
    "FFIN",
};

/* Classifies a pin argument: 0 for a GPn name, 4 for anything that is not
 * a GP name (a pin number or expression), 1-3 for malformed GP names. */
int codecheck(unsigned char * line) {
    if ((line[0] == 'G' || line[0] == 'g') && (line[1] == 'P' || line[1] == 'p')) {
        line += 2;
        if (isnamestart(*line) || *line == '.') return 1;

        if (isdigit(*line) && !isnamechar(line[1])) {
            return 0;
        }
        line++;

        if (!(isdigit(*line))) return 2;
        line++;
        if (isnamechar(*line)) return 3;
    } else
        return 4;
    return 0;
}

/* MM.INFO(PINNO name): the physical pin of a GPn name, a pin alias or a
 * string expression giving one. */
int mminfo_pinno(unsigned char * tp) {
    int pin, ret;
    MMFLOAT f;
    int64_t i64;
    unsigned char * ss;
    int t = 0;
    char code, *ptr;
    char * string = GetTempMemory(STRINGSIZE);
    skipspace(tp);
    ret = port_pinno_alias_for_name((const char *)tp);
    if (ret) return ret;
    if (codecheck(tp)) evaluate(tp, &f, &i64, &ss, &t, false);
    if (t & T_STR) {
        ptr = (char *)getCstring(tp);
        strcpy(string, ptr);
    } else {
        strcpy(string, (char *)tp);
    }
    ret = port_pinno_alias_for_name((const char *)string);
    if (ret) return ret;
    if (!(code = codecheck((unsigned char *)string)))
        string += 2;
    else
        error("Syntax");
    pin = getinteger((unsigned char *)string);
    if (!code) pin = codemap(pin);
    if (port_pin_is_reserved_alias(pin)) return pin;
    if (IsInvalidPin(pin)) error("Invalid pin");
    return pin;
}

/* MM.INFO(PIN n): what pin n is used for, as a C string in out. */
void mminfo_pin_text(int pin, char * out) {
    const char * reserved = port_pin_reserved_label(pin);
    if (reserved) {
        strcpy(out, reserved);
        return;
    }
    if (IsInvalidPin(pin))
        strcpy(out, "Invalid");
    else
        strcpy(out, PinFunction[ExtCurrentConfig[pin] & 0xFF]);
    if (ExtCurrentConfig[pin] & EXT_BOOT_RESERVED) {
        strcpy(out, "Boot Reserved : ");
        strcat(out, pinsearch(pin));
    }
    if (ExtCurrentConfig[pin] & EXT_COM_RESERVED) strcat(out, ": Reserved for function");
    if (ExtCurrentConfig[pin] & EXT_DS18B20_RESERVED) strcat(out, ": In use for DS18B20");
}

void MIPS16 fun_info(void) {
    unsigned char * tp;
    sret = GetTempMemory(STRINGSIZE); // this will last for the life of the command
    if (bc_compile_mminfo(ep)) return;
    if (mminfo_board_key(ep)) return;
    if (checkstring(ep, (unsigned char *)"AUTORUN")) {
        if (Option.Autorun == false)
            strcpy((char *)sret, "Off");
        else
            strcpy((char *)sret, "On");
        CtoM(sret);
        targ = T_STR;
        return;
    } else if ((tp = checkstring(ep, (unsigned char *)"TILE HEIGHT"))) {
        /* ytileheight is defined in Memory.c on every device build (VGA
         * tile renderer height + non-VGA SPI-LCD scroll-block height). */
        iret = ytileheight;
        targ = T_INT;
        return;
    } else if ((tp = checkstring(ep, (unsigned char *)"ADC DMA"))) {
        targ = T_INT;
        iret = ADCDualBuffering | dmarunning;
        return;
    } else if ((tp = checkstring(ep, (unsigned char *)"ADC"))) {
        targ = T_INT;
        iret = hal_adc_capture_buffer();
        return;
    } else if ((tp = checkstring(ep, (unsigned char *)"BATTERY"))) {
        iret = port_picocalc_battery_pct();
        targ = T_INT;
        return;
    } else if (checkstring(ep, (unsigned char *)"BCOLOUR") || checkstring(ep, (unsigned char *)"BCOLOR")) {
        iret = gui_bcolour;
        targ = T_INT;
        return;
    } else if (checkstring(ep, (unsigned char *)"BOOT COUNT")) {
        int boot_count;
        int FatFSFileSystemSave = FatFSFileSystem;
        FatFSFileSystem = 0;
        int fnbr = FindFreeFileNbr();
        BasicFileOpen("bootcount", fnbr, FA_READ);
        {
            ssize_t rc = hal_fs_read(hal_fds[fnbr], &boot_count, sizeof(boot_count));
            if (rc < 0) {
                FSerror = (int)rc;
                ErrorCheck(fnbr);
            } else
                FSerror = 0;
        }
        FileClose(fnbr);
        FatFSFileSystem = FatFSFileSystemSave;
        iret = boot_count;
        targ = T_INT;
    } else if (checkstring(ep, (unsigned char *)"BOOT")) {
        const char * boot_label = NULL;
        if (restart_reason == 0xFFFFFFFF)
            boot_label = "Restart";
        else if (restart_reason == 0xFFFFFFFE)
            boot_label = "S/W Watchdog";
        else if (restart_reason == 0xFFFFFFFD)
            boot_label = "H/W Watchdog";
        else if (restart_reason == 0xFFFFFFFC)
            boot_label = "Firmware update";
        else
            boot_label = port_boot_reason_label(restart_reason);
        if (boot_label)
            strcpy((char *)sret, boot_label);
        else
            sprintf((char *)sret, "Unknown code %X", (unsigned int)restart_reason);
        CtoM(sret);
        targ = T_STR;
        return;
    } else if (*ep == 'c' || *ep == 'C') {
        if (checkstring(ep, (unsigned char *)"CALLTABLE")) {
            iret = (int64_t)(uintptr_t)CallTable;
            targ = T_INT;
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"CHARGING"))) {
            iret = port_picocalc_is_charging();
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"CPUSPEED")) {
            IntToStr((char *)sret, Option.CPU_Speed * 1000, 10);
            CtoM(sret);
            targ = T_STR;
            return;
        } else if (checkstring(ep, (unsigned char *)"CURRENT")) {
            if (ProgMemory[0] == 1 && ProgMemory[1] == 39 && ProgMemory[2] == 35) {
                strcpy((char *)sret, (char *)&ProgMemory[3]);
            } else
                strcpy((char *)sret, "NONE");
            CtoM(sret);
            targ = T_STR;
            return;
        } else
            error("Syntax");
    } else if (*ep == 'd' || *ep == 'D') {
        if (checkstring(ep, (unsigned char *)"DEVICE")) {
            fun_device();
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"DRIVE"))) {
            strcpy((char *)sret, FatFSFileSystem ? "B:" : "A:");
            CtoM(sret);
            targ = T_STR;
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"DEBUG"))) {
            int64_t drift = (int64_t)hal_time_us_64() - (int64_t)mSecTimer * 1000;
            iret = drift < 0 ? -drift : drift;
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"DISK SIZE")) {
            if (FatFSFileSystem) {
                if (!InitSDCard()) error((char *)FErrorMsg[20]); // setup the SD card
                FATFS * fs;
                DWORD fre_clust;
                /* Get volume information and free clusters of drive 1 */
                f_getfree("0:", &fre_clust, &fs);
                /* Get total sectors and free sectors */
                iret = (uint64_t)(fs->n_fatent - 2) * (uint64_t)fs->csize * (uint64_t)FF_MAX_SS;
            } else {
                iret = (Option.FlashSize - (Option.modbuff ? 1024 * Option.modbuffsize : 0) - RoundUpK4(TOP_OF_SYSTEM_FLASH));
            }
            targ = T_INT;
            return;
        } else
            error("Syntax");
    } else if (*ep == 'e' || *ep == 'E') {
        if (checkstring(ep, (unsigned char *)"ERRNO")) {
            iret = MMerrno;
            targ = T_INT;
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"EXISTS DIR"))) {
            char dir[FF_MAX_LFN] = {0};
            char * p = (char *)getFstring(tp);
            int filesystem;
            targ = T_INT;
            iret = ExistsDir(p, dir, &filesystem);
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"EXISTS FILE"))) {
            char * p = (char *)getFstring(tp);
            iret = ExistsFile(p);
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"ERRMSG")) {
            int i = OptionFileErrorAbort;
            strcpy((char *)sret, MMErrMsg);
            CtoM(sret);
            targ = T_STR;
            OptionFileErrorAbort = i;
            return;
        } else
            error("Syntax");
    } else if (*ep == 'f' || *ep == 'F') {
        if ((tp = checkstring(ep, (unsigned char *)"FONT POINTER"))) {
            iret = (int64_t)((uintptr_t)&FontTable[getint(tp, 1, FONT_TABLE_SIZE) - 1]);
            targ = T_INT;
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"FONT ADDRESS"))) {
            iret = (int64_t)((uintptr_t)FontTable[getint(tp, 1, FONT_TABLE_SIZE) - 1]);
            targ = T_INT;
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"FLASH ADDRESS"))) {
            /* uintptr_t round-trip — `(unsigned int)` truncates pointers
             * on 64-bit hosts (macOS / wasm64) and silently zeroes the
             * upper bits, returning 0 to BASIC. */
            iret = (int64_t)(uintptr_t)(flash_target_contents + (getint(tp, 1, MAXFLASHSLOTS) - 1) * MAX_PROG_SIZE);
            targ = T_INT;
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"FILESIZE"))) {
            char * p = (char *)getFstring(tp);
            iret = FileSize(p);
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"FREE SPACE")) {
            if (FatFSFileSystem) {
                if (!InitSDCard()) error((char *)FErrorMsg[20]); // setup the SD card
                FATFS * fs;
                DWORD fre_clust;
                /* Get volume information and free clusters of drive 1 */
                f_getfree("0:", &fre_clust, &fs);
                /* Get total sectors and free sectors */
                iret = (uint64_t)fre_clust * (uint64_t)fs->csize * (uint64_t)FF_MAX_SS;
            } else {
                iret = Option.FlashSize - (Option.modbuff ? 1024 * Option.modbuffsize : 0) - RoundUpK4(TOP_OF_SYSTEM_FLASH) - lfs_fs_size(&lfs) * 4096;
            }
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"FLASHTOP")) {
            iret = (int64_t)(uint32_t)TOP_OF_SYSTEM_FLASH;
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"FONTWIDTH")) {
            iret = FontTable[gui_font >> 4][0] * (gui_font & 0b1111);
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"FLASH")) {
            iret = FlashLoad;
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"FCOLOUR") || checkstring(ep, (unsigned char *)"FCOLOR")) {
            iret = gui_fcolour;
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"FONT")) {
            iret = (gui_font >> 4) + 1;
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"FONTHEIGHT")) {
            iret = FontTable[gui_font >> 4][1] * (gui_font & 0b1111);
            targ = T_INT;
            return;
        } else
            error("Syntax");
    } else if (*ep == 'h' || *ep == 'H') {
        if (checkstring(ep, (unsigned char *)"HEAP")) {
            iret = FreeSpaceOnHeap();
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"HPOS")) {
            iret = CurrentX;
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"HRES")) {
            iret = HRes;
            targ = T_INT;
            return;
        } else
            error("Syntax");
    } else if (checkstring(ep, (unsigned char *)"ID")) {
        strcpy((char *)sret, id_out);
        CtoM(sret);
        targ = T_STR;
        return;
    } else if (port_web_mminfo(ep, &iret, sret, &targ)) {
        return;
    } else if (checkstring(ep, (unsigned char *)"INTERRUPTS")) {
        if (port_mminfo_interrupts(&iret)) {
            targ = T_INT;
            return;
        }
    }
    /* LCDPANEL / LCD320 are SPI-LCD-port concepts — VGA has no
     * runtime panel switcher. Hooks return 1 if matched. */
    else if (port_mminfo_lcdpanel(ep, sret, &targ))
        return;
    else if (port_mminfo_lcd320(ep, &iret, &targ))
        return;
    /* USB device info: routed through port_usb_* hooks so the HID[4]
     * array (≈336 B BSS) only exists on USB device builds. */
    else if ((tp = checkstring(ep, (unsigned char *)"USB VID"))) {
        int n = getint((unsigned char *)tp, 1, 4);
        iret = port_usb_hid_field(n, 0);
        targ = T_INT;
        return;
    } else if ((tp = checkstring(ep, (unsigned char *)"USB PID"))) {
        int n = getint((unsigned char *)tp, 1, 4);
        iret = port_usb_hid_field(n, 1);
        targ = T_INT;
        return;
    } else if ((tp = checkstring(ep, (unsigned char *)"USB"))) {
        int n = getint((unsigned char *)tp, 0, 4);
        iret = (n == 0) ? port_usb_count() : port_usb_hid_field(n, 2);
        targ = T_INT;
        return;
    } else if (checkstring(ep, (unsigned char *)"LINE")) {
        if (!CurrentLinePtr) {
            strcpy((char *)sret, "UNKNOWN");
        } else if (CurrentLinePtr >= ProgMemory + MAX_PROG_SIZE) {
            strcpy((char *)sret, "LIBRARY");
        } else {
            sprintf((char *)sret, "%d", CountLines(CurrentLinePtr));
        }
        CtoM(sret);
        targ = T_STR;
        return;
    } else if ((tp = checkstring(ep, (unsigned char *)"MODBUFF ADDRESS"))) {
        iret = (int64_t)((uintptr_t)port_modbuff_address());
        targ = T_INT;
        return;
    } else if ((tp = checkstring(ep, (unsigned char *)"MODIFIED"))) {
        //		int i,j;
        DIR djd;
        FILINFO fnod;
        sret = GetTempMemory(STRINGSIZE); // this will last for the life of the command
        targ = T_STR;
        memset(&djd, 0, sizeof(DIR));
        memset(&fnod, 0, sizeof(FILINFO));
        char * p = (char *)getFstring(tp);
        char q[FF_MAX_LFN] = {0};
        int waste = 0, t = FatFSFileSystem + 1;
        t = drivecheck(p, &waste);
        p += waste;
        getfullfilename(p, q);
        FatFSFileSystem = t - 1;
        if (FatFSFileSystem == 0) {
            int dt;
            FSerror = lfs_getattr(&lfs, q, 'A', &dt, 4);
            if (FSerror != 4)
                return;
            else {
                WORD * p = (WORD *)&dt;
                fnod.fdate = (WORD)p[1];
                fnod.ftime = (WORD)p[0];
            }
        } else {
            if (!InitSDCard()) {
                iret = -1;
                return;
            }
            FSerror = f_stat(p, &fnod);
            if (FSerror != FR_OK) return;
        }
        IntToStr((char *)sret, ((fnod.fdate >> 9) & 0x7F) + 1980, 10);
        sret[4] = '-';
        IntToStrPad((char *)sret + 5, (fnod.fdate >> 5) & 0xF, '0', 2, 10);
        sret[7] = '-';
        IntToStrPad((char *)sret + 8, fnod.fdate & 0x1F, '0', 2, 10);
        sret[10] = ' ';
        IntToStrPad((char *)sret + 11, (fnod.ftime >> 11) & 0x1F, '0', 2, 10);
        sret[13] = ':';
        IntToStrPad((char *)sret + 14, (fnod.ftime >> 5) & 0x3F, '0', 2, 10);
        sret[16] = ':';
        IntToStrPad((char *)sret + 17, (fnod.ftime & 0x1F) * 2, '0', 2, 10);
        FatFSFileSystem = FatFSFileSystemSave;
        CtoM(sret);
        targ = T_STR;
        return;
    } else if ((tp = checkstring(ep, (unsigned char *)"ONEWIRE"))) {
        fun_mmOW();
        return;
    } else if ((tp = checkstring(ep, (unsigned char *)"OPTION"))) {
        if (checkstring(tp, (unsigned char *)"AUTORUN")) {
            if (Option.Autorun == false)
                strcpy((char *)sret, "Off");
            else if (Option.Autorun == MAXFLASHSLOTS + 1)
                strcpy((char *)sret, "On");
            else {
                char b[10];
                IntToStr(b, Option.Autorun, 10);
                strcpy((char *)sret, b);
            }
            CtoM(sret);
            targ = T_STR;
            return;
        } else if (checkstring(tp, (unsigned char *)"BASE")) {
            if (g_OptionBase == 1)
                iret = 1;
            else
                iret = 0;
            targ = T_INT;
            return;
        } else if (checkstring(tp, (unsigned char *)"AUDIO")) {
            if (Option.AUDIO_L)
                strcpy((char *)sret, "PWM");
            else if (Option.AUDIO_MISO_PIN)
                strcpy((char *)sret, "VS1053");
            else if (Option.AUDIO_CLK_PIN)
                strcpy((char *)sret, "SPI");
            else if (Option.audio_i2s_bclk)
                strcpy((char *)sret, "I2S");
            else
                strcpy((char *)sret, "NONE");
            CtoM(sret);
            targ = T_STR;
            return;
        } else if (checkstring(tp, (unsigned char *)"BREAK")) {
            iret = BreakKey;
            targ = T_INT;
            return;
        } else if (checkstring(tp, (unsigned char *)"AUTOREFRESH")) {
            if (Option.Refresh)
                strcpy((char *)sret, "ON");
            else
                strcpy((char *)sret, "OFF");
            CtoM(sret);
            targ = T_STR;
            return;
        } else if (checkstring(tp, (unsigned char *)"ANGLE")) {
            if (optionangle == 1.0)
                strcpy((char *)sret, "RADIANS");
            else
                strcpy((char *)sret, "DEGREES");
            CtoM(sret);
            targ = T_STR;
            return;
        } else if (checkstring(tp, (unsigned char *)"DEFAULT")) {
            if (DefaultType == T_INT)
                strcpy((char *)sret, "Integer");
            else if (DefaultType == T_NBR)
                strcpy((char *)sret, "Float");
            else if (DefaultType == T_STR)
                strcpy((char *)sret, "String");
            else
                strcpy((char *)sret, "None");
            CtoM(sret);
            targ = T_STR;
            return;
        } else if (checkstring(tp, (unsigned char *)"KEYBOARD")) {
            /* USB builds populate Option.USBKeyboard; PS/2 builds populate
				 * Option.KeyboardConfig. The other field stays zero. */
            int kb = Option.USBKeyboard ? Option.USBKeyboard : Option.KeyboardConfig;
            if (kb == CONFIG_I2C)
                strcpy((char *)sret, "I2C");
            else
                strcpy((char *)sret, (char *)KBrdList[kb]);
            CtoM(sret);
            targ = T_STR;
            return;
        } else if (checkstring(tp, (unsigned char *)"EXPLICIT")) {
            if (OptionExplicit == false)
                strcpy((char *)sret, "Off");
            else
                strcpy((char *)sret, "On");
            CtoM(sret);
            targ = T_STR;
            return;
        } else if (checkstring(tp, (unsigned char *)"FLASH SIZE")) {
            uint8_t rxbuf[4] = {0};
            hal_flash_read_jedec_id(rxbuf);
            iret = 1 << rxbuf[3];
            targ = T_INT;
            return;
        } else if (checkstring(tp, (unsigned char *)"HEIGHT")) {
            iret = Option.Height;
            targ = T_INT;
            return;
        } else if (checkstring(tp, (unsigned char *)"CONSOLE")) {
            if (Option.DISPLAY_CONSOLE)
                strcpy((char *)sret, "Both");
            else
                strcpy((char *)sret, "Serial");
            CtoM(sret);
            targ = T_STR;
            return;
        } else if (checkstring(tp, (unsigned char *)"WIDTH")) {
            iret = Option.Width;
            targ = T_INT;
            return;
        } else if (checkstring(tp, (unsigned char *)"SSID") && port_web_get_ssid(sret, &targ)) {
            return;
        } else
            error("Syntax");
    } else if (*ep == 'p' || *ep == 'P') {
        if ((tp = checkstring(ep, (unsigned char *)"PINNO"))) {
            iret = mminfo_pinno(tp);
            targ = T_INT;
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"PERSISTENT"))) {
            iret = _persistent;
            targ = T_INT;
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"PIO RX DMA"))) {
            iret = pio_rp2_dma_rx_busy();
            targ = T_INT;
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"PIO TX DMA"))) {
            iret = pio_rp2_dma_tx_busy();
            targ = T_INT;
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"PWM COUNT"))) {
            /* rp2040: 8 slices (0..7). rp2350a (30-pin / RP2040 fixed-
             * true): only 0..7 accessible. rp2350b: 0..11. */
            int max_slice = rp2350a ? 7 : (HAL_PORT_PWM_SLICE_COUNT - 1);
            int channel = getint(tp, 0, max_slice);
            uint32_t top;
            if (hal_pwm_query(channel, &top, NULL, NULL) != 0) error("Number out of bounds");
            iret = top;
            targ = T_INT;
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"PWM DUTY"))) {
            getargs(&tp, 3, (unsigned char *)",");
            if (argc != 3) error("Syntax");
            int max_slice = rp2350a ? 7 : (HAL_PORT_PWM_SLICE_COUNT - 1);
            int channel = getint(argv[0], 0, max_slice);
            int AorB = getint(argv[2], 0, 1);
            uint32_t level_a, level_b;
            if (hal_pwm_query(channel, NULL, &level_a, &level_b) != 0) error("Number out of bounds");
            iret = AorB ? level_b : level_a;
            targ = T_INT;
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"PIN"))) {
            int pin;
            char code;
            if (!(code = codecheck(tp))) tp += 2;
            pin = getinteger(tp);
            if (!code) pin = codemap(pin);
            mminfo_pin_text(pin, (char *)sret);
            CtoM(sret);
            targ = T_STR;
            return;
        } else if (checkstring(ep, (unsigned char *)"PROGRAM")) {
            iret = (int64_t)(uintptr_t)ProgMemory;
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"PSRAM SIZE")) {
            iret = PSRAMsize;
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"PS2")) {
            /* PS2code is 0 on USB-keyboard builds (USBKeyboard.c stubs it). */
            iret = (int64_t)(uint32_t)PS2code;
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"PATH")) {
            //            strcpy((char *)sret,GetCWD());
            //            if(sret[strlen((char *)sret)-1]!='/')strcat((char *)sret,"/");
            if (ProgMemory[0] == 1 && ProgMemory[1] == 39 && ProgMemory[2] == 35) {
                strcpy((char *)sret, (char *)&ProgMemory[3]);
                for (int i = strlen((char *)sret) - 1; i > 0; i--) {
                    if (sret[i] != '/')
                        sret[i] = 0;
                    else
                        break;
                }
            } else
                strcpy((char *)sret, "NONE");
            CtoM(sret);
            targ = T_STR;
            return;
        } else if (checkstring(ep, (unsigned char *)"PLATFORM")) {
            strcpy((char *)sret, (char *)Option.platform);
            CtoM(sret);
            targ = T_STR;
            return;
        } else
            error("Syntax");
    } else if (*ep == 's' || *ep == 'S') {
        if (checkstring(ep, (unsigned char *)"SDCARD")) {
            int i = OptionFileErrorAbort;
            OptionFileErrorAbort = 0;
            FatFSFileSystemSave = FatFSFileSystem;
            FatFSFileSystem = 1;
            if (!(Option.SD_CS || Option.CombinedCS))
                strcpy((char *)sret, "Not Configured");
            else if (!InitSDCard())
                strcpy((char *)sret, "Not present");
            else
                strcpy((char *)sret, "Ready");
            CtoM(sret);
            targ = T_STR;
            OptionFileErrorAbort = i;
            FatFSFileSystem = FatFSFileSystemSave;
            return;
        } else if (checkstring(ep, (unsigned char *)"SYSTEM I2C")) {
            if (!Option.SYSTEM_I2C_SDA)
                strcpy((char *)sret, "Not set");
            else if (I2C0locked)
                strcpy((char *)sret, "I2C");
            else
                strcpy((char *)sret, "I2C2");
            CtoM(sret);
            targ = T_STR;
            return;
        } else if (checkstring(ep, (unsigned char *)"SPI SPEED")) {
            if (!port_mminfo_system_spi_speed(&iret)) error("System SPI not configured");
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"STACK")) {
            iret = (int64_t)mminfo_stack_pointer();
            targ = T_INT;
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"SYSTICK"))) {
            iret = (int64_t)hal_cycle_remaining();
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"SYSTEM HEAP")) {
            iret = (int64_t)(uint32_t)getFreeHeap();
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"PLAYING") ||
                   checkstring(ep, (unsigned char *)"SOUND")) {
            strcpy((char *)sret, PlayingStr[CurrentlyPlaying]);
            CtoM(sret);
            targ = T_STR;
            return;
        } else if (checkstring(ep, (unsigned char *)"SCROLL")) {
            if (port_mminfo_scroll_start(&iret)) {
                targ = T_INT;
                return;
            }
            error("Syntax");
        } else if (checkstring(ep, (unsigned char *)"SCREENBUFF")) {
            if (port_mminfo_screenbuff(&iret)) {
                targ = T_INT;
                return;
            }
            error("Syntax");
        } else
            error("Syntax");
    } else if (checkstring(ep, (unsigned char *)"TOUCH")) {
        if (port_mminfo_touch_status(sret)) {
            CtoM(sret);
            targ = T_STR;
            return;
        }
        error("Syntax");
    } else if (checkstring(ep, (unsigned char *)"TRACK")) {
        if (CurrentlyPlaying == P_MP3 || CurrentlyPlaying == P_FLAC || CurrentlyPlaying == P_WAV || CurrentlyPlaying == P_MOD || CurrentlyPlaying == P_MIDI)
            strcpy((char *)sret, WAVfilename);
        else
            strcpy((char *)sret, "OFF");
        CtoM(sret);
        targ = T_STR;
        return;
    } else if (*ep == 'v' || *ep == 'V') {
        if (checkstring(ep, (unsigned char *)"VARCNT")) {
            iret = (int64_t)((uint32_t)g_varcnt);
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"VERSION")) {
            fun_version();
            return;
        } else if (checkstring(ep, (unsigned char *)"VPOS")) {
            iret = CurrentY;
            targ = T_INT;
            return;
        } else if (checkstring(ep, (unsigned char *)"VRES")) {
            iret = VRes;
            targ = T_INT;
            return;
        } else if ((tp = checkstring(ep, (unsigned char *)"VALID CPUSPEED"))) {
            uint32_t speed = getint(tp, MIN_CPU, MAX_CPU);
            iret = port_mminfo_valid_cpuspeed(speed);
            targ = T_INT;
            return;
        } else
            error("Syntax");
    } else if (checkstring(ep, (unsigned char *)"WRITEBUFF")) {
        iret = (int64_t)((uintptr_t)WriteBuf);
        targ = T_INT;
        return;
    } else if ((tp = checkstring(ep, (unsigned char *)"UPTIME"))) {
        fret = (MMFLOAT)hal_time_us_64() / 1000000.0;
        targ = T_NBR;
        return;
    } else if ((tp = checkstring(ep, (unsigned char *)"MAX GP"))) {
        /* rp2040: 30 GPIOs (0..29). rp2350a==true: 0..29. rp2350a==false
         * (RP2350B): 0..47. HAL_PORT_GPIO_COUNT is 30 on rp2040, 48 on
         * rp2350. */
        iret = (HAL_PORT_GPIO_COUNT > 30 && !rp2350a) ? 47 : 29;
        targ = T_INT;
        return;
    } else
        error("Syntax");
}
