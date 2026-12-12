/*
 * Bytecode VM unavailable stub.
 *
 * Linked by ports that do not opt in to cmake/bytecode_vm.cmake. Keeps the
 * shared command table and MEMORY diagnostics linkable while making FRUN a
 * clear runtime error.
 */
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "MMBasic.h"
#include "FileIO.h"
#include "Memory.h"
#include "bc_run_diag.h"
#include "bc_compile_option.h"

int bc_bridge_last_vm_line = 0;
const char * bc_bridge_last_stmt(void) {
    return "";
}

void cmd_frun(void) {
    error("FRUN not available in this build");
}

int bc_run_compiled_program(void) {
    return 0;
}

int bc_variable_in_use(const void * data, size_t bytes) {
    (void)data;
    (void)bytes;
    return 0;
}

int bc_vm_running(void) {
    return 0;
}

void bc_run_request(int kind, const char * file, const char * args) {
    (void)kind;
    (void)file;
    (void)args;
}

int bc_run_take_request(char * buf, int * args_at) {
    (void)buf;
    (void)args_at;
    return 0;
}

void bc_frun_file(const char * file) {
    (void)file;
}

int bc_run_continue(void) {
    return 0;
}

void bc_run_forget_stopped(void) {}

void bc_compile_status(char * out, size_t len) {
    snprintf(out, len, "%s", Option.Compile != OPTION_COMPILE_OFF ? "TEXT: no compiler in this build" : "OFF");
}

int bc_compile_mminfo(unsigned char * ep) {
    if (!checkstring(ep, (unsigned char *)"COMPILE")) return 0;
    sret = GetTempMemory(STRINGSIZE);
    bc_compile_status((char *)sret, MAXSTRLEN);
    CtoM(sret);
    targ = T_STR;
    return 1;
}

unsigned char * bc_vm_error_line_ptr(void) {
    return NULL;
}

int bc_run_source_string(const char * source, const char * source_name) {
    (void)source;
    (void)source_name;
    error("FRUN not available in this build");
    return 0;
}

void * bc_alloc(size_t size) {
    (void)size;
    return NULL;
}
void bc_free(void * ptr) {
    (void)ptr;
}
void bc_alloc_reset(void) {}
void * bc_compile_alloc(size_t size) {
    (void)size;
    return NULL;
}
void bc_compile_free(void * ptr) {
    (void)ptr;
}
void bc_compile_release_all(void) {}
int bc_compile_owns(const void * ptr) {
    (void)ptr;
    return 0;
}
size_t bc_alloc_bytes_used(void) {
    return 0;
}
size_t bc_alloc_bytes_high_water(void) {
    return 0;
}
size_t bc_alloc_bytes_capacity(void) {
    return 0;
}
size_t bc_alloc_usable_size(void * ptr) {
    (void)ptr;
    return 0;
}
int bc_alloc_owns(const void * ptr) {
    (void)ptr;
    return 0;
}
size_t bc_alloc_bytes_used_peek(void) {
    return 0;
}
size_t bc_alloc_bytes_high_water_peek(void) {
    return 0;
}
size_t bc_compile_bytes_used(void) {
    return 0;
}
size_t bc_compile_bytes_free(void) {
    return 0;
}
size_t bc_runtime_bytes_limit(void) {
    return 0;
}

void bc_run_diag_reset(void) {}
void bc_run_diag_note_before_clear(unsigned old_used, unsigned old_free, unsigned old_contig) {
    (void)old_used;
    (void)old_free;
    (void)old_contig;
}
void bc_run_diag_note_after_clear(unsigned old_used, unsigned old_free, unsigned old_contig) {
    (void)old_used;
    (void)old_free;
    (void)old_contig;
}
void bc_run_diag_note_after_vm_reset(unsigned old_used, unsigned old_free, unsigned old_contig,
                                     unsigned vm_used, unsigned c_used, unsigned c_free, unsigned cap) {
    (void)old_used;
    (void)old_free;
    (void)old_contig;
    (void)vm_used;
    (void)c_used;
    (void)c_free;
    (void)cap;
}
void bc_run_diag_note_load(char fs, unsigned size, unsigned old_free, unsigned vm_cfree) {
    (void)fs;
    (void)size;
    (void)old_free;
    (void)vm_cfree;
}
void bc_run_diag_note_source_alloc_fail(unsigned need, unsigned cfree, unsigned cap) {
    (void)need;
    (void)cfree;
    (void)cap;
}
void bc_run_diag_note_vm_stage(BCRunVmStage stage, unsigned vm_used, unsigned vm_hw,
                               unsigned c_used, unsigned c_free, unsigned r_lim, unsigned cap) {
    (void)stage;
    (void)vm_used;
    (void)vm_hw;
    (void)c_used;
    (void)c_free;
    (void)r_lim;
    (void)cap;
}
void bc_run_diag_dump(const char * reason) {
    (void)reason;
}

void bc_crash_dump_if_any(void) {}
void bc_crash_save_fault(void) {}
