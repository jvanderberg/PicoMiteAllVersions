/*
 * ports/host_native/host_stack.c — hal_stack_floor for the host builds
 * (native, stdio, ansi on macOS / Linux / Windows; WASM has its own in
 * host_wasm_main.c).
 *
 * The floor is the bottom of the calling thread's stack, as the OS or the
 * runtime reports it, plus a margin for the library calls (printf, file
 * I/O) that run below the interpreter's last check. InitBasic calls it on
 * the thread that runs the interpreter.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* pthread_getattr_np */
#endif
#include <stdint.h>
#include "hal/hal_stack.h"

#if defined(_WIN32)
#include <windows.h>
#define HOST_STACK_MARGIN (64 * 1024)
uintptr_t hal_stack_floor(void) {
    /* The thread's stack is one reservation; its base is the lowest page. */
    MEMORY_BASIC_INFORMATION mbi;
    char here = 0;
    if (VirtualQuery(&here, &mbi, sizeof(mbi)) == 0) return 0;
    return (uintptr_t)mbi.AllocationBase + HOST_STACK_MARGIN;
}
#elif defined(__APPLE__)
#include <pthread.h>
#define HOST_STACK_MARGIN (64 * 1024)
uintptr_t hal_stack_floor(void) {
    pthread_t self = pthread_self();
    /* pthread_get_stackaddr_np gives the top of the stack */
    return (uintptr_t)pthread_get_stackaddr_np(self) - pthread_get_stacksize_np(self) + HOST_STACK_MARGIN;
}
#else
#include <pthread.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#define HOST_STACK_MARGIN (64 * 1024)
uintptr_t hal_stack_floor(void) {
    pthread_attr_t attr;
    void * addr = NULL;
    size_t size = 0;
    struct rlimit rl;
    if (pthread_getattr_np(pthread_self(), &attr) != 0) return 0;
    pthread_attr_getstack(&attr, &addr, &size);
    pthread_attr_destroy(&attr);
    /* The main thread's stack grows on demand up to RLIMIT_STACK. glibc
       reports that size; musl reports only the part mapped so far, which
       would put the floor just below the current stack. */
    if (syscall(SYS_gettid) == getpid() && getrlimit(RLIMIT_STACK, &rl) == 0 &&
        rl.rlim_cur != RLIM_INFINITY && rl.rlim_cur > size) {
        uintptr_t top = (uintptr_t)addr + size;
        return top - (uintptr_t)rl.rlim_cur + HOST_STACK_MARGIN;
    }
    return (uintptr_t)addr + HOST_STACK_MARGIN;
}
#endif
