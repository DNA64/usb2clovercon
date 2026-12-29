// Minimal HID report-descriptor parser for generic (DirectInput-style) gamepads.
#ifndef HID_PARSER_H
#define HID_PARSER_H

#include <stdint.h>
#include <stdbool.h>
#include "gamepad.h"

enum {
    HF_X, HF_Y, HF_Z, HF_RX, HF_RY, HF_RZ, HF_HAT, HF_ACCEL, HF_BRAKE,
    HF_AXIS_COUNT
};

#define HID_MAX_BUTTONS 32

typedef struct {
    uint16_t bit_offset;   // from the start of the report payload (after the report ID byte)
    uint8_t  bit_size;
    uint8_t  report_id;
    int32_t  lmin, lmax;
    bool     present;
} hid_field_t;

typedef struct {
    bool        valid;          // found a joystick/gamepad application collection
    bool        uses_report_ids;
    hid_field_t axis[HF_AXIS_COUNT];
    hid_field_t button[HID_MAX_BUTTONS];   // index = button usage - 1
    uint8_t     num_buttons;
} hid_layout_t;

bool hid_parse_layout(const uint8_t *desc, uint16_t len, hid_layout_t *out);

// Decode one input report into raw values. buttons_out bit n = HID button n+1.
// Returns false if the report is not the gamepad report.
bool hid_decode(const hid_layout_t *L, const uint8_t *report, uint16_t len,
                uint32_t *buttons_out, gamepad_t *pad);

#endif
