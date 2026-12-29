// User-tweakable settings for the USB -> NES/SNES Classic adapter.
#ifndef CONFIG_H
#define CONFIG_H

// ---------------------------------------------------------------- players
// One Pico can drive two console ports (P1 on I2C0, P2 on I2C1).
// Plug two USB pads in through a hub; the first pad connected becomes P1.
#define NUM_PLAYERS             2

// Console-side pins (Wii extension plug). Both I2C buses are 3.3 V open-drain.
#define P1_I2C                  i2c0
#define P1_SDA_PIN              4
#define P1_SCL_PIN              5
#define P1_DETECT_PIN           6

#define P2_I2C                  i2c1
#define P2_SDA_PIN              2
#define P2_SCL_PIN              3
#define P2_DETECT_PIN           7

// 1 = drive DETECT high all the time (behaves like a controller that is always plugged in; safest).
// 0 = DETECT goes high only while a USB pad is assigned to that player.
#define DETECT_ALWAYS_HIGH      1

// Enable the RP2040's internal pull-ups on SDA/SCL. The console already has pull-ups,
// so these are only a backstop.
#define I2C_INTERNAL_PULLUPS    1

// ---------------------------------------------------------------- mapping
// Left stick also drives the D-pad (NES/SNES games ignore the analog sticks).
#define LEFT_STICK_AS_DPAD      1
#define STICK_DPAD_THRESHOLD    16000   // of 32767 (~50% deflection)

// Analog triggers count as pressed above this value (0-255).
#define TRIGGER_THRESHOLD       100

// SNES L/R are the Classic Controller's L/R. Set to 1 to also let the
// analog triggers (LT/RT, L2/R2, ZL/ZR) press L and R.
#define TRIGGERS_ALSO_PRESS_LR  1

// Hold SELECT + START for this long to press HOME (opens the console menu).
// Set to 0 to disable. Pads with a Guide/PS/Home button can press HOME directly.
#define HOME_COMBO_MS           1000

#endif
