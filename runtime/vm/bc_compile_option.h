/*
 * bc_compile_option.h - OPTION COMPILE: RUN through the bytecode VM.
 *
 * Linked from bc_runtime.c on builds with the VM and from bc_unavailable.c
 * on builds without it.
 */
#ifndef BC_COMPILE_OPTION_H
#define BC_COMPILE_OPTION_H

#include <stddef.h>

/* Called by RUN and CHAIN after PrepareProgram. Returns 1 when the VM ran
 * the program, 0 when the caller must interpret it. The program's
 * variables are the interpreter's, so CHAIN's are kept. */
int bc_run_compiled_program(void);

/* RUN, CHAIN and FRUN while the VM runs a program: bc_run_request unwinds
 * the VM, and the RUN, FRUN or CONTINUE that started it takes the request
 * (bc_run_take_request) and starts the next program. */
#define BC_REQUEST_RUN 1
#define BC_REQUEST_RUN_CMM2 2
#define BC_REQUEST_CHAIN 3
#define BC_REQUEST_FRUN 4 /* file "": the program in memory */
int bc_vm_running(void);
int bc_variable_in_use(const void * data, size_t bytes);
void bc_run_request(int kind, const char * file, const char * args);
/* The request, as RUN's "file",args in buf (MAXSTRLEN + 1 bytes) with the
 * arguments at buf + *args_at; 0 when there is none. */
int bc_run_take_request(char * buf, int * args_at);
/* FRUN of file ("": the program in memory), and the RUN, CHAIN and FRUN
 * it ends with. */
void bc_frun_file(const char * file);

/* CONTINUE after the VM's program stopped on an error or a break: returns
 * 0 when ContinuePoint is not the VM's, else goes on with the program and
 * returns when it ends (longjmp to mark if it stops again). */
int bc_run_continue(void);

/* The heap was cleared: the stopped program and any request went with it. */
void bc_run_forget_stopped(void);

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
