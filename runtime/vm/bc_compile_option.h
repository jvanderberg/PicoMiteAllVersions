/*
 * bc_compile_option.h - OPTION COMPILE: RUN through the bytecode VM.
 *
 * Linked from bc_runtime.c on builds with the VM and from bc_unavailable.c
 * on builds without it.
 */
#ifndef BC_COMPILE_OPTION_H
#define BC_COMPILE_OPTION_H

#include <stddef.h>

/* Called by RUN after PrepareProgram. Returns 1 when the VM ran the
 * program, 0 when the caller must interpret it. */
int bc_run_compiled_program(void);

/* MM.INFO(COMPILE) text: "OFF", "ON" (nothing run yet), "VM", or
 * "TEXT: <reason>" for a RUN that fell back to the interpreter. */
void bc_compile_status(char * out, size_t len);

/* MM.INFO handler: returns 1 and sets sret/targ when `ep` is COMPILE. */
int bc_compile_mminfo(unsigned char * ep);

/* While the VM runs the program in ProgMemory (RUN, bare FRUN): the start
 * of the program line it is executing, so error() reports that line as the
 * interpreter would. NULL otherwise. */
unsigned char * bc_vm_error_line_ptr(void);

/* Hands the lines the VM ran last to the interpreter's TRACE LIST buffer. */
void bc_vm_trace_publish(void);

/* TRACE ON under the VM: prints the line number as the interpreter does. */
void bc_vm_trace_print(unsigned line);

#endif
