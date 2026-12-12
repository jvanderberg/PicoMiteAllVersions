#pragma once
#include <stdbool.h>

/* Zeroed options select the USB serial console with the radio off. */
#define HDMI_USB_HOST Option.spare3[0]
#define HDMI_WIFI_ENABLED Option.spare3[1]

bool port_radio_enabled(void);
bool hdmi_usb_console(void);
void hdmi_cdc_init(void);
void hdmi_cdc_poll(void);
void hdmi_cdc_putc(char c, int flush);
