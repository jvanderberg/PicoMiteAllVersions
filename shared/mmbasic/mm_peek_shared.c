/***********************************************************************************************************************
PicoMite MMBasic

mm_peek_shared.c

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

/* PEEK() and POKE: one implementation for every port. A board adds its own
 * keys (an x86 I/O port, say) through peek_board_key() and poke_board_key(),
 * which return nonzero when they have handled the call. */

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"

extern int port_poke_display_panel(unsigned char * p);
static inline CommandToken peek_commandtbl_decode(const unsigned char * p) {
    return ((CommandToken)(p[0] & 0x7f)) | ((CommandToken)(p[1] & 0x7f) << 7);
}
extern int peek_board_key(int argc, unsigned char ** argv);
extern int poke_board_key(int argc, unsigned char ** argv);

// utility function used by cmd_poke() to validate an address
uintptr_t GetPokeAddr(unsigned char * p) {
    uintptr_t i;
    i = (uintptr_t)getinteger(p);
    //    if(!POKERANGE(i)) error("Address");
    return i;
}

// utility function used by fun_peek() to validate an address
uintptr_t MMB_HOT_FUNC(GetPeekAddr)(unsigned char * p) {
    uintptr_t i;
    i = (uintptr_t)getinteger(p);
    //    if(!PEEKRANGE(i)) error("Address");
    return i;
}

void cmd_poke(void) {
    unsigned char *p, *q;
    void * pp;
    if ((p = checkstring(cmdline, (unsigned char *)"DISPLAY"))) {
        if (!Option.DISPLAY_TYPE) error("Display not configured");
        if ((q = checkstring(p, (unsigned char *)"HRES"))) {
            HRes = getint(q, 0, 1920);
            return;
        } else if ((q = checkstring(p, (unsigned char *)"VRES"))) {
            VRes = getint(q, 0, 1200);
            return;
        } else if (port_poke_display_panel(p)) {
            return;
        }
        error("Syntax");
    } else {
        getargs(&cmdline, 5, (unsigned char *)",");
        if (poke_board_key(argc, argv)) return;
        if ((p = checkstring(argv[0], (unsigned char *)"BYTE"))) {
            if (argc != 3) error("Argument count");
            uintptr_t a = GetPokeAddr(p);
            uint8_t * padd = (uint8_t *)(a);
            *padd = getinteger(argv[2]);
            return;
        }
        if ((p = checkstring(argv[0], (unsigned char *)"SHORT"))) {
            if (argc != 3) error("Argument count");
            uintptr_t a = GetPokeAddr(p);
            if (a % 2) error("Address not divisible by 2");
            uint16_t * padd = (uint16_t *)(a);
            *padd = getinteger(argv[2]);
            return;
        }

        if ((p = checkstring(argv[0], (unsigned char *)"WORD"))) {
            if (argc != 3) error("Argument count");
            uintptr_t a = GetPokeAddr(p);
            if (a % 4) error("Address not divisible by 4");
            uint32_t * padd = (uint32_t *)(a);
            *padd = getinteger(argv[2]);
            return;
        }

        if ((p = checkstring(argv[0], (unsigned char *)"INTEGER"))) {
            if (argc != 3) error("Argument count");
            uintptr_t a = GetPokeAddr(p);
            if (a % 8) error("Address not divisible by 8");
            uint64_t * padd = (uint64_t *)(a);
            *padd = getinteger(argv[2]);
            return;
        }
        if ((p = checkstring(argv[0], (unsigned char *)"FLOAT"))) {
            if (argc != 3) error("Argument count");
            uintptr_t a = GetPokeAddr(p);
            if (a % 8) error("Address not divisible by 8");
            MMFLOAT * padd = (MMFLOAT *)(a);
            *padd = getnumber(argv[2]);
            return;
        }

        if (argc != 5) error("Argument count");

        if (checkstring(argv[0], (unsigned char *)"VARTBL")) {
            *((char *)g_vartbl + (unsigned int)getinteger(argv[2])) = getinteger(argv[4]);
            return;
        }
        if ((p = checkstring(argv[0], (unsigned char *)"VAR"))) {
            pp = findvar(p, V_FIND | V_EMPTY_OK | V_NOFIND_ERR);
            if (g_vartbl[g_VarIndex].type & T_CONST) error("Cannot change a constant");
            *((char *)pp + (unsigned int)getinteger(argv[2])) = getinteger(argv[4]);
            return;
        }
        // the default is the old syntax of:   POKE hiaddr, loaddr, byte
        *(char *)(uintptr_t)(((int)getinteger(argv[0]) << 16) + (int)getinteger(argv[2])) = getinteger(argv[4]);
    }
}

// function to find a CFunction
// only used by fun_peek() below
uintptr_t GetCFunAddr(int * ip, int i, unsigned char * offset) {
    while (*ip != 0xffffffff) {
        //if(*ip++ == (unsigned int)(subfun[i]-ProgMemory)) {                      // if we have a match
        if (*ip++ == (unsigned int)(subfun[i] - offset)) { // if we have a match
            ip++;                                          // step over the size word
            i = *ip++;                                     // get the offset
            return (uintptr_t)(ip + i);                    // return the entry point
        }
        ip += (*ip + 4) / sizeof(unsigned int);
    }
    return 0;
}

void fun_peek(void) {
    unsigned char * p;
    void * pp;
    getargs(&ep, 3, (unsigned char *)",");
    if (peek_board_key(argc, argv)) return;
    if ((p = checkstring(argv[0], (unsigned char *)"INT8")) || (p = checkstring(argv[0], (unsigned char *)"BYTE"))) {
        if (argc != 1) error("Syntax");
        iret = *(unsigned char *)GetPeekAddr(p);
        targ = T_INT;
        return;
    }

    if ((p = checkstring(argv[0], (unsigned char *)"VARADDR"))) {
        if (argc != 1) error("Syntax");
        pp = findvar(p, V_FIND | V_EMPTY_OK | V_NOFIND_ERR);
        iret = (int64_t)(uintptr_t)pp;
        targ = T_INT;
        return;
    }

    if ((p = checkstring(argv[0], (unsigned char *)"BP"))) {
        if (argc != 1) error("Syntax");
        findvar(p, V_FIND | V_NOFIND_ERR);
        if (!(g_vartbl[g_VarIndex].type & T_INT)) error("Not integer variable");
        iret = *(unsigned char *)(uintptr_t)g_vartbl[g_VarIndex].val.i;
        g_vartbl[g_VarIndex].val.i++;
        targ = T_INT;
        return;
    }
    if ((p = checkstring(argv[0], (unsigned char *)"WP"))) {
        if (argc != 1) error("Syntax");
        findvar(p, V_FIND | V_NOFIND_ERR);
        if (!(g_vartbl[g_VarIndex].type & T_INT)) error("Not integer variable");
        if (g_vartbl[g_VarIndex].val.i & 3) error("Not on word boundary");
        iret = *(unsigned int *)(uintptr_t)g_vartbl[g_VarIndex].val.i;
        g_vartbl[g_VarIndex].val.i += 4;
        targ = T_INT;
        return;
    }
    if ((p = checkstring(argv[0], (unsigned char *)"SP"))) {
        if (argc != 1) error("Syntax");
        findvar(p, V_FIND | V_NOFIND_ERR);
        if (!(g_vartbl[g_VarIndex].type & T_INT)) error("Not integer variable");
        if (g_vartbl[g_VarIndex].val.i & 1) error("Not on short boundary");
        iret = *(unsigned short *)(uintptr_t)g_vartbl[g_VarIndex].val.i;
        g_vartbl[g_VarIndex].val.i += 2;
        targ = T_INT;
        return;
    }
    if ((p = checkstring(argv[0], (unsigned char *)"VAR"))) {
        pp = findvar(p, V_FIND | V_EMPTY_OK | V_NOFIND_ERR);
        iret = *((char *)pp + (int)getinteger(argv[2]));
        targ = T_INT;
        return;
    }

    if ((p = checkstring(argv[0], (unsigned char *)"VARHEADER"))) {
        if (argc != 1) error("Syntax");
        pp = findvar(p, V_FIND | V_EMPTY_OK | V_NOFIND_ERR);
        iret = (int64_t)(uintptr_t)&g_vartbl[g_VarIndex].name[0];
        targ = T_INT;
        return;
    }

    if ((p = checkstring(argv[0], (unsigned char *)"CFUNADDR"))) {
        int i;
        uintptr_t j;
        if (argc != 1) error("Syntax");
        i = FindSubFun(p, true);               // search for a function first
        if (i == -1) i = FindSubFun(p, false); // and if not found try for a subroutine
        if (i == -1) {
            skipspace(p);
            getargs(&p, 1, (unsigned char *)",");
            if (argc != 1) error("Syntax");
            unsigned char * q = getCstring(argv[0]);
            i = FindSubFun(q, true);               // search for a function first
            if (i == -1) i = FindSubFun(q, false); // and if not found try for a subroutine
        }
        if (i == -1 || !(peek_commandtbl_decode(subfun[i]) == cmdCSUB)) error("Invalid argument");
        // search through program flash and the library looking for a match to the function being called
        j = GetCFunAddr((int *)CFunctionFlash, i, ProgMemory);
        if (!j) j = GetCFunAddr((int *)CFunctionLibrary, i, LibMemory); //Check the library
        if (!j) error("Internal fault 6(sorry)");
        iret = (int64_t)j; // return the entry point
        targ = T_INT;
        return;
    }

    if ((p = checkstring(argv[0], (unsigned char *)"WORD"))) {
        if (argc != 1) error("Syntax");
        iret = *(unsigned int *)(GetPeekAddr(p) & ~(uintptr_t)3);
        targ = T_INT;
        return;
    }
    if ((p = checkstring(argv[0], (unsigned char *)"SHORT"))) {
        if (argc != 1) error("Syntax");
        iret = (unsigned long long int)(*(unsigned short *)(GetPeekAddr(p) & ~(uintptr_t)1));
        targ = T_INT;
        return;
    }
    if ((p = checkstring(argv[0], (unsigned char *)"INTEGER"))) {
        if (argc != 1) error("Syntax");
        iret = *(uint64_t *)(GetPeekAddr(p) & ~(uintptr_t)7);
        targ = T_INT;
        return;
    }

    if ((p = checkstring(argv[0], (unsigned char *)"FLOAT"))) {
        if (argc != 1) error("Syntax");
        fret = *(MMFLOAT *)(GetPeekAddr(p) & ~(uintptr_t)7);
        targ = T_NBR;
        return;
    }

    if (argc != 3) error("Syntax");

    if ((checkstring(argv[0], (unsigned char *)"PROGMEM"))) {
        iret = *((char *)ProgMemory + (int)getinteger(argv[2]));
        targ = T_INT;
        return;
    }

    if ((checkstring(argv[0], (unsigned char *)"VARTBL"))) {
        iret = *((char *)g_vartbl + (int)getinteger(argv[2]));
        targ = T_INT;
        return;
    }

    // default action is the old syntax of  b = PEEK(hiaddr, loaddr)
    iret = *(char *)(uintptr_t)(((int)getinteger(argv[0]) << 16) + (int)getinteger(argv[2]));
    targ = T_INT;
}
