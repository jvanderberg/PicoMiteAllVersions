/*
 * vm_sys_file.c — the VM's file syscalls, on the interpreter's file table.
 *
 * PRINT #n and LINE INPUT #n compile to these syscalls; every other file
 * statement and function is bridged to the interpreter.  Both engines use
 * FileTable / hal_fds through FileIO.c, so a file is the same open file
 * to the VM and to anything it bridges, with the interpreter's paths and
 * error messages.
 */

#include <ctype.h>
#include <string.h>

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "FileIO.h"
#include "vm_sys_file.h"

/* While a PRINT #n statement runs, MMCharPos holds file n's column, so
 * TAB() and POS in its items count from it; the console's column waits
 * here, as in the interpreter's cmd_print. */
static int vm_print_fnbr;
static int vm_print_conpos;

void vm_sys_file_reset(void) {
    for (int i = 1; i <= MAXOPENFILES; i++)
        if (FileTable[i].com > MAXCOMPORTS) ForceFileClose(i);
    vm_print_fnbr = 0;
}

void vm_sys_file_print_begin(int fnbr) {
    vm_print_fnbr = (fnbr >= 1 && fnbr <= MAXOPENFILES) ? fnbr : 0;
    if (!vm_print_fnbr) return;
    vm_print_conpos = MMCharPos;
    MMCharPos = FileCharPos[fnbr];
}

void vm_sys_file_print_end(void) {
    if (!vm_print_fnbr) return;
    FileCharPos[vm_print_fnbr] = MMCharPos;
    MMCharPos = vm_print_conpos;
    vm_print_fnbr = 0;
}

/* MMfputs for a C buffer, counting the file's column as cmd_print's
 * print_put does (the console counts its own). */
void vm_sys_file_print_buf(int fnbr, const char * buf, int len) {
    if (fnbr < 0 || fnbr > MAXOPENFILES) {
        error("File number");
        return;
    }
    if (FileTable[fnbr].com > MAXCOMPORTS)
        FilePutStr(len, (char *)buf, fnbr);
    else
        for (int i = 0; i < len; i++) MMfputc((unsigned char)buf[i], fnbr);
    if (fnbr == 0) return;
    for (int i = 0; i < len; i++) {
        unsigned char c = (unsigned char)buf[i];
        if (isprint(c)) MMCharPos++;
        if (c == '\t') MMCharPos = ((MMCharPos - 1) / 8 + 1) * 8 + 1;
        if (c == '\r') MMCharPos = 1;
    }
}

void vm_sys_file_print_str(int fnbr, const uint8_t * mstr) {
    vm_sys_file_print_buf(fnbr, (const char *)mstr + 1, mstr[0]);
}

void vm_sys_file_print_newline(int fnbr) {
    vm_sys_file_print_buf(fnbr, "\r\n", 2);
}

/* LINE INPUT #n, s$ as cmd_lineinput reads it; max is s$'s LENGTH. */
void vm_sys_file_line_input(int fnbr, uint8_t * dest, int max) {
    char line[STRINGSIZE + 1];
    MMgetline(fnbr, line);
    size_t n = strlen(line);
    if (n > (size_t)max) error("String too long");
    memcpy(dest + 1, line, n);
    dest[0] = (uint8_t)n;
}
