// USB controller -> NES / SNES Classic Edition adapter for the Raspberry Pi Pico (RP2040).
//
// Core 0: TinyUSB host (native USB port, via OTG adapter) + controller mapping.
// Core 1: I2C slave interrupts that answer the console as a Wii Classic Controller.

#include <stdio.h>
#include "pico/stdlib.h"

#ifndef USB2CLOVERCON_VERSION
#define USB2CLOVERCON_VERSION "dev"     // set by CMake
#endif
#include "pico/multicore.h"
#include "tusb.h"
#include "config.h"
#include "gamepad.h"
#include "classic_slave.h"
#if USE_CYW43_LED
#include "pico/cyw43_arch.h"     // Pico W / Pico 2 W: the LED hangs off the wireless chip
#endif

void hid_task(void);

static void core1_main(void) {
    // The I2C IRQs are registered on the core that starts the slaves, so the console
    // is always served promptly, whatever the USB stack is doing on core 0.
    classic_slave_start(0, P1_I2C, P1_SDA_PIN, P1_SCL_PIN);
#if NUM_PLAYERS > 1
    classic_slave_start(1, P2_I2C, P2_SDA_PIN, P2_SCL_PIN);
#endif
    while (true) __wfi();
}

// ---------------------------------------------------------------- status LED
//   off             nothing connected and the console isn't reading
//   slow blink      console is reading, but no USB pad recognised
//   fast blink      USB pad recognised, but the console isn't reading
//   solid on        both working; goes dark while you hold any button
static void led_init(void) {
#if USE_CYW43_LED
    if (cyw43_arch_init()) printf("LED: wireless chip init failed\n");
#elif defined(PICO_DEFAULT_LED_PIN)
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
#endif
}

static void led_put(bool on) {
    static int last = -1;
    if (last == (int)on) return;          // the CYW43 LED costs a bus transaction, so only on change
    last = on;
#if USE_CYW43_LED
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, on);
#elif defined(PICO_DEFAULT_LED_PIN)
    gpio_put(PICO_DEFAULT_LED_PIN, on);
#endif
}

static void status_task(uint32_t now) {
    static uint32_t last_reads, last_read_ms;
    static bool console_seen_once;

    uint32_t reads = 0;
    for (int p = 0; p < NUM_PLAYERS; p++) reads += classic_slave_reads(p);
    if (reads != last_reads) {
        last_reads = reads;
        last_read_ms = now;
        if (!console_seen_once) { console_seen_once = true; printf("Console is reading the controller\n"); }
    }
    bool console = console_seen_once && (now - last_read_ms) < 300;

    bool pad = false, pressed = false;
    for (int p = 0; p < NUM_PLAYERS; p++) {
        bool pr = false;
        if (slot_status(p, &pr)) { pad = true; pressed |= pr; }
    }

    bool on;
    if (pad && console)  on = !pressed;
    else if (pad)        on = (now / 100) & 1;
    else if (console)    on = (now / 500) & 1;
    else                 on = false;
    led_put(on);
}

void tuh_mount_cb(uint8_t dev_addr) {
    uint16_t vid, pid;
    tuh_vid_pid_get(dev_addr, &vid, &pid);
    printf("USB device %04x:%04x mounted (addr %u)\n", vid, pid, dev_addr);
}

void tuh_umount_cb(uint8_t dev_addr) {
    printf("USB device addr %u removed\n", dev_addr);
}

int main(void) {
    stdio_init_all();
    printf("\nUSB2CLOVERCON " USB2CLOVERCON_VERSION ": USB -> NES/SNES Classic adapter\n");

    classic_slave_setup();
    slots_task();                     // sets up the DETECT pins and publishes neutral state
    multicore_launch_core1(core1_main);

    tuh_init(BOARD_TUH_RHPORT);

    led_init();

    uint32_t last = 0;
    while (true) {
        tuh_task();
        uint32_t now = to_ms_since_boot(get_absolute_time());
        if (now != last) {            // 1 kHz: remap and publish
            last = now;
            hid_task();
            slots_task();
            status_task(now);
        }
    }
}
