/*
 * ports/pc386/pc386_memio.c — x86 I/O port access for PEEK() and POKE.
 *
 *   PEEK(PORT addr)      — x86 inb
 *   POKE PORT addr, v    — x86 outb / outw (auto-width)
 *
 * Memory PEEK and POKE are the shared ones in shared/mmbasic/mm_peek_shared.c.
 */

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"

int poke_board_key(int argc, unsigned char ** argv) {
    unsigned char * p;
    if ((p = checkstring(argv[0], (unsigned char *)"PORT"))) {
        if (argc != 3) error("Argument count");
        uint16_t port = (uint16_t)getinteger(p);
        uint32_t v = (uint32_t)getinteger(argv[2]);
        if (v > 0xFF) {
            __asm__ volatile("outw %0, %1" ::"a"((uint16_t)v), "Nd"(port));
        } else {
            __asm__ volatile("outb %0, %1" ::"a"((uint8_t)v), "Nd"(port));
        }
        return 1;
    }
    return 0;
}

int peek_board_key(int argc, unsigned char ** argv) {
    unsigned char * p;
    if ((p = checkstring(argv[0], (unsigned char *)"PORT"))) {
        if (argc != 1) error("Syntax");
        uint16_t port = (uint16_t)getinteger(p);
        uint8_t v;
        __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
        iret = v;
        targ = T_INT;
        return 1;
    }
    return 0;
}
