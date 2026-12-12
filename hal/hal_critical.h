/*
 * hal/hal_critical.h — a short critical section.
 *
 *   uint32_t hal_critical_enter(void);
 *   void     hal_critical_exit(uint32_t state);
 *
 * Shuts out the port's interrupt handlers, and any other thread or core that
 * signals the interpreter, for a few instructions: a read-modify-write of a
 * word they also update (IntSignal's pending count). enter returns the state
 * exit restores, so the section works whether or not interrupts were already
 * masked. Callable from interrupt handlers, so on ports that run code from
 * flash both functions are RAM-resident.
 *
 * Global HAL conventions apply (see hal/CONTRACT.md).
 */

#ifndef HAL_CRITICAL_H
#define HAL_CRITICAL_H

#include <stdint.h>

uint32_t hal_critical_enter(void);
void hal_critical_exit(uint32_t state);

#endif
