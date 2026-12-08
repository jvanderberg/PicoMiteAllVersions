/*
 * hal/hal_stack.h — the bounds of the stack MMBasic runs on.
 *
 * The interpreter recurses on the C stack (expressions, argument lists,
 * SUB and FUNCTION calls), so it checks the stack pointer against a floor
 * and raises "Stack overflow" before the stack runs into whatever lies
 * below it. The stack grows down.
 *
 *   uintptr_t hal_stack_floor(void);
 *
 * Returns the lowest address the interpreter's stack may reach. The port
 * includes the margin it needs below that for the work done between two
 * checks: library calls such as printf, interrupt handlers that share the
 * stack, window spills. MMBasic reads it once, in InitBasic, on the thread
 * or task that runs the interpreter, so a port that asks the OS for the
 * current thread's stack gets the right one.
 *
 * Global HAL conventions apply (see hal/CONTRACT.md).
 */

#ifndef HAL_STACK_H
#define HAL_STACK_H

#include <stdint.h>

uintptr_t hal_stack_floor(void);

#endif
