/*
 * ports/linux_rp2350/port_tokens.h — token table for the RP2350 Linux port.
 *
 * The host_native token set plus MODE (640x480 / pixel-doubled 320x240) and
 * QUIT, which ends the program and returns to the shell (Ctrl-D at the
 * prompt does the same).
 */

#ifndef PORT_TOKENS_LINUX_RP2350_H
#define PORT_TOKENS_LINUX_RP2350_H

/* Pull in the host_native token set first; do NOT match its own
 * PORT_TOKENS_H guard or the inner include becomes a no-op. */
#include "../host_native/port_tokens.h"

#undef HAL_PORT_VIDEO_CMD_TOKENS
#define HAL_PORT_VIDEO_CMD_TOKENS                            \
    {(unsigned char *)"Camera", T_CMD, 0, cmd_camera},       \
        {(unsigned char *)"Refresh", T_CMD, 0, cmd_refresh}, \
        {(unsigned char *)"MODE", T_CMD, 0, cmd_mode},       \
        {(unsigned char *)"QUIT", T_CMD, 0, cmd_quit},

#endif /* PORT_TOKENS_LINUX_RP2350_H */
