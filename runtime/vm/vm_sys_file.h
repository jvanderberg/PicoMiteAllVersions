#ifndef __VM_SYS_FILE_H
#define __VM_SYS_FILE_H

#include <stdint.h>

void vm_sys_file_reset(void);
void vm_sys_file_print_begin(int fnbr);
void vm_sys_file_print_end(void);
void vm_sys_file_print_buf(int fnbr, const char * buf, int len);
void vm_sys_file_print_str(int fnbr, const uint8_t * mstr);
void vm_sys_file_print_newline(int fnbr);
void vm_sys_file_line_input(int fnbr, uint8_t * dest, int max);

#endif
