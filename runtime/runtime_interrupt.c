#include "runtime/runtime.h"

#include <string.h>

#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "hal/hal_time.h"
#include "hal/hal_critical.h"
#include "MM_Misc.h"
#include "Memory.h"
#include "shared/audio/audio_runtime.h"
#include "shared/net/mm_net_interrupts.h"
#include "drivers/i2c_bus/I2C.h"

#ifndef MMB_HOT_FUNC
#define MMB_HOT_FUNC(name) name
#endif

volatile IntReady_t IntReady;

/* Called by an interrupt source (ISR, callback or command) when it has an
   interrupt ready, so that check_interrupt() scans after the next statement.
   In RAM: the millisecond timer's interrupt calls it. */
void __not_in_flash_func(IntSignal)(void) {
    uint32_t save = hal_critical_enter();
    if (IntReady.count != 0xFFFF) IntReady.count++;
    hal_critical_exit(save);
}

/* check_interrupt() saw IntReady.any set: consume one signal and scan, or scan
   because a polled source is armed. Returns 0 when only interrupt pins are to
   be watched (the caller asks its port whether one has moved). Sources only
   ever add to the count, so this cannot underflow. */
int MMB_HOT_FUNC(IntTake)(void) {
    if (IntReady.count) {
        uint32_t save = hal_critical_enter();
        IntReady.count--;
        hal_critical_exit(save);
        return 1;
    }
    return (IntReady.poll & INT_POLL_SCAN) != 0;
}

/* The depth ON ERROR SKIP's count is used up at, saved with the count while an
   interrupt runs.  Interrupts do not nest, so one slot holds it. */
static int saved_error_skip_depth;

void MMB_HOT_FUNC(mmbasic_runtime_interrupt_save_error_state)(
    int * saved_option_error_skip,
    char * saved_error_message,
    size_t saved_error_message_size,
    int * saved_errno,
    int * option_error_skip,
    char * error_message,
    int * errno_value) {
    if (saved_option_error_skip) {
        *saved_option_error_skip = option_error_skip ? *option_error_skip : 0;
    }
    saved_error_skip_depth = ErrorSkipDepth;
    if (option_error_skip) *option_error_skip = 0;
    if (saved_error_message && saved_error_message_size && error_message) {
        strncpy(saved_error_message, error_message, saved_error_message_size - 1);
        saved_error_message[saved_error_message_size - 1] = '\0';
    }
    if (saved_errno && errno_value) *saved_errno = *errno_value;
    if (error_message) *error_message = '\0';
    if (errno_value) *errno_value = 0;
}

void MMB_HOT_FUNC(mmbasic_runtime_interrupt_restore_error_state)(
    int saved_option_error_skip,
    const char * saved_error_message,
    int saved_errno,
    int * option_error_skip,
    char * error_message,
    int * errno_value) {
    ErrorSkipDepth = saved_error_skip_depth;
    if (option_error_skip) {
        /* + 1 for IRETURN itself, where ExecuteProgram counts it */
        *option_error_skip = saved_option_error_skip > 0
                                 ? saved_option_error_skip + (ExecDepth <= ErrorSkipDepth ? 1 : 0)
                                 : saved_option_error_skip;
    }
    if (error_message && saved_error_message) strcpy(error_message, saved_error_message);
    if (errno_value) *errno_value = saved_errno;
}

void MMB_HOT_FUNC(mmbasic_runtime_interrupt_leave_state)(
    unsigned char ** nextstmt_slot,
    unsigned char ** interrupt_return_slot,
    int * local_index,
    mmbasic_runtime_clear_vars_fn clear_vars,
    bool * temp_memory_changed,
    char * current_interrupt_name) {
    if (nextstmt_slot && interrupt_return_slot) {
        *nextstmt_slot = *interrupt_return_slot;
        *interrupt_return_slot = NULL;
    }
    IntSignal(); // scan once more: another interrupt may be due, or a level one (COM data left unread) still true
    if (local_index && *local_index && clear_vars) clear_vars((*local_index)--, true);
    if (temp_memory_changed) *temp_memory_changed = true;
    if (current_interrupt_name) *current_interrupt_name = '\0';
}

/*
 * Interrupt sources shared by both dispatchers: mmbasic_runtime_check_interrupt
 * below and the Pico's checkdetailinterrupts (MM_Misc.c). The *_pending
 * helpers return the target of a due interrupt and re-arm it, or NULL.
 * mmbasic_runtime_advance_tick_timers is the SETTICK clock for ports without
 * a millisecond timer interrupt (host builds, ESP32).
 */
unsigned char * mmbasic_runtime_pid_interrupt_pending(void) {
    for (int i = 1; i <= MAXPID; i++) {
        if (PIDchannels[i].interrupt != NULL && hal_time_us_64() > PIDchannels[i].timenext && PIDchannels[i].active) {
            PIDchannels[i].timenext = hal_time_us_64() + (PIDchannels[i].PIDparams->T * 1000000);
            return (unsigned char *)PIDchannels[i].interrupt;
        }
    }
    return NULL;
}

unsigned char * mmbasic_runtime_onkey_interrupt_pending(void) {
    // check for an  ON KEY loc  interrupt
    if (KeyInterrupt != NULL && Keycomplete) {
        Keycomplete = false;
        return (unsigned char *)KeyInterrupt;
    }
    if (OnKeyGOSUB && kbhitConsole()) return OnKeyGOSUB;
    return NULL;
}

unsigned char * mmbasic_runtime_tick_interrupt_pending(void) {
    // check if one of the tick interrupts is enabled and if it has occured
    for (int i = 0; i < NBRSETTICKS; i++) {
        if (TickInt[i] != NULL && TickTimer[i] > TickPeriod[i]) {
            // reset for the next tick but skip any ticks completely missed
            while (TickTimer[i] > TickPeriod[i]) TickTimer[i] -= TickPeriod[i];
            if (TickInt[i]) return TickInt[i];
        }
    }
    return NULL;
}

void mmbasic_runtime_advance_tick_timers(uint64_t now_ms) {
    static uint64_t last_ms;
    if (last_ms == 0 || now_ms < last_ms) {
        last_ms = now_ms;
        return;
    }
    uint64_t delta_ms = now_ms - last_ms;
    if (delta_ms == 0) return;
    last_ms = now_ms;
    if (delta_ms > 0x10000000ULL) delta_ms = 0x10000000ULL;
    for (int i = 0; i < NBRSETTICKS; i++) {
        if (!TickActive[i]) continue;
        int64_t t = (int64_t)TickTimer[i] + (int64_t)delta_ms;
        /* the scan fires a tick once TickTimer > TickPeriod, so signal when
           it first gets there; the scan then winds it back */
        if (TickTimer[i] <= TickPeriod[i] && t > TickPeriod[i]) IntSignal();
        TickTimer[i] = t > 0x40000000 ? 0x40000000 : (int)t;
    }
}

/*
 * Shared check_interrupt / cmd_ireturn for any port whose dispatch
 * surface follows the host_native / esp32 shape. Encapsulates the
 * "drain TCP/MQTT/UDP flags → save error state → cmdSUB trampoline"
 * logic that previously had two near-verbatim copies. Pico's
 * check_interrupt is a separate, more elaborate function (see
 * MM_Misc.c:checkdetailinterrupts) and does not use this path; pc386
 * stubs both functions and also does not use this path.
 *
 * The audit found host_native was missing the `udp_pending` hook the
 * ESP32 had; the dispatch adapter exposes the slot so any port can
 * plumb a non-blocking pending check alongside the UDPreceive flag.
 */
/* The target of a due interrupt, taken (its source re-armed), or NULL. For
 * check_interrupt below, and for an engine that enters the target itself. */
unsigned char * MMB_HOT_FUNC(mmbasic_runtime_interrupt_due)(
    const mmbasic_runtime_interrupt_dispatch_adapter * adapter) {
    if (!adapter) return NULL;
    if (adapter->service) adapter->service();
    if (!IntReady.any) return NULL; // quick exit: nothing signalled and nothing to poll
    if (InterruptReturn != NULL) return NULL;
    if (!IntTake()) return NULL;

    /* Same priority order as the Pico checkdetailinterrupts: PID and
     * ON KEY first, the SETTICK timers last. */
    unsigned char * intaddr = mmbasic_runtime_pid_interrupt_pending();
    if (!intaddr) intaddr = mmbasic_runtime_onkey_interrupt_pending();
    if (intaddr) {
        /* PID or ON KEY target. */
    } else if (TCPreceiveInterrupt && (TCPreceived ||
                                       (adapter->tcp_pending && adapter->tcp_pending()))) {
        intaddr = (unsigned char *)TCPreceiveInterrupt;
        TCPreceived = false;
    } else if (MQTTInterrupt && MQTTComplete) {
        intaddr = (unsigned char *)MQTTInterrupt;
        MQTTComplete = false;
    } else if (UDPinterrupt && (UDPreceive ||
                                (adapter->udp_pending && adapter->udp_pending()))) {
        intaddr = (unsigned char *)UDPinterrupt;
        UDPreceive = false;
    } else if (i2c_slave_interrupt_pending(&intaddr)) {
        /* I2C slave receive/send event; target registered by I2C SLAVE OPEN. */
    } else if (audio_interrupt_pending(&intaddr)) {
        /* Audio owns the legacy WAVcomplete/WAVInterrupt state; this just
         * consumes a completed PLAY-file/TONE callback target. */
    } else if ((intaddr = mmbasic_runtime_tick_interrupt_pending()) != NULL) {
        /* SETTICK target. */
    }
    return intaddr;
}

int MMB_HOT_FUNC(mmbasic_runtime_check_interrupt)(
    const mmbasic_runtime_interrupt_dispatch_adapter * adapter) {
    if (!adapter) return 0;
    if (CurrentLinePtr == NULL) { // immediate mode: service only
        if (adapter->service) adapter->service();
        return 0;
    }
    unsigned char * intaddr = mmbasic_runtime_interrupt_due(adapter);
    if (!intaddr) return 0;

    g_LocalIndex++;
    mmbasic_runtime_interrupt_save_error_state(
        adapter->save_option_error_skip,
        adapter->save_error_message,
        adapter->save_error_message_size,
        adapter->save_errno,
        &OptionErrorSkip, MMErrMsg, &MMerrno);
    InterruptReturn = nextstmt;

    if (adapter->commandtbl_decode &&
        adapter->commandtbl_decode(intaddr) == cmdSUB) {
        if (gosubindex >= MAXGOSUB) error("Too many SUBs for interrupt");
        intaddr = mmbasic_runtime_interrupt_prepare_sub_return(
            cmdIRET, C_BASETOKEN, intaddr,
            CurrentInterruptName, MAXVARLEN, true,
            adapter->interrupt_return_token,
            adapter->interrupt_return_token_size,
            &gosubindex, errorstack, gosubstack, CurrentLinePtr,
            &g_LocalIndex);
    }

    nextstmt = intaddr;
    return 1;
}

void MMB_HOT_FUNC(mmbasic_runtime_cmd_ireturn)(
    const mmbasic_runtime_interrupt_dispatch_adapter * adapter) {
    if (InterruptReturn == NULL) error("Not in interrupt");
    checkend(cmdline);
    mmbasic_runtime_interrupt_leave_state(&nextstmt, &InterruptReturn,
                                          &g_LocalIndex, ClearVars,
                                          &g_TempMemoryIsChanged,
                                          CurrentInterruptName);
    if (!adapter) return;
    int saved_skip = adapter->save_option_error_skip
                         ? *adapter->save_option_error_skip
                         : 0;
    int saved_errno = adapter->save_errno ? *adapter->save_errno : 0;
    mmbasic_runtime_interrupt_restore_error_state(
        saved_skip,
        adapter->save_error_message,
        saved_errno,
        &OptionErrorSkip, MMErrMsg, &MMerrno);
}

unsigned char * MMB_HOT_FUNC(
    mmbasic_runtime_interrupt_prepare_sub_return)(
    unsigned int ireturn_token,
    unsigned int token_base,
    unsigned char * interrupt_addr,
    char * current_interrupt_name,
    size_t interrupt_name_copy_len,
    bool terminate_interrupt_name,
    char * return_token,
    size_t return_token_size,
    int * gosub_index,
    unsigned char ** error_stack,
    unsigned char ** gosub_stack,
    unsigned char * current_line_ptr,
    int * local_index) {
    if (current_interrupt_name && interrupt_name_copy_len) {
        strncpy(current_interrupt_name, (const char *)interrupt_addr + 2,
                interrupt_name_copy_len);
        if (terminate_interrupt_name) {
            current_interrupt_name[interrupt_name_copy_len] = '\0';
        }
    }
    if (return_token && return_token_size >= 2) {
        return_token[0] = (char)((ireturn_token & 0x7f) + token_base);
        return_token[1] = (char)((ireturn_token >> 7) + token_base);
        if (return_token_size > 2) return_token[2] = '\0';
    }
    if (gosub_index && error_stack && gosub_stack) {
        error_stack[*gosub_index] = current_line_ptr;
        gosub_stack[(*gosub_index)++] = (unsigned char *)return_token;
    }
    if (local_index) (*local_index)++;
    while (*interrupt_addr) interrupt_addr++;
    return interrupt_addr;
}
