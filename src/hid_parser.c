#include <string.h>
#include "hid_parser.h"

#define PAGE_DESKTOP    0x01
#define PAGE_SIMULATION 0x02
#define PAGE_BUTTON     0x09

#define MAX_USAGES      16

typedef struct {
    uint16_t page;
    int32_t  lmin, lmax;
    uint32_t lmax_u;
    uint32_t rsize, rcount;
    uint8_t  rid;
} globals_t;

static int axis_index(uint16_t page, uint16_t usage) {
    if (page == PAGE_DESKTOP) {
        switch (usage) {
        case 0x30: return HF_X;  case 0x31: return HF_Y;  case 0x32: return HF_Z;
        case 0x33: return HF_RX; case 0x34: return HF_RY; case 0x35: return HF_RZ;
        case 0x39: return HF_HAT;
        }
    } else if (page == PAGE_SIMULATION) {
        if (usage == 0xC4) return HF_ACCEL;
        if (usage == 0xC5) return HF_BRAKE;
    }
    return -1;
}

static int32_t item_signed(const uint8_t *d, uint8_t size) {
    switch (size) {
    case 1: return (int8_t)d[0];
    case 2: return (int16_t)(d[0] | (d[1] << 8));
    case 4: return (int32_t)(d[0] | (d[1] << 8) | (d[2] << 16) | ((uint32_t)d[3] << 24));
    }
    return 0;
}

static uint32_t item_unsigned(const uint8_t *d, uint8_t size) {
    switch (size) {
    case 1: return d[0];
    case 2: return d[0] | (d[1] << 8);
    case 4: return d[0] | (d[1] << 8) | (d[2] << 16) | ((uint32_t)d[3] << 24);
    }
    return 0;
}

bool hid_parse_layout(const uint8_t *desc, uint16_t len, hid_layout_t *L) {
    memset(L, 0, sizeof *L);

    globals_t g = {0}, stack[4];
    int sp = 0;

    uint32_t usages[MAX_USAGES]; int n_usages = 0;
    uint32_t umin = 0, umax = 0; bool have_range = false;

    static uint16_t offsets[256];             // bit offset per report ID
    memset(offsets, 0, sizeof offsets);
    int depth = 0, app_depth = -1;            // depth of the gamepad application collection

    const uint8_t *p = desc, *end = desc + len;
    while (p < end) {
        uint8_t prefix = *p++;
        if (prefix == 0xFE) {                 // long item: skip
            if (p + 2 > end) break;
            p += 2 + p[0];
            continue;
        }
        uint8_t size = prefix & 3; if (size == 3) size = 4;
        uint8_t type = (prefix >> 2) & 3;
        uint8_t tag  = (prefix >> 4) & 0xF;
        if (p + size > end) break;
        const uint8_t *d = p;
        p += size;
        uint32_t uval = item_unsigned(d, size);

        if (type == 1) {                      // Global
            switch (tag) {
            case 0: g.page = (uint16_t)uval; break;
            case 1: g.lmin = item_signed(d, size); break;
            case 2: g.lmax = item_signed(d, size); g.lmax_u = uval; break;
            case 7: g.rsize = uval; break;
            case 8: g.rid = (uint8_t)uval; L->uses_report_ids = true; break;
            case 9: g.rcount = uval; break;
            case 10: if (sp < 4) stack[sp++] = g; break;
            case 11: if (sp > 0) g = stack[--sp]; break;
            }
        } else if (type == 2) {               // Local
            switch (tag) {
            case 0: if (n_usages < MAX_USAGES)
                        usages[n_usages++] = (size == 4) ? uval : ((uint32_t)g.page << 16) | uval;
                    break;
            case 1: umin = (size == 4) ? uval : ((uint32_t)g.page << 16) | uval; have_range = true; break;
            case 2: umax = (size == 4) ? uval : ((uint32_t)g.page << 16) | uval; have_range = true; break;
            }
        } else if (type == 0) {               // Main
            if (tag == 10) {                  // Collection
                if (uval == 1 && app_depth < 0 && n_usages > 0) {
                    uint32_t u = usages[0];
                    if ((u >> 16) == PAGE_DESKTOP &&
                        ((u & 0xFFFF) == 0x04 || (u & 0xFFFF) == 0x05 || (u & 0xFFFF) == 0x08)) {
                        app_depth = depth;
                        L->valid = true;
                    }
                }
                depth++;
            } else if (tag == 12) {           // End collection
                depth--;
                if (depth == app_depth) app_depth = -2;   // done with the first gamepad collection
            } else if (tag == 8) {            // Input
                bool constant = uval & 1;
                // e.g. "Logical Max (255)" encoded in 1 byte reads as -1 when signed
                int32_t lmax = (g.lmin >= 0 && g.lmax < g.lmin) ? (int32_t)g.lmax_u : g.lmax;
                uint16_t *off = &offsets[g.rid];
                for (uint32_t i = 0; i < g.rcount; i++) {
                    uint32_t u = 0;
                    if (n_usages) u = usages[i < (uint32_t)n_usages ? i : (uint32_t)n_usages - 1];
                    else if (have_range) { u = umin + i; if (u > umax) u = umax; }

                    if (!constant && app_depth >= 0 && u) {
                        uint16_t page = u >> 16, usage = u & 0xFFFF;
                        hid_field_t f = { .bit_offset = *off, .bit_size = (uint8_t)g.rsize,
                                          .report_id = g.rid, .lmin = g.lmin, .lmax = lmax, .present = true };
                        int ax = axis_index(page, usage);
                        // Cheap pads (DragonRise chips, Genesis Mini) declare X several times;
                        // only the last copy carries the real D-pad, so the last one wins.
                        if (ax >= 0) L->axis[ax] = f;
                        else if (page == PAGE_BUTTON && usage >= 1 && usage <= HID_MAX_BUTTONS &&
                                 !L->button[usage - 1].present) {
                            L->button[usage - 1] = f;
                            if (usage > L->num_buttons) L->num_buttons = (uint8_t)usage;
                        }
                    }
                    *off += (uint16_t)g.rsize;
                }
            }
            // Locals reset after every main item
            n_usages = 0; have_range = false; umin = umax = 0;
        }
    }
    return L->valid;
}

static int32_t extract(const uint8_t *buf, uint16_t len, const hid_field_t *f) {
    uint32_t v = 0;
    for (int i = 0; i < f->bit_size && i < 32; i++) {
        uint32_t bit = f->bit_offset + i;
        if ((bit >> 3) >= len) break;
        if (buf[bit >> 3] & (1u << (bit & 7))) v |= 1u << i;
    }
    if (f->lmin < 0 && f->bit_size < 32 && (v & (1u << (f->bit_size - 1))))
        v |= ~((1u << f->bit_size) - 1);          // sign-extend
    return (int32_t)v;
}

static int16_t norm_axis(const hid_field_t *f, int32_t v) {
    int32_t lo = f->lmin, hi = f->lmax;
    if (hi <= lo) return 0;
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    int64_t n = ((int64_t)(v - lo) * 65535) / (hi - lo) - 32768;
    return (int16_t)n;
}

static uint8_t norm_trigger(const hid_field_t *f, int32_t v) {
    int32_t lo = f->lmin, hi = f->lmax;
    if (hi <= lo) return 0;
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return (uint8_t)(((int64_t)(v - lo) * 255) / (hi - lo));
}

bool hid_decode(const hid_layout_t *L, const uint8_t *report, uint16_t len,
                uint32_t *buttons_out, gamepad_t *pad) {
    if (!L->valid) return false;

    // Which report ID carries the gamepad? Use the one the X axis or button 1 lives in.
    uint8_t want = L->axis[HF_X].present ? L->axis[HF_X].report_id : L->button[0].report_id;
    if (L->uses_report_ids) {
        if (len < 1 || report[0] != want) return false;
        report++; len--;
    }

    gamepad_neutral(pad);
    const hid_field_t *a = L->axis;

    if (a[HF_X].present) pad->lx = norm_axis(&a[HF_X], extract(report, len, &a[HF_X]));
    if (a[HF_Y].present) pad->ly = norm_axis(&a[HF_Y], extract(report, len, &a[HF_Y]));

    // Right stick: Z/Rz is the common DirectInput layout (then Rx/Ry are triggers);
    // otherwise Rx/Ry is the right stick.
    if (a[HF_Z].present && a[HF_RZ].present) {
        pad->rx = norm_axis(&a[HF_Z],  extract(report, len, &a[HF_Z]));
        pad->ry = norm_axis(&a[HF_RZ], extract(report, len, &a[HF_RZ]));
        if (a[HF_RX].present) pad->lt = norm_trigger(&a[HF_RX], extract(report, len, &a[HF_RX]));
        if (a[HF_RY].present) pad->rt = norm_trigger(&a[HF_RY], extract(report, len, &a[HF_RY]));
    } else if (a[HF_RX].present && a[HF_RY].present) {
        pad->rx = norm_axis(&a[HF_RX], extract(report, len, &a[HF_RX]));
        pad->ry = norm_axis(&a[HF_RY], extract(report, len, &a[HF_RY]));
    }
    if (a[HF_BRAKE].present) pad->lt = norm_trigger(&a[HF_BRAKE], extract(report, len, &a[HF_BRAKE]));
    if (a[HF_ACCEL].present) pad->rt = norm_trigger(&a[HF_ACCEL], extract(report, len, &a[HF_ACCEL]));

    pad->has_dpad = a[HF_HAT].present;
    if (a[HF_HAT].present) {
        int32_t v = extract(report, len, &a[HF_HAT]) - a[HF_HAT].lmin;
        int32_t range = a[HF_HAT].lmax - a[HF_HAT].lmin;
        static const uint32_t dir8[8] = {
            GP_UP, GP_UP | GP_RIGHT, GP_RIGHT, GP_DOWN | GP_RIGHT,
            GP_DOWN, GP_DOWN | GP_LEFT, GP_LEFT, GP_UP | GP_LEFT };
        if (range == 7 && v >= 0 && v <= 7)      pad->buttons |= dir8[v];
        else if (range == 3 && v >= 0 && v <= 3) pad->buttons |= dir8[v * 2];
    }

    uint32_t btn = 0;
    for (int i = 0; i < L->num_buttons; i++)
        if (L->button[i].present && extract(report, len, &L->button[i])) btn |= 1u << i;
    *buttons_out = btn;
    return true;
}
