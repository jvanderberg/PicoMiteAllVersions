#pragma once
#include <stdbool.h>
#include <stdint.h>

// Bit offsets include the optional report ID. Zero width means absent.
typedef struct {
    uint16_t bit;
    uint8_t width;
    int16_t min;
    uint16_t max;
} PadField;

typedef struct {
    PadField axis[8], hat;
    uint16_t button[16]; // bit offset + 1, indexed by MMBasic button bit
    uint8_t id, length;
} HidPad;

typedef struct {
    uint8_t lx, ly, rx, ry, left, right;
    uint16_t buttons;
} PadState;

bool hid_pad_parse(HidPad * pad, const uint8_t * desc, unsigned len, uint16_t vid, uint16_t pid);
bool hid_pad_read(const HidPad * pad, const uint8_t * data, unsigned len, PadState * out);
