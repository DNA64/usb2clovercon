// Emulates a Wii Classic Controller (as used by the NES/SNES Classic Edition)
// on an RP2040 I2C peripheral in slave mode, address 0x52.
#ifndef CLASSIC_SLAVE_H
#define CLASSIC_SLAVE_H

#include <stdint.h>
#include "hardware/i2c.h"

// Classic Controller button bits, laid out as (byte BH << 8) | byte BL, active-HIGH here.
// They are inverted on the wire.
enum {
    CC_DU    = 1u << 0,   // BL
    CC_DL    = 1u << 1,
    CC_ZR    = 1u << 2,
    CC_X     = 1u << 3,
    CC_A     = 1u << 4,
    CC_Y     = 1u << 5,
    CC_B     = 1u << 6,
    CC_ZL    = 1u << 7,
    CC_R     = 1u << 9,   // BH (bit 8 is always 1 on the wire)
    CC_PLUS  = 1u << 10,
    CC_HOME  = 1u << 11,
    CC_MINUS = 1u << 12,
    CC_L     = 1u << 13,
    CC_DD    = 1u << 14,
    CC_DR    = 1u << 15,
};

typedef struct {
    uint16_t buttons;          // CC_* bits, 1 = pressed
    uint8_t  lx, ly, rx, ry;   // 0..255, centre 128, +Y = up
    uint8_t  lt, rt;           // 0..255
} cc_state_t;

// Set up the register map and spin lock. Call once, on core 0.
void classic_slave_setup(void);

// Start the I2C slave for a player on the *calling* core (the IRQ follows the core).
void classic_slave_start(int player, i2c_inst_t *i2c, uint sda, uint scl);

// Publish new controller state for a player (any core).
void classic_slave_publish(int player, const cc_state_t *s);

// Number of reads the console has made from this player's controller (diagnostics).
uint32_t classic_slave_reads(int player);

#endif
