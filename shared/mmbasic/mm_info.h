/* MM.INFO(): the shared fun_info (mm_info_shared.c) and the board hooks it
 * calls. Each port supplies every hook; a port without the hardware answers
 * with its "not present" value. */
#ifndef MM_INFO_H
#define MM_INFO_H

#include <stdint.h>

/* MM.INFO(PINNO name): the physical pin of a GPn name, a pin alias or a
 * string expression giving one. */
int mminfo_pinno(unsigned char * tp);
/* MM.INFO(PIN n): what pin n is used for, as a C string in out. */
void mminfo_pin_text(int pin, char * out);

/* Answers a key this board handles its own way: sets iret/fret/sret and
 * targ and returns 1, or returns 0 to let the shared keys answer. */
int mminfo_board_key(unsigned char * ep);
/* MM.INFO(STACK): the current stack pointer. */
uintptr_t mminfo_stack_pointer(void);

extern int port_pinno_alias_for_name(const char * name);
extern int port_pin_is_reserved_alias(int pin);
extern const char * port_pin_reserved_label(int pin);
extern char * pinsearch(int pin);
extern int port_picocalc_battery_pct(void);
extern int port_picocalc_is_charging(void);
extern uint32_t restart_reason;
extern const char * port_boot_reason_label(uint32_t restart_reason);
extern int port_mminfo_lcdpanel(unsigned char * ep, unsigned char * sret, int * out_targ);
extern int port_mminfo_lcd320(unsigned char * ep, int64_t * out_iret, int * out_targ);
extern int port_mminfo_interrupts(int64_t * out_iret);
extern int port_mminfo_touch_status(unsigned char * out_sret);
extern int port_mminfo_scroll_start(int64_t * out_iret);
extern int port_mminfo_screenbuff(int64_t * out_iret);
extern int port_mminfo_system_spi_speed(int64_t * out_iret);
extern int port_mminfo_valid_cpuspeed(uint32_t speed_khz);
/* CPU address of the flash MOD-buffer region. */
extern char * port_modbuff_address(void);
extern int port_web_mminfo(unsigned char * ep, int64_t * out_iret,
                           unsigned char * out_sret, int * out_targ);
extern int port_web_get_ssid(unsigned char * out_sret, int * out_targ);
extern int port_usb_count(void);
extern int port_usb_hid_field(int n, int field);
extern uint32_t getFreeHeap(void);
int pio_rp2_dma_rx_busy(void);
int pio_rp2_dma_tx_busy(void);

#endif
