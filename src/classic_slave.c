// Wii Classic Controller emulation over I2C (slave address 0x52).
//
// How the NES/SNES Classic Edition talks to a controller:
//   write F0 <- 55, write FB <- 00     "unencrypted" init
//   read 6 bytes from FA               controller ID: 01 00 A4 20 <fmt> 01
//   write FE <- 01|02|03               choose the data format (the SNES Classic uses 3)
//   then, about every frame:
//   write address 00, read 6/8/9 bytes  button + analog report
//
// The register map holds 256 bytes. Reads auto-increment. The report bytes at
// 0x00.. are rebuilt from the newest published state when each read starts.

#include <string.h>
#include "pico/stdlib.h"
#include "pico/i2c_slave.h"
#include "hardware/sync.h"
#include "classic_slave.h"
#include "config.h"

#define CC_I2C_ADDR   0x52

typedef struct {
    i2c_inst_t *i2c;
    uint8_t  regs[256];
    uint8_t  ptr;            // register pointer
    bool     got_ptr;        // first byte of a write transaction already received
    bool     reading;        // inside a read transaction
    cc_state_t state;        // last published state (guarded by spin lock)
    volatile uint32_t reads; // completed console reads of the report (diagnostics)
} cc_ctx_t;

static cc_ctx_t ctx[NUM_PLAYERS];
static spin_lock_t *lock;

static void encode_report(cc_ctx_t *c) {
    cc_state_t s;
    uint32_t irq = spin_lock_blocking(lock);
    s = c->state;
    spin_unlock(lock, irq);

    uint8_t bh = (uint8_t)~(s.buttons >> 8) | 0x01;   // bit 0 of BH reads as 1
    uint8_t bl = (uint8_t)~(s.buttons & 0xFF);
    uint8_t *r = c->regs;

    switch (c->regs[0xFE]) {
    case 3: // 8 bytes, full 8-bit analog
        r[0] = s.lx; r[1] = s.rx; r[2] = s.ly; r[3] = s.ry;
        r[4] = s.lt; r[5] = s.rt; r[6] = bh;   r[7] = bl;
        break;
    case 2: { // 9 bytes, 10-bit sticks (low 2 bits zero) + 8-bit triggers
        r[0] = s.lx; r[1] = s.rx; r[2] = s.ly; r[3] = s.ry;
        r[4] = 0;    r[5] = s.lt; r[6] = s.rt; r[7] = bh; r[8] = bl;
        break;
    }
    default: { // format 1: 6 bytes, packed 6-bit left stick, 5-bit right stick & triggers
        uint8_t lx = s.lx >> 2, ly = s.ly >> 2;
        uint8_t rx = s.rx >> 3, ry = s.ry >> 3;
        uint8_t lt = s.lt >> 3, rt = s.rt >> 3;
        r[0] = (uint8_t)(((rx >> 3) & 0x03) << 6) | (lx & 0x3F);
        r[1] = (uint8_t)(((rx >> 1) & 0x03) << 6) | (ly & 0x3F);
        r[2] = (uint8_t)((rx & 0x01) << 7) | (uint8_t)(((lt >> 3) & 0x03) << 5) | (ry & 0x1F);
        r[3] = (uint8_t)((lt & 0x07) << 5) | (rt & 0x1F);
        r[4] = bh;   r[5] = bl;
        break;
    }
    }
}

static void reg_write(cc_ctx_t *c, uint8_t addr, uint8_t val) {
    if (addr == 0xFE) {
        // Data format select; the ID byte at FE reads back the chosen format.
        c->regs[0xFE] = (val >= 1 && val <= 3) ? val : 1;
        encode_report(c);
        return;
    }
    if (addr < 0x20) return;           // report area is read-only
    if (addr >= 0xFA) return;          // keep the ID intact
    c->regs[addr] = val;               // F0/FB init writes, encryption key area etc.
}

static cc_ctx_t *ctx_for(i2c_inst_t *i2c) {
    for (int i = 0; i < NUM_PLAYERS; i++) if (ctx[i].i2c == i2c) return &ctx[i];
    return &ctx[0];
}

static void i2c_handler(i2c_inst_t *i2c, i2c_slave_event_t ev) {
    cc_ctx_t *c = ctx_for(i2c);
    switch (ev) {
    case I2C_SLAVE_RECEIVE: {
        uint8_t b = i2c_read_byte_raw(i2c);
        if (!c->got_ptr) { c->ptr = b; c->got_ptr = true; }
        else             { reg_write(c, c->ptr, b); c->ptr++; }
        break;
    }
    case I2C_SLAVE_REQUEST:
        if (!c->reading) {
            c->reading = true;
            if (c->ptr < 0x20) encode_report(c);   // snapshot once per read
        }
        i2c_write_byte_raw(i2c, c->regs[c->ptr++]);
        break;
    case I2C_SLAVE_FINISH:
        if (c->reading) c->reads++;
        c->got_ptr = false;
        c->reading = false;
        break;
    default:
        break;
    }
}

static void init_regs(cc_ctx_t *c) {
    memset(c->regs, 0xFF, sizeof c->regs);

    // Calibration block at 0x20 (mirrored at 0x30): max/min/centre for LX, LY, RX, RY,
    // then LT/RT rest values, then two checksum bytes.
    static const uint8_t cal_body[14] = {
        0xE0, 0x20, 0x80,   0xE0, 0x20, 0x80,
        0xE0, 0x20, 0x80,   0xE0, 0x20, 0x80,
        0x00, 0x00,
    };
    uint8_t sum = 0;
    for (int i = 0; i < 14; i++) sum += cal_body[i];
    memcpy(&c->regs[0x20], cal_body, 14);
    c->regs[0x2E] = (uint8_t)(sum + 0x55);
    c->regs[0x2F] = (uint8_t)(sum + 0xAA);
    memcpy(&c->regs[0x30], &c->regs[0x20], 16);

    // ID: Classic Controller (Pro). The FE byte reports the current data format.
    static const uint8_t id[6] = { 0x01, 0x00, 0xA4, 0x20, 0x01, 0x01 };
    memcpy(&c->regs[0xFA], id, 6);

    c->state = (cc_state_t){ .buttons = 0, .lx = 128, .ly = 128, .rx = 128, .ry = 128, .lt = 0, .rt = 0 };
    encode_report(c);
}

void classic_slave_setup(void) {
    lock = spin_lock_instance(spin_lock_claim_unused(true));
    for (int i = 0; i < NUM_PLAYERS; i++) init_regs(&ctx[i]);
}

void classic_slave_start(int player, i2c_inst_t *i2c, uint sda, uint scl) {
    cc_ctx_t *c = &ctx[player];
    c->i2c = i2c;
    gpio_init(sda); gpio_init(scl);
    gpio_set_function(sda, GPIO_FUNC_I2C);
    gpio_set_function(scl, GPIO_FUNC_I2C);
#if I2C_INTERNAL_PULLUPS
    gpio_pull_up(sda); gpio_pull_up(scl);
#else
    gpio_disable_pulls(sda); gpio_disable_pulls(scl);
#endif
    i2c_init(i2c, 400 * 1000);    // the master sets the clock; this only sets up the peripheral
    i2c_slave_init(i2c, CC_I2C_ADDR, &i2c_handler);
}

void classic_slave_publish(int player, const cc_state_t *s) {
    if (player < 0 || player >= NUM_PLAYERS) return;
    uint32_t irq = spin_lock_blocking(lock);
    ctx[player].state = *s;
    spin_unlock(lock, irq);
}

uint32_t classic_slave_reads(int player) {
    return (player >= 0 && player < NUM_PLAYERS) ? ctx[player].reads : 0;
}
