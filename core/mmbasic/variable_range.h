#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Drivers retaining BASIC data across statements report live references
// before ERASE or REDIM can release the backing storage.
typedef struct {
    uintptr_t start;
    size_t bytes;
} VariableRange;

static inline bool variable_contains(VariableRange range, const volatile void * ptr) {
    return (uintptr_t)ptr - range.start < range.bytes;
}

bool external_uses_variable(VariableRange range);
bool adc_uses_variable(VariableRange range);
bool pio_uses_variable(VariableRange range);
bool audio_array_uses_variable(VariableRange range);
bool audio_stream_uses_variable(VariableRange range);
bool tcp_stream_uses_variable(VariableRange range);
