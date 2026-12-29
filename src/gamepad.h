// Controller-agnostic gamepad state and player slot management.
#ifndef GAMEPAD_H
#define GAMEPAD_H

#include <stdint.h>
#include <stdbool.h>
#include "config.h"

// Buttons are named by *position* so that every pad maps the same way:
// SOUTH = bottom face button (Xbox A, PS Cross, Nintendo B) -> SNES B, and so on.
enum {
    GP_SOUTH   = 1u << 0,
    GP_EAST    = 1u << 1,
    GP_WEST    = 1u << 2,
    GP_NORTH   = 1u << 3,
    GP_L1      = 1u << 4,
    GP_R1      = 1u << 5,
    GP_L2      = 1u << 6,
    GP_R2      = 1u << 7,
    GP_SELECT  = 1u << 8,
    GP_START   = 1u << 9,
    GP_L3      = 1u << 10,
    GP_R3      = 1u << 11,
    GP_HOME    = 1u << 12,
    GP_CAPTURE = 1u << 13,
    GP_UP      = 1u << 14,
    GP_DOWN    = 1u << 15,
    GP_LEFT    = 1u << 16,
    GP_RIGHT   = 1u << 17,
};

typedef struct {
    uint32_t buttons;
    int16_t  lx, ly, rx, ry;   // -32768..32767, +Y = down (USB HID convention)
    uint8_t  lt, rt;           // 0..255
    bool     has_dpad;         // false = pad has no D-pad/hat; left stick always drives D-pad
} gamepad_t;

static inline void gamepad_neutral(gamepad_t *p) {
    p->buttons = 0; p->lx = p->ly = p->rx = p->ry = 0; p->lt = p->rt = 0; p->has_dpad = true;
}

// Slot API (implemented in mapping.c). A USB "source" is (dev_addr, instance).
int  slot_attach(uint8_t dev_addr, uint8_t instance, const char *name);  // returns player index or -1
void slot_detach(uint8_t dev_addr, uint8_t instance);
void slot_update(uint8_t dev_addr, uint8_t instance, const gamepad_t *pad);
void slots_task(void);   // call from the main loop
int  slot_player(uint8_t dev_addr, uint8_t instance);
// For the status LED: is a pad assigned to player p, and is any of its buttons held?
bool slot_status(int p, bool *pressed);

#endif
