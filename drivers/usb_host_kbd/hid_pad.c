// HID joystick fallback, based on rp2350-native-linux boot/usbhost/src/hid.rs.
// Keep just the first usable input report and the controls DEVICE() exposes.
#include "hid_pad.h"
#include <string.h>

typedef struct {
    uint32_t page, width, count, id;
    int32_t min, max;
} Globals;

static int32_t sign_extend(uint32_t v, unsigned bits) {
    uint32_t sign = 1u << (bits - 1);
    return (int32_t)((v ^ sign) - sign);
}

static bool add_control(HidPad * p, const Globals * g, unsigned usage, unsigned bit, bool dragon) {
    // PicoMite button order matches its DualShock decoder. DragonRise
    // numbers the face buttons clockwise from the top (triangle first).
    static const uint8_t standard[] = {13, 11, 12, 10, 4, 0, 14, 9, 3, 1, 2, 15};
    static const uint8_t dragonrise[] = {10, 11, 13, 12, 4, 0, 14, 9, 3, 1, 2, 15};
    static const uint8_t directions[] = {7, 5, 6, 8};
    int key = -1;
    if (g->page == 9 && usage >= 1 && usage <= sizeof standard)
        key = (dragon ? dragonrise : standard)[usage - 1];
    if (g->page == 1 && usage >= 0x90 && usage <= 0x93)
        key = directions[usage - 0x90];
    if (key >= 0 && g->width == 1) {
        p->button[key] = bit + 1;
        return true;
    }
    if (g->min < -32768 || g->max > 65535 || g->max <= g->min || g->min > 32767 || g->max < 0)
        return false;
    PadField * f;
    if (g->page == 1 && usage >= 0x30 && usage <= 0x35)
        f = &p->axis[usage - 0x30];
    else if (g->page == 2 && (usage == 0xc4 || usage == 0xc5))
        f = &p->axis[usage == 0xc5 ? 6 : 7]; // brake, accelerator
    else if (g->page == 1 && usage == 0x39)
        f = &p->hat;
    else
        return false;
    if (!f->width) *f = (PadField){bit, g->width, g->min, g->max};
    return true;
}

bool hid_pad_parse(HidPad * pad, const uint8_t * desc, unsigned len, uint16_t vid, uint16_t pid) {
    memset(pad, 0, sizeof *pad);
    if (!desc) return false;
    Globals g = {0}, stack[4];
    unsigned sp = 0, depth = 0, app = 0;
    unsigned usages[16], count = 0, first = 0, last = 0;
    // Count all Input fields, including padding and unrelated collections.
    struct {
        uint8_t id;
        uint16_t bits;
    } reports[8] = {{0}};
    unsigned used = 0;
    bool found = false;
    for (unsigned pos = 0; pos < len;) {
        unsigned prefix = desc[pos++], size = prefix & 3;
        if (size == 3) size = 4;
        if (prefix == 0xfe || size > len - pos) return false;
        uint32_t v = 0;
        for (unsigned i = 0; i < size; i++) v |= (uint32_t)desc[pos++] << (8 * i);
        int32_t sv = size ? sign_extend(v, size * 8) : 0;
        switch (prefix & 0xfc) {
        case 0x04:
            g.page = v;
            break;
        case 0x14:
            g.min = sv;
            break;
        case 0x24:
            g.max = g.min < 0 ? sv : (int32_t)v;
            break;
        case 0x74:
            g.width = v;
            break;
        case 0x84:
            if (!v || v > 255) return false;
            g.id = v;
            break;
        case 0x94:
            g.count = v;
            break;
        case 0xa4:
            if (sp == 4) return false;
            stack[sp++] = g;
            break;
        case 0xb4:
            if (!sp) return false;
            g = stack[--sp];
            break;
        case 0x08:
            if (count < 16) usages[count++] = v;
            break;
        case 0x18:
            first = v;
            break;
        case 0x28:
            last = v;
            break;
        case 0xa0:
            depth++;
            if (!app && v == 1 && g.page == 1 && count &&
                (usages[0] == 4 || usages[0] == 5 || usages[0] == 8)) app = depth;
            break;
        case 0xc0:
            if (!depth) return false;
            if (depth-- == app) app = 0;
            break;
        case 0x80: {
            unsigned r = 0;
            while (r < used && reports[r].id != g.id) r++;
            if (r == 8) break;
            if (r == used) {
                reports[r].id = g.id;
                reports[r].bits = g.id ? 8 : 0;
                used++;
            }
            unsigned bit = reports[r].bits;
            // The endpoint limit applies per ID. Remember unsupported IDs
            // so later fields cannot restart their offsets at zero.
            if (bit > 512) break;
            if (!g.width || g.count > (512 - bit) / g.width) {
                reports[r].bits = UINT16_MAX;
                if (found && pad->id == g.id) {
                    memset(pad, 0, sizeof *pad);
                    found = false;
                }
                break;
            }
            reports[r].bits += g.width * g.count;
            if (app && (v & 7) == 2 && g.width <= 16 && (!found || g.id == pad->id)) {
                for (unsigned i = 0; i < g.count; i++, bit += g.width) {
                    unsigned u = i < count ? usages[i] : (first && first <= last && i - count <= last - first ? first + i - count : 0);
                    if (add_control(pad, &g, u, bit, vid == 0x79 && pid == 6)) {
                        found = true;
                        pad->id = g.id;
                    }
                }
            }
            if (found && g.id == pad->id) pad->length = (reports[r].bits + 7) / 8;
            break;
        }
        }
        if (!(prefix & 12)) count = first = last = 0; // locals expire at each Main item
    }
    return found && !depth && !sp;
}

static int extract(const PadField * f, const uint8_t * data) {
    unsigned value = 0;
    for (unsigned i = 0; i < f->width; i++) {
        unsigned bit = f->bit + i;
        value |= ((data[bit / 8] >> (bit % 8)) & 1u) << i;
    }
    return f->min < 0 ? sign_extend(value, f->width) : (int)value;
}

static uint8_t axis(const PadField * f, const uint8_t * data, int fallback) {
    if (!f->width) return fallback;
    int v = extract(f, data);
    if (v <= f->min) return 0;
    if (v >= f->max) return 255;
    int span = f->max - f->min;
    return ((v - f->min) * 255 + span / 2) / span;
}

bool hid_pad_read(const HidPad * p, const uint8_t * data, unsigned len, PadState * out) {
    if (!p->length || len < p->length || (p->id && data[0] != p->id)) return false;
    const PadField * a = p->axis;
    bool zr = a[2].width && a[5].width;
    *out = (PadState){
        axis(a, data, 128), axis(a + 1, data, 128),
        axis(a + (zr ? 2 : 3), data, 128), axis(a + (zr ? 5 : 4), data, 128),
        axis(a + 6, data, axis(a + (zr ? 3 : 2), data, 0)),
        axis(a + 7, data, axis(a + (zr ? 4 : 5), data, 0)), 0};
    for (unsigned i = 0; i < 16; i++) {
        if (!p->button[i]) continue;
        unsigned b = p->button[i] - 1;
        if (data[b / 8] & (1u << (b % 8))) out->buttons |= 1u << i;
    }
    if (p->hat.width) {
        enum { N = 128,
               E = 64,
               S = 32,
               W = 256 };
        static const uint16_t hat[] = {N, N | E, E, S | E, S, S | W, W, N | W};
        int h = extract(&p->hat, data) - p->hat.min;
        int span = p->hat.max - p->hat.min + 1;
        if (h >= 0 && h < span && (span == 4 || span == 8)) out->buttons |= hat[h * (8 / span)];
    }
    return true;
}
