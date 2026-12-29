// Player slots and translation of a generic gamepad to Classic Controller state.

#include <stdio.h>
#include "pico/stdlib.h"
#include "gamepad.h"
#include "classic_slave.h"
#include "config.h"

typedef struct {
    bool      used;
    uint8_t   dev_addr, instance;
    gamepad_t pad;
    uint32_t  combo_start_ms;   // when SELECT+START started being held (0 = not held)
    bool      combo_fired;
} slot_t;

static slot_t slots[NUM_PLAYERS];

static const uint detect_pins[2] = { P1_DETECT_PIN, P2_DETECT_PIN };

static void set_detect(int p, bool on) {
#if DETECT_ALWAYS_HIGH
    (void)on;
    gpio_put(detect_pins[p], 1);
#else
    gpio_put(detect_pins[p], on);
#endif
}

static int find(uint8_t dev_addr, uint8_t instance) {
    for (int i = 0; i < NUM_PLAYERS; i++)
        if (slots[i].used && slots[i].dev_addr == dev_addr && slots[i].instance == instance) return i;
    return -1;
}

int slot_player(uint8_t dev_addr, uint8_t instance) { return find(dev_addr, instance); }

int slot_attach(uint8_t dev_addr, uint8_t instance, const char *name) {
    int p = find(dev_addr, instance);
    if (p >= 0) return p;
    for (int i = 0; i < NUM_PLAYERS; i++) {
        if (!slots[i].used) {
            slots[i] = (slot_t){ .used = true, .dev_addr = dev_addr, .instance = instance };
            gamepad_neutral(&slots[i].pad);
            set_detect(i, true);
            printf("[P%d] %s connected (addr %u, if %u)\n", i + 1, name, dev_addr, instance);
            return i;
        }
    }
    printf("No free player slot for %s\n", name);
    return -1;
}

void slot_detach(uint8_t dev_addr, uint8_t instance) {
    int p = find(dev_addr, instance);
    if (p < 0) return;
    slots[p].used = false;
    gamepad_neutral(&slots[p].pad);
    set_detect(p, false);
    printf("[P%d] disconnected\n", p + 1);
}

void slot_update(uint8_t dev_addr, uint8_t instance, const gamepad_t *pad) {
    int p = find(dev_addr, instance);
    if (p >= 0) slots[p].pad = *pad;
}

static uint8_t axis_to_u8(int16_t v, bool invert) {
    int32_t x = (v >> 8) + 128;       // -128..127 -> 0..255
    if (invert) x = 255 - x;
    if (x < 0) x = 0;
    if (x > 255) x = 255;
    return (uint8_t)x;
}

static void map_slot(slot_t *s, cc_state_t *out) {
    const gamepad_t *g = &s->pad;
    uint32_t b = g->buttons;

    // Left stick -> D-pad (always for pads that have no D-pad, e.g. cheap SNES clones
    // that report the D-pad as X/Y axes).
    if (LEFT_STICK_AS_DPAD || !g->has_dpad) {
        if (g->lx < -STICK_DPAD_THRESHOLD) b |= GP_LEFT;
        if (g->lx >  STICK_DPAD_THRESHOLD) b |= GP_RIGHT;
        if (g->ly < -STICK_DPAD_THRESHOLD) b |= GP_UP;
        if (g->ly >  STICK_DPAD_THRESHOLD) b |= GP_DOWN;
    }
    if (g->lt > TRIGGER_THRESHOLD) b |= GP_L2;
    if (g->rt > TRIGGER_THRESHOLD) b |= GP_R2;

    // SELECT + START held -> HOME
#if HOME_COMBO_MS > 0
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if ((b & (GP_SELECT | GP_START)) == (GP_SELECT | GP_START)) {
        if (!s->combo_start_ms) s->combo_start_ms = now ? now : 1;
        if (now - s->combo_start_ms >= HOME_COMBO_MS) s->combo_fired = true;
    } else {
        s->combo_start_ms = 0;
        if (!(b & (GP_SELECT | GP_START))) s->combo_fired = false;
    }
    if (s->combo_fired) {
        b &= ~(GP_SELECT | GP_START);
        b |= GP_HOME;
    }
#endif

    uint16_t cc = 0;
    if (b & GP_SOUTH)  cc |= CC_B;
    if (b & GP_EAST)   cc |= CC_A;
    if (b & GP_WEST)   cc |= CC_Y;
    if (b & GP_NORTH)  cc |= CC_X;
    if (b & GP_L1)     cc |= CC_L;
    if (b & GP_R1)     cc |= CC_R;
    if (b & GP_L2)     cc |= CC_ZL | (TRIGGERS_ALSO_PRESS_LR ? CC_L : 0);
    if (b & GP_R2)     cc |= CC_ZR | (TRIGGERS_ALSO_PRESS_LR ? CC_R : 0);
    if (b & GP_SELECT) cc |= CC_MINUS;
    if (b & GP_START)  cc |= CC_PLUS;
    if (b & GP_HOME)   cc |= CC_HOME;
    if (b & GP_UP)     cc |= CC_DU;
    if (b & GP_DOWN)   cc |= CC_DD;
    if (b & GP_LEFT)   cc |= CC_DL;
    if (b & GP_RIGHT)  cc |= CC_DR;
    // A real D-pad cannot press opposite directions at once; some games glitch if it does.
    if ((cc & (CC_DU | CC_DD)) == (CC_DU | CC_DD)) cc &= ~(CC_DU | CC_DD);
    if ((cc & (CC_DL | CC_DR)) == (CC_DL | CC_DR)) cc &= ~(CC_DL | CC_DR);

    out->buttons = cc;
    out->lx = axis_to_u8(g->lx, false);
    out->ly = axis_to_u8(g->ly, true);    // Wii: up = larger value
    out->rx = axis_to_u8(g->rx, false);
    out->ry = axis_to_u8(g->ry, true);
    out->lt = g->lt;
    out->rt = g->rt;
}

static uint16_t last_cc[NUM_PLAYERS];

bool slot_status(int p, bool *pressed) {
    if (p < 0 || p >= NUM_PLAYERS) return false;
    if (pressed) *pressed = slots[p].used && last_cc[p] != 0;
    return slots[p].used;
}

void slots_task(void) {
    static bool pins_ready;
    if (!pins_ready) {
        for (int i = 0; i < NUM_PLAYERS; i++) {
            gpio_init(detect_pins[i]);
            gpio_set_dir(detect_pins[i], GPIO_OUT);
            set_detect(i, false);
        }
        pins_ready = true;
    }

    for (int i = 0; i < NUM_PLAYERS; i++) {
        cc_state_t cc;
        if (slots[i].used) {
            map_slot(&slots[i], &cc);
        } else {
            cc = (cc_state_t){ 0, 128, 128, 128, 128, 0, 0 };
        }
        last_cc[i] = cc.buttons;
        classic_slave_publish(i, &cc);
    }
}
