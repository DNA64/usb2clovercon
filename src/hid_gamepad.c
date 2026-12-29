// USB HID gamepads: Sony DualShock 4 / DualSense, Nintendo Switch Pro Controller
// (and pads that copy it, e.g. 8BitDo in Switch mode), plus any generic
// DirectInput-style gamepad found by parsing its HID report descriptor.

#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "tusb.h"
#include "gamepad.h"
#include "hid_parser.h"

typedef enum { K_NONE, K_GENERIC, K_DS4, K_DS5, K_SWITCH, K_KEYBOARD, K_MOUSE } kind_t;

// ------------------------------------------------------------ generic button maps
// Entry n = what HID button n+1 does (positional GP_* bit). 0 = unused.
typedef struct { uint16_t vid, pid; uint32_t map[16]; } btn_map_t;

// Typical DirectInput order (Logitech F310 "D" mode, HORI/PowerA Switch pads, most PC pads):
// 1=left face, 2=bottom, 3=right, 4=top, 5=L, 6=R, 7=L2, 8=R2, 9=select, 10=start, 11=L3, 12=R3, 13=home
static const uint32_t default_map[16] = {
    GP_WEST, GP_SOUTH, GP_EAST, GP_NORTH, GP_L1, GP_R1, GP_L2, GP_R2,
    GP_SELECT, GP_START, GP_L3, GP_R3, GP_HOME, GP_CAPTURE, 0, 0 };

static const btn_map_t map_overrides[] = {
    // DragonRise "USB Gamepad" (the common USB SNES clone): 1=X 2=A 3=B 4=Y
    { 0x0079, 0x0011, { GP_NORTH, GP_EAST, GP_SOUTH, GP_WEST, GP_L1, GP_R1, 0, 0,
                        GP_SELECT, GP_START, 0, 0, 0, 0, 0, 0 } },
    // Retrolink / iBuffalo SNES-style pad: 1=A 2=B 3=X 4=Y 5=L 6=R 7=select 8=start
    { 0x0583, 0x2060, { GP_EAST, GP_SOUTH, GP_NORTH, GP_WEST, GP_L1, GP_R1, GP_SELECT, GP_START,
                        0, 0, 0, 0, 0, 0, 0, 0 } },
    // SEGA Genesis / Mega Drive Mini 3-button pad (D-pad is the X/Y axes).
    // HID buttons: 2=B 3=A 6=C 10=Start. With no Select button, A acts as Select,
    // so on the NES Classic: B -> B, C -> A, A -> Select, and holding A + Start opens the menu.
    { 0x0CA3, 0x0025, { 0, GP_SOUTH, GP_SELECT, 0, 0, GP_EAST, 0, 0,
                        0, GP_START, 0, 0, 0, 0, 0, 0 } },
    // SEGA Genesis / Mega Drive Mini 6-button pad: 1=Y 2=B 3=A 4=X 5=Z 6=C 9=Mode 10=Start
    // B -> B, C -> A, A -> Y, Y -> X, X -> L, Z -> R, Mode -> Select
    { 0x0CA3, 0x0024, { GP_NORTH, GP_SOUTH, GP_WEST, GP_L1, GP_R1, GP_EAST, 0, 0,
                        GP_SELECT, GP_START, 0, 0, 0, 0, 0, 0 } },
    // Add your own pad here. Watch the UART log ("raw buttons") to work out its numbering.
};

// ------------------------------------------------------------ per-interface state
typedef struct {
    kind_t        kind;
    uint8_t       addr;
    uint32_t      km_buttons;    // keyboard / mouse: GP_* bits currently held
    uint32_t      m_until[4];    // mouse: D-pad direction held until (ms): up, down, left, right
    uint16_t      vid, pid;
    const uint32_t *map;
    hid_layout_t  layout;
    uint32_t      last_raw;
    // Switch Pro handshake
    uint8_t       sw_step;
    bool          sw_waiting;
    uint32_t      sw_sent_ms;
    uint8_t       sw_counter;
} hid_dev_t;

static hid_dev_t devs[CFG_TUH_HID];

static const char *kind_name(kind_t k) {
    switch (k) {
    case K_DS4: return "DualShock 4";
    case K_DS5: return "DualSense";
    case K_SWITCH: return "Switch Pro Controller";
    case K_GENERIC: return "HID gamepad";
    case K_KEYBOARD: case K_MOUSE: return "Keyboard/mouse";
    default: return "?";
    }
}

static kind_t detect_kind(uint16_t vid, uint16_t pid) {
    if (vid == 0x054C) {
        if (pid == 0x05C4 || pid == 0x09CC || pid == 0x0BA0) return K_DS4;
        if (pid == 0x0CE6 || pid == 0x0DF2) return K_DS5;
    }
    if (vid == 0x057E && pid == 0x2009) return K_SWITCH;
    return K_GENERIC;
}

// ------------------------------------------------------------ Sony
static void sony_hat(uint8_t hat, gamepad_t *g) {
    static const uint32_t dir8[8] = {
        GP_UP, GP_UP | GP_RIGHT, GP_RIGHT, GP_DOWN | GP_RIGHT,
        GP_DOWN, GP_DOWN | GP_LEFT, GP_LEFT, GP_UP | GP_LEFT };
    if (hat < 8) g->buttons |= dir8[hat];
}

static int16_t u8_axis(uint8_t v) { return (int16_t)(((int)v - 128) * 256); }

static bool parse_sony(kind_t k, const uint8_t *r, uint16_t len, gamepad_t *g) {
    if (len < 11 || r[0] != 0x01) return false;
    gamepad_neutral(g);
    g->lx = u8_axis(r[1]); g->ly = u8_axis(r[2]);
    g->rx = u8_axis(r[3]); g->ry = u8_axis(r[4]);

    uint8_t face, shoulder, sys;
    if (k == K_DS4) { face = r[5]; shoulder = r[6]; sys = r[7]; g->lt = r[8]; g->rt = r[9]; }
    else            { g->lt = r[5]; g->rt = r[6]; face = r[8]; shoulder = r[9]; sys = r[10]; }

    sony_hat(face & 0x0F, g);
    if (face & 0x10) g->buttons |= GP_WEST;    // square
    if (face & 0x20) g->buttons |= GP_SOUTH;   // cross
    if (face & 0x40) g->buttons |= GP_EAST;    // circle
    if (face & 0x80) g->buttons |= GP_NORTH;   // triangle
    if (shoulder & 0x01) g->buttons |= GP_L1;
    if (shoulder & 0x02) g->buttons |= GP_R1;
    if (shoulder & 0x04) g->buttons |= GP_L2;
    if (shoulder & 0x08) g->buttons |= GP_R2;
    if (shoulder & 0x10) g->buttons |= GP_SELECT;  // Share / Create
    if (shoulder & 0x20) g->buttons |= GP_START;   // Options
    if (shoulder & 0x40) g->buttons |= GP_L3;
    if (shoulder & 0x80) g->buttons |= GP_R3;
    if (sys & 0x01)      g->buttons |= GP_HOME;    // PS button
    if (sys & 0x02)      g->buttons |= GP_SELECT;  // touchpad click also works as Select
    return true;
}

// ------------------------------------------------------------ Switch Pro
// USB handshake (same as Linux hid-nintendo): 80 02, 80 03, 80 02, 80 04,
// then subcommand 03 (input mode 0x30, full reports) and 30 (player LED).
enum { SW_HS1, SW_BAUD, SW_HS2, SW_NOTIMEOUT, SW_MODE, SW_LED, SW_DONE };

static bool switch_send_step(uint8_t addr, uint8_t idx, hid_dev_t *d) {
    uint8_t buf[16];
    bool ok;
    switch (d->sw_step) {
    case SW_HS1: case SW_HS2: buf[0] = 0x02; ok = tuh_hid_send_report(addr, idx, 0x80, buf, 1); break;
    case SW_BAUD:             buf[0] = 0x03; ok = tuh_hid_send_report(addr, idx, 0x80, buf, 1); break;
    case SW_NOTIMEOUT:        buf[0] = 0x04; ok = tuh_hid_send_report(addr, idx, 0x80, buf, 1); break;
    case SW_MODE: case SW_LED: {
        static const uint8_t neutral_rumble[8] = { 0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40 };
        int player = slot_player(addr, idx);
        buf[0] = d->sw_counter++ & 0x0F;
        memcpy(&buf[1], neutral_rumble, 8);
        if (d->sw_step == SW_MODE) { buf[9] = 0x03; buf[10] = 0x30; }
        else                       { buf[9] = 0x30; buf[10] = (uint8_t)(1u << (player < 0 ? 0 : player)); }
        ok = tuh_hid_send_report(addr, idx, 0x01, buf, 11);
        break;
    }
    default: return true;
    }
    if (ok) { d->sw_waiting = true; d->sw_sent_ms = to_ms_since_boot(get_absolute_time()); }
    return ok;
}

static void switch_advance(uint8_t addr, uint8_t idx, hid_dev_t *d) {
    d->sw_step++;
    d->sw_waiting = false;
    if (d->sw_step == SW_NOTIMEOUT) {           // 80 04 has no reply: send it and move on
        if (switch_send_step(addr, idx, d)) { d->sw_step++; d->sw_waiting = false; }
        else return;                             // retried from hid_task()
    }
    if (d->sw_step < SW_DONE) switch_send_step(addr, idx, d);
    else printf("Switch Pro handshake complete\n");
}

static int16_t sw_axis(int v, bool invert) {
    int x = (v - 2048) * 24;                    // ~±1365 travel -> ±32767
    if (invert) x = -x;
    if (x > 32767) x = 32767;
    if (x < -32768) x = -32768;
    return (int16_t)x;
}

static bool parse_switch(const uint8_t *r, uint16_t len, gamepad_t *g) {
    if (len < 12 || (r[0] != 0x30 && r[0] != 0x21)) return false;
    gamepad_neutral(g);
    uint8_t right = r[3], shared = r[4], left = r[5];
    if (right & 0x01) g->buttons |= GP_WEST;    // Y
    if (right & 0x02) g->buttons |= GP_NORTH;   // X
    if (right & 0x04) g->buttons |= GP_SOUTH;   // B
    if (right & 0x08) g->buttons |= GP_EAST;    // A
    if (right & 0x40) g->buttons |= GP_R1;
    if (right & 0x80) g->buttons |= GP_R2;
    if (shared & 0x01) g->buttons |= GP_SELECT;
    if (shared & 0x02) g->buttons |= GP_START;
    if (shared & 0x04) g->buttons |= GP_R3;
    if (shared & 0x08) g->buttons |= GP_L3;
    if (shared & 0x10) g->buttons |= GP_HOME;
    if (shared & 0x20) g->buttons |= GP_CAPTURE;
    if (left & 0x01) g->buttons |= GP_DOWN;
    if (left & 0x02) g->buttons |= GP_UP;
    if (left & 0x04) g->buttons |= GP_RIGHT;
    if (left & 0x08) g->buttons |= GP_LEFT;
    if (left & 0x40) g->buttons |= GP_L1;
    if (left & 0x80) g->buttons |= GP_L2;
    g->lx = sw_axis(r[6] | ((r[7] & 0x0F) << 8), false);
    g->ly = sw_axis((r[7] >> 4) | (r[8] << 4), true);
    g->rx = sw_axis(r[9] | ((r[10] & 0x0F) << 8), false);
    g->ry = sw_axis((r[10] >> 4) | (r[11] << 4), true);
    return true;
}

// ------------------------------------------------------------ keyboard & mouse
// A keyboard and a mouse on the same USB device (e.g. one wireless receiver) share
// one player. Keys follow RetroArch's defaults.
#define KM_INSTANCE  0xE0

typedef struct { uint8_t key; uint32_t gp; } keymap_t;
static const keymap_t keymap[] = {
    { 0x52, GP_UP }, { 0x51, GP_DOWN }, { 0x50, GP_LEFT }, { 0x4F, GP_RIGHT },   // arrow keys
    { 0x1B, GP_EAST },    // X -> A
    { 0x1D, GP_SOUTH },   // Z -> B
    { 0x04, GP_WEST },    // A -> Y
    { 0x16, GP_NORTH },   // S -> X
    { 0x14, GP_L1 },      // Q -> L
    { 0x1A, GP_R1 },      // W -> R
    { 0x28, GP_START }, { 0x58, GP_START },     // Enter, keypad Enter -> Start
    { 0x2A, GP_SELECT },  // Backspace -> Select (Right Shift too, below)
    { 0x29, GP_HOME }, { 0x4A, GP_HOME },       // Esc, Home -> Home (console menu)
};

#define MOUSE_MIN_MOVE  2     // counts per report that count as a push on the D-pad
#define MOUSE_HOLD_MS   80    // how long a push holds the direction

static void km_publish(uint8_t addr) {
    gamepad_t g; gamepad_neutral(&g);
    uint32_t now = to_ms_since_boot(get_absolute_time());
    static const uint32_t dirs[4] = { GP_UP, GP_DOWN, GP_LEFT, GP_RIGHT };
    for (int i = 0; i < CFG_TUH_HID; i++) {
        hid_dev_t *d = &devs[i];
        if (d->addr != addr || (d->kind != K_KEYBOARD && d->kind != K_MOUSE)) continue;
        g.buttons |= d->km_buttons;
        if (d->kind == K_MOUSE)
            for (int k = 0; k < 4; k++) if ((int32_t)(d->m_until[k] - now) > 0) g.buttons |= dirs[k];
    }
    slot_update(addr, KM_INSTANCE, &g);
}

static void parse_keyboard(hid_dev_t *d, const uint8_t *r, uint16_t len) {
    if (len < 8) return;
    uint32_t b = 0;
    if (r[0] & 0x20) b |= GP_SELECT;            // Right Shift
    for (int i = 2; i < 8; i++)
        for (size_t k = 0; k < sizeof keymap / sizeof keymap[0]; k++)
            if (r[i] == keymap[k].key) b |= keymap[k].gp;
    d->km_buttons = b;
}

static void parse_mouse(hid_dev_t *d, const uint8_t *r, uint16_t len) {
    if (len < 3) return;
    uint32_t b = 0;
    if (r[0] & 0x01) b |= GP_EAST;     // left click   -> A
    if (r[0] & 0x02) b |= GP_SOUTH;    // right click  -> B
    if (r[0] & 0x04) b |= GP_START;    // middle click -> Start
    if (r[0] & 0x08) b |= GP_SELECT;   // back side button    -> Select
    if (r[0] & 0x10) b |= GP_HOME;     // forward side button -> Home
    d->km_buttons = b;
    int8_t dx = (int8_t)r[1], dy = (int8_t)r[2];
    uint32_t until = to_ms_since_boot(get_absolute_time()) + MOUSE_HOLD_MS;
    if (dy <= -MOUSE_MIN_MOVE) d->m_until[0] = until;
    if (dy >=  MOUSE_MIN_MOVE) d->m_until[1] = until;
    if (dx <= -MOUSE_MIN_MOVE) d->m_until[2] = until;
    if (dx >=  MOUSE_MIN_MOVE) d->m_until[3] = until;
}

static int km_count(uint8_t addr) {
    int n = 0;
    for (int i = 0; i < CFG_TUH_HID; i++)
        if (devs[i].addr == addr && (devs[i].kind == K_KEYBOARD || devs[i].kind == K_MOUSE)) n++;
    return n;
}

// ------------------------------------------------------------ TinyUSB callbacks
void tuh_hid_mount_cb(uint8_t addr, uint8_t idx, uint8_t const *desc, uint16_t desc_len) {
    hid_dev_t *d = &devs[idx];
    memset(d, 0, sizeof *d);
    d->addr = addr;
    tuh_vid_pid_get(addr, &d->vid, &d->pid);

    uint8_t proto = tuh_hid_interface_protocol(addr, idx);
    if (proto == HID_ITF_PROTOCOL_KEYBOARD || proto == HID_ITF_PROTOCOL_MOUSE) {
        // Boot protocol: fixed 8-byte keyboard / 3+ byte mouse reports
        if (km_count(addr) == 0 && slot_attach(addr, KM_INSTANCE, "Keyboard/mouse") < 0) return;
        d->kind = (proto == HID_ITF_PROTOCOL_KEYBOARD) ? K_KEYBOARD : K_MOUSE;
        printf("%s on %04x:%04x\n", d->kind == K_KEYBOARD ? "Keyboard" : "Mouse", d->vid, d->pid);
        tuh_hid_receive_report(addr, idx);
        return;
    }

    d->kind = detect_kind(d->vid, d->pid);
    if (d->kind == K_GENERIC) {
        if (!hid_parse_layout(desc, desc_len, &d->layout)) {
            printf("HID %04x:%04x if %u is not a gamepad, ignoring\n", d->vid, d->pid, idx);
            d->kind = K_NONE;
            return;
        }
        d->map = default_map;
        for (size_t i = 0; i < sizeof map_overrides / sizeof map_overrides[0]; i++)
            if (map_overrides[i].vid == d->vid && map_overrides[i].pid == d->pid) d->map = map_overrides[i].map;
        printf("Generic pad %04x:%04x: %u buttons, hat=%d\n", d->vid, d->pid,
               d->layout.num_buttons, d->layout.axis[HF_HAT].present);
    }

    if (slot_attach(addr, idx, kind_name(d->kind)) < 0) { d->kind = K_NONE; return; }

    if (d->kind == K_SWITCH) { d->sw_step = SW_HS1; switch_send_step(addr, idx, d); }
    tuh_hid_receive_report(addr, idx);
}

void tuh_hid_umount_cb(uint8_t addr, uint8_t idx) {
    kind_t k = devs[idx].kind;
    devs[idx].kind = K_NONE;
    if (k == K_KEYBOARD || k == K_MOUSE) {
        if (km_count(addr) == 0) slot_detach(addr, KM_INSTANCE);
        else km_publish(addr);
        return;
    }
    slot_detach(addr, idx);
}

void tuh_hid_report_received_cb(uint8_t addr, uint8_t idx, uint8_t const *r, uint16_t len) {
    hid_dev_t *d = &devs[idx];
    gamepad_t g;

    switch (d->kind) {
    case K_DS4: case K_DS5:
        if (parse_sony(d->kind, r, len, &g)) slot_update(addr, idx, &g);
        break;

    case K_SWITCH:
        if (len >= 2 && r[0] == 0x81 && d->sw_waiting &&
            ((d->sw_step == SW_HS1 && r[1] == 0x02) || (d->sw_step == SW_BAUD && r[1] == 0x03) ||
             (d->sw_step == SW_HS2 && r[1] == 0x02))) {
            switch_advance(addr, idx, d);
        } else if (r[0] == 0x21 && d->sw_waiting && (d->sw_step == SW_MODE || d->sw_step == SW_LED)) {
            switch_advance(addr, idx, d);
        }
        if (parse_switch(r, len, &g)) slot_update(addr, idx, &g);
        break;

    case K_GENERIC: {
        uint32_t raw;
        if (hid_decode(&d->layout, r, len, &raw, &g)) {
            for (int i = 0; i < 16; i++) if (raw & (1u << i)) g.buttons |= d->map[i];
            if (raw != d->last_raw) {
                printf("[%04x:%04x] raw buttons: 0x%08lx\n", d->vid, d->pid, (unsigned long)raw);
                d->last_raw = raw;
            }
            slot_update(addr, idx, &g);
        }
        break;
    }
    case K_KEYBOARD:
        parse_keyboard(d, r, len);
        km_publish(addr);
        break;

    case K_MOUSE:
        parse_mouse(d, r, len);
        km_publish(addr);
        break;

    default:
        break;
    }

    tuh_hid_receive_report(addr, idx);
}

// Retries for the Switch handshake (a send can fail while the OUT endpoint is busy,
// and some clones need a nudge if a reply is lost).
void hid_task(void) {
    uint32_t now = to_ms_since_boot(get_absolute_time());
    // Mice: let D-pad pushes expire even when the mouse stops sending reports
    for (uint8_t idx = 0; idx < CFG_TUH_HID; idx++)
        if (devs[idx].kind == K_MOUSE) km_publish(devs[idx].addr);

    for (uint8_t idx = 0; idx < CFG_TUH_HID; idx++) {
        hid_dev_t *d = &devs[idx];
        if (d->kind != K_SWITCH || d->sw_step >= SW_DONE) continue;
        for (uint8_t addr = 1; addr <= CFG_TUH_DEVICE_MAX + CFG_TUH_HUB; addr++) {
            if (!tuh_hid_mounted(addr, idx)) continue;
            if (d->sw_step == SW_NOTIMEOUT) { d->sw_step--; switch_advance(addr, idx, d); }
            else if (!d->sw_waiting || now - d->sw_sent_ms > 300) switch_send_step(addr, idx, d);
        }
    }
}
