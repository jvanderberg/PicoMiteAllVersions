/*
 * drivers/mminfo_stub/mminfo_stub.c
 *
 * MM.INFO() board answers for ports without the RP2 peripherals (the host
 * ports, pc386 and the ESP32 ports). There is no CFunction table, ADC
 * capture, PIO DMA, 1-wire bus, boot-reason register, system SPI bus, MOD
 * flash buffer, CPU clock setting, PicoCalc battery, USB HID table, pin
 * alias, NVIC, panel scroll or screen buffer; each key reports its hardware
 * as absent.
 */

#include <stdint.h>
#include <stddef.h>

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "shared/mmbasic/mm_info.h"

const void * const CallTable[] = {NULL};
uint32_t restart_reason = 0;
char WAVfilename[FF_MAX_LFN] = {0};

/* MM.INFO(ONEWIRE): the last 1-wire result; there is no bus. */
void fun_mmOW(void) {
    iret = 0;
    targ = T_INT;
}

int hal_adc_capture_buffer(void) {
    return 0;
}

char * pinsearch(int pin) {
    (void)pin;
    return "";
}

int pio_rp2_dma_rx_busy(void) {
    return 0;
}

int pio_rp2_dma_tx_busy(void) {
    return 0;
}

const char * port_boot_reason_label(uint32_t reason) {
    return reason == 0 ? "Power On" : NULL;
}

int port_mminfo_system_spi_speed(int64_t * out_iret) {
    (void)out_iret;
    return 0;
}

int port_mminfo_valid_cpuspeed(uint32_t speed_khz) {
    (void)speed_khz;
    return 0;
}

char * port_modbuff_address(void) {
    return NULL;
}

int port_mminfo_lcdpanel(unsigned char * ep, unsigned char * out_sret, int * out_targ) {
    (void)ep;
    (void)out_sret;
    (void)out_targ;
    return 0;
}

int port_mminfo_lcd320(unsigned char * ep, int64_t * out_iret, int * out_targ) {
    (void)ep;
    (void)out_iret;
    (void)out_targ;
    return 0;
}

int port_pinno_alias_for_name(const char * name) {
    (void)name;
    return 0;
}

int port_pin_is_reserved_alias(int pin) {
    (void)pin;
    return 0;
}

int port_picocalc_battery_pct(void) {
    error("Not supported on this board");
    return 0;
}

int port_picocalc_is_charging(void) {
    error("Not supported on this board");
    return 0;
}

int port_usb_count(void) {
    return 0;
}

int port_usb_hid_field(int n, int field) {
    (void)n;
    (void)field;
    return 0;
}

int port_mminfo_interrupts(int64_t * out_iret) {
    (void)out_iret;
    return 0;
}

int port_mminfo_scroll_start(int64_t * out_iret) {
    (void)out_iret;
    return 0;
}

int port_mminfo_screenbuff(int64_t * out_iret) {
    (void)out_iret;
    return 0;
}

/* MM.INFO(SYSTEM HEAP): the C heap is not tracked. */
uint32_t getFreeHeap(void) {
    return 0;
}
