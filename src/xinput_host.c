// Minimal XInput host class driver for TinyUSB:
//   Xbox 360 wired pads (and clones):  interface class FF / subclass 5D / protocol 01
//   Xbox One / Series pads (GIP):      interface class FF / subclass 47 / protocol D0
// Registered with TinyUSB through usbh_app_driver_get_cb().

#include <stdio.h>
#include <string.h>
#include "tusb.h"
#include "host/usbh_pvt.h"
#include "gamepad.h"

#define XINPUT_INSTANCE  0xF0      // slot key; keeps us apart from HID interface indices

typedef enum { X_NONE, X_360, X_ONE } xtype_t;

typedef struct {
    uint8_t  dev_addr, itf_num;
    uint8_t  ep_in, ep_out;
    xtype_t  type;
    bool     mounted;
    uint8_t  gip_seq;
    bool     guide;           // Xbox One sends the Guide button in its own message
    gamepad_t last;
} xinput_itf_t;

static xinput_itf_t xitf[CFG_TUH_DEVICE_MAX];

CFG_TUH_MEM_SECTION static struct {
    CFG_TUH_MEM_ALIGN uint8_t in[CFG_TUH_DEVICE_MAX][64];
    CFG_TUH_MEM_ALIGN uint8_t out[CFG_TUH_DEVICE_MAX][64];
} xbuf;

static xinput_itf_t *find_itf(uint8_t dev_addr) {
    for (int i = 0; i < CFG_TUH_DEVICE_MAX; i++)
        if (xitf[i].type != X_NONE && xitf[i].dev_addr == dev_addr) return &xitf[i];
    return NULL;
}

static int itf_index(xinput_itf_t *x) { return (int)(x - xitf); }

static bool queue_in(xinput_itf_t *x) {
    int i = itf_index(x);
    TU_VERIFY(usbh_edpt_claim(x->dev_addr, x->ep_in));
    if (!usbh_edpt_xfer(x->dev_addr, x->ep_in, xbuf.in[i], 64)) {
        usbh_edpt_release(x->dev_addr, x->ep_in);
        return false;
    }
    return true;
}

static bool send_out(xinput_itf_t *x, const uint8_t *data, uint16_t len) {
    int i = itf_index(x);
    if (!x->ep_out || len > 64) return false;
    TU_VERIFY(usbh_edpt_claim(x->dev_addr, x->ep_out));
    memcpy(xbuf.out[i], data, len);
    if (!usbh_edpt_xfer(x->dev_addr, x->ep_out, xbuf.out[i], len)) {
        usbh_edpt_release(x->dev_addr, x->ep_out);
        return false;
    }
    return true;
}

// ------------------------------------------------------------ report parsing
static int16_t inv16(int16_t v) { return v == -32768 ? 32767 : (int16_t)-v; }

static void parse_360(xinput_itf_t *x, const uint8_t *r, uint32_t len) {
    if (len < 14 || r[0] != 0x00 || r[1] < 0x14) return;   // only the input report
    uint16_t b = (uint16_t)(r[2] | (r[3] << 8));
    gamepad_t g; gamepad_neutral(&g);
    if (b & 0x0001) g.buttons |= GP_UP;
    if (b & 0x0002) g.buttons |= GP_DOWN;
    if (b & 0x0004) g.buttons |= GP_LEFT;
    if (b & 0x0008) g.buttons |= GP_RIGHT;
    if (b & 0x0010) g.buttons |= GP_START;
    if (b & 0x0020) g.buttons |= GP_SELECT;   // Back
    if (b & 0x0040) g.buttons |= GP_L3;
    if (b & 0x0080) g.buttons |= GP_R3;
    if (b & 0x0100) g.buttons |= GP_L1;
    if (b & 0x0200) g.buttons |= GP_R1;
    if (b & 0x0400) g.buttons |= GP_HOME;     // Guide
    if (b & 0x1000) g.buttons |= GP_SOUTH;    // A
    if (b & 0x2000) g.buttons |= GP_EAST;     // B
    if (b & 0x4000) g.buttons |= GP_WEST;     // X
    if (b & 0x8000) g.buttons |= GP_NORTH;    // Y
    g.lt = r[4]; g.rt = r[5];
    g.lx = (int16_t)(r[6] | (r[7] << 8));
    g.ly = inv16((int16_t)(r[8] | (r[9] << 8)));      // XInput: +Y = up
    g.rx = (int16_t)(r[10] | (r[11] << 8));
    g.ry = inv16((int16_t)(r[12] | (r[13] << 8)));
    x->last = g;
    slot_update(x->dev_addr, XINPUT_INSTANCE, &g);
}

static void parse_one(xinput_itf_t *x, const uint8_t *r, uint32_t len) {
    if (len < 4) return;
    if (r[0] == 0x07 && len >= 5) {               // Guide button message
        x->guide = r[4] & 0x01;
        gamepad_t g = x->last;
        g.buttons = x->guide ? (g.buttons | GP_HOME) : (g.buttons & ~GP_HOME);
        x->last = g;
        slot_update(x->dev_addr, XINPUT_INSTANCE, &g);
        return;
    }
    if (r[0] != 0x20 || len < 18) return;
    uint8_t b0 = r[4], b1 = r[5];
    gamepad_t g; gamepad_neutral(&g);
    if (b0 & 0x04) g.buttons |= GP_START;    // Menu
    if (b0 & 0x08) g.buttons |= GP_SELECT;   // View
    if (b0 & 0x10) g.buttons |= GP_SOUTH;    // A
    if (b0 & 0x20) g.buttons |= GP_EAST;     // B
    if (b0 & 0x40) g.buttons |= GP_WEST;     // X
    if (b0 & 0x80) g.buttons |= GP_NORTH;    // Y
    if (b1 & 0x01) g.buttons |= GP_UP;
    if (b1 & 0x02) g.buttons |= GP_DOWN;
    if (b1 & 0x04) g.buttons |= GP_LEFT;
    if (b1 & 0x08) g.buttons |= GP_RIGHT;
    if (b1 & 0x10) g.buttons |= GP_L1;
    if (b1 & 0x20) g.buttons |= GP_R1;
    if (b1 & 0x40) g.buttons |= GP_L3;
    if (b1 & 0x80) g.buttons |= GP_R3;
    if (x->guide)  g.buttons |= GP_HOME;
    uint16_t lt = (uint16_t)(r[6] | (r[7] << 8)), rt = (uint16_t)(r[8] | (r[9] << 8));  // 0..1023
    g.lt = (uint8_t)(lt >> 2); g.rt = (uint8_t)(rt >> 2);
    g.lx = (int16_t)(r[10] | (r[11] << 8));
    g.ly = inv16((int16_t)(r[12] | (r[13] << 8)));
    g.rx = (int16_t)(r[14] | (r[15] << 8));
    g.ry = inv16((int16_t)(r[16] | (r[17] << 8)));
    x->last = g;
    slot_update(x->dev_addr, XINPUT_INSTANCE, &g);
}

// ------------------------------------------------------------ class driver
static bool xinput_init(void) { memset(xitf, 0, sizeof xitf); return true; }
static bool xinput_deinit(void) { return true; }

static bool xinput_open(uint8_t rhport, uint8_t dev_addr, tusb_desc_interface_t const *itf, uint16_t max_len) {
    (void)rhport;
    if (itf->bInterfaceClass != 0xFF) return false;

    xtype_t type = X_NONE;
    if (itf->bInterfaceSubClass == 0x5D && itf->bInterfaceProtocol == 0x01) type = X_360;
    else if (itf->bInterfaceSubClass == 0x47 && itf->bInterfaceProtocol == 0xD0 &&
             itf->bInterfaceNumber == 0 && itf->bNumEndpoints == 2) type = X_ONE;
    if (type == X_NONE || find_itf(dev_addr)) return false;

    xinput_itf_t *x = NULL;
    for (int i = 0; i < CFG_TUH_DEVICE_MAX; i++) if (xitf[i].type == X_NONE) { x = &xitf[i]; break; }
    if (!x) return false;

    memset(x, 0, sizeof *x);
    x->dev_addr = dev_addr;
    x->itf_num  = itf->bInterfaceNumber;
    gamepad_neutral(&x->last);

    // Walk this interface's descriptors (360 pads put a vendor descriptor before the endpoints)
    uint8_t const *p = (uint8_t const *)itf, *end = p + max_len;
    p = tu_desc_next(p);
    int eps = 0;
    while (p < end && tu_desc_type(p) != TUSB_DESC_INTERFACE && eps < itf->bNumEndpoints) {
        if (tu_desc_type(p) == TUSB_DESC_ENDPOINT) {
            tusb_desc_endpoint_t const *ep = (tusb_desc_endpoint_t const *)p;
            if (ep->bmAttributes.xfer == TUSB_XFER_INTERRUPT) {
                if (!tuh_edpt_open(dev_addr, ep)) return false;
                if (tu_edpt_dir(ep->bEndpointAddress) == TUSB_DIR_IN) x->ep_in = ep->bEndpointAddress;
                else x->ep_out = ep->bEndpointAddress;
            }
            eps++;
        }
        p = tu_desc_next(p);
    }
    if (!x->ep_in) return false;
    x->type = type;
    return true;
}

static bool xinput_set_config(uint8_t dev_addr, uint8_t itf_num) {
    xinput_itf_t *x = find_itf(dev_addr);
    if (!x) return false;
    x->mounted = true;
    usbh_driver_set_config_complete(dev_addr, itf_num);

    int player = slot_attach(dev_addr, XINPUT_INSTANCE, x->type == X_360 ? "Xbox 360 pad" : "Xbox One pad");

    if (x->type == X_ONE) {
        // GIP "power on" packet; the pad starts streaming input after this
        uint8_t start[5] = { 0x05, 0x20, x->gip_seq++, 0x01, 0x00 };
        send_out(x, start, sizeof start);
    } else if (player >= 0) {
        // Light the ring LED for the player number (0x06 = quadrant 1 on)
        uint8_t led[3] = { 0x01, 0x03, (uint8_t)(0x06 + player) };
        send_out(x, led, sizeof led);
    }
    queue_in(x);
    return true;
}

static bool xinput_xfer_cb(uint8_t dev_addr, uint8_t ep_addr, xfer_result_t result, uint32_t xferred) {
    xinput_itf_t *x = find_itf(dev_addr);
    if (!x) return false;
    if (ep_addr == x->ep_in) {
        if (result == XFER_RESULT_SUCCESS) {
            const uint8_t *r = xbuf.in[itf_index(x)];
            if (x->type == X_360) parse_360(x, r, xferred);
            else                  parse_one(x, r, xferred);
        }
        queue_in(x);
    }
    return true;
}

static void xinput_close(uint8_t dev_addr) {
    xinput_itf_t *x = find_itf(dev_addr);
    if (!x) return;
    slot_detach(dev_addr, XINPUT_INSTANCE);
    memset(x, 0, sizeof *x);
}

static const usbh_class_driver_t xinput_driver = {
    .name       = "XINPUT",
    .init       = xinput_init,
    .deinit     = xinput_deinit,
    .open       = xinput_open,
    .set_config = xinput_set_config,
    .xfer_cb    = xinput_xfer_cb,
    .close      = xinput_close,
};

usbh_class_driver_t const *usbh_app_driver_get_cb(uint8_t *driver_count) {
    *driver_count = 1;
    return &xinput_driver;
}
