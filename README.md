# USB2CLOVERCON: USB Keyboard, Mouse and Controller support for the NES / SNES Classic Edition

"Clover" was Nintendo's codename for the NES and SNES Classic, and "clovercon" is what the
console calls its controllers, so the projects name seemed fitting.


## What is it?

Firmware for a **Raspberry Pi Pico, Pico W, Pico 2 or Pico 2 W** that connects to the controller port of the
NES Classic or SNES Classic. A USB gamepad goes
into the Pico's micro-USB port through an OTG adapter. With a small powered USB hub, one Pico can
handle **two players**: one gamepad per console port.

> **Status:** tested and working on a genuine NES Classic Edition with a Pico 2 W and a SEGA Genesis Mini USB
> pad. The other boards should run the same code but haven't been tested yet. If something
> misbehaves, please start with the UART log (see "Debugging").
>
> **Download:** ready-made firmware for every board is on the [Releases](../../releases) page.

## Why the Pico and not the ESP32

I was originally going to use an Arduino or ESP32, but the Pico seemed like the best option. 
The adapter must do two jobs: act as a USB *host* and act as an I²C *slave* that answers the
console within microseconds.

* The RP2040 does both in hardware. TinyUSB drives the native microUSB port as a host, and the I²C
  block supports slave mode with clock stretching. The I²C interrupts run on core 1, so USB
  activity on core 0 can never make the console wait.
* The classic ESP32 has no USB host. The ESP32-S2/S3 do, but their I²C slave driver is
  buffer-based and known to be unreliable for fast register-style reads like this one.

## Supported controllers

| Controller | How it's handled |
|---|---|
| Xbox 360 wired (and clones, 8BitDo in X-input mode) | built-in XInput driver |
| Xbox One / Series wired (USB-C cable) | built-in XInput (GIP) driver |
| DualShock 4, DualSense / Edge | dedicated parsers |
| Switch Pro Controller wired (and pads that copy it, e.g. 8BitDo in Switch mode) | USB handshake + full reports |
| HORI / PowerA wired Switch pads, Logitech F310 (D mode), USB SNES clones, most "DirectInput" pads | generic HID report-descriptor parser |

Keyboards and mice work too (see below).

| Pad | → Classic Controller |
|---|---|
| bottom / right / left / top face | B / A / Y / X |
| LB, RB (L1/R1, L/R) | L, R |
| LT, RT (L2/R2, ZL/ZR) | ZL, ZR (and L/R too; set by `TRIGGERS_ALSO_PRESS_LR`) |
| Back/View/Share/− | SELECT |
| Start/Menu/Options/+ | START |
| Guide / PS / Home | HOME (opens the console menu) |
| D-pad **and** left stick | D-pad |
| hold SELECT + START for 1 s | HOME (for pads without a Home button) |

All of this is set in `src/config.h`.

## Keyboard and mouse

Keyboards and mice work too. A keyboard and a mouse on the same USB receiver count as one player.

| Keyboard (RetroArch layout) | → Classic Controller |
|---|---|
| arrow keys | D-pad |
| X / Z | A / B |
| A / S | Y / X |
| Q / W | L / R |
| Enter | START |
| Right Shift or Backspace | SELECT |
| Esc or Home | HOME (console menu) |

| Mouse | → Classic Controller |
|---|---|
| move | D-pad (each push holds the direction for 80 ms) |
| left / right click | A / B |
| middle click | START |
| back / forward side buttons | SELECT / HOME |

The key and button maps live in `src/hid_gamepad.c` (`keymap[]` and `parse_mouse()`).

## What you'll need to make your own

* Raspberry Pi Pico, Pico W, Pico 2 or Pico 2 W
* Micro-USB OTG adapter (or a micro-USB-to-USB-A OTG cable)
* An extension cable for a Wii/NES Classic controller, cut in half (one per player). The cut
  half with the **male plug** goes into the console.
* 5 V supply: any USB charger
* Optional: a powered USB hub, for two players or devices that pull more power, like a backlit keyboard.

## Wiring

### Console plug (Wii or NES/SNES Classic extension cable)

The plug carries 6 contacts: **3.3 V, GND, SDA, SCL, DETECT** and one unused. Colours vary
between cables, so **find each wire with a multimeter's continuity mode** against the plug.
The usual pinout is: 1 = 3.3 V, 2 = SCL, 3 = DETECT, 4 = NC, 5 = SDA, 6 = GND. Check it
against a diagram of your connector before you solder. Only 3 wires are needed, follow the diagram below.

| Plug wire | Player 1 → Pico | Player 2 → Pico |
|---|---|---|
| SDA | GP4 (pin 6) | GP2 (pin 4) |
| SCL | GP5 (pin 7) | GP3 (pin 5) |
| DETECT | leave unconnected | leave unconnected |
| GND | GND (pin 8) | GND (pin 3) |
| 3.3 V | **leave unconnected** (see Power) | leave unconnected |

All lines are 3.3 V, so they connect directly with no level shifting.

### Power

The console port supplies only 3.3 V at low current, and USB pads need 5 V (an Xbox pad can
draw several hundred mA). So:

1. Feed **5 V into the Pico's VBUS pin (pin 40)** and **GND (pin 38)**, for example from a
   USB-A cable cut from a charger.
2. VBUS on the Pico connects straight to the micro-USB socket, so this also powers the
   gamepad through the OTG adapter.
3. Leave the console's 3.3 V wire and DETECT wires unconnected. The Pico's grounds must still connect to the
   console's GND (from the table above).

Do **not** connect a computer to the Pico's USB port while 5 V is applied to VBUS.

### Optional: debug UART

GP0 (pin 1) = TX at 115200 baud. Connect it to a USB-serial adapter's RX (and GND) to see the log.

```
 Console port   ──SDA/SCL/DET/GND──► Pico GP4/GP5/GP6 ─┐
 (P2 optional)  ──SDA/SCL/DET/GND──► Pico GP2/GP3/GP7 ─┤  RP2040
 5 V supply  ──────────────────────► VBUS (pin 40)     │
 USB pad ──► [hub] ──► OTG adapter ──► micro-USB  ─────┘
```

## Flashing

Download the file for your board from the [Releases](../../releases) page:

| Board | File |
|---|---|
| Raspberry Pi Pico (RP2040) | `usb2clovercon-pico.uf2` |
| Raspberry Pi Pico W (RP2040) | `usb2clovercon-picow.uf2` |
| Raspberry Pi Pico 2 (RP2350) | `usb2clovercon-pico2.uf2` |
| Raspberry Pi Pico 2 W (RP2350) | `usb2clovercon-pico2w.uf2` |

Hold BOOTSEL while you plug the board into a computer, then copy the file onto the drive that
appears (RPI-RP2 or RP2350).

## Building

```sh
export PICO_SDK_PATH=/path/to/pico-sdk     # SDK 2.x, with lib/tinyusb (and lib/cyw43-driver for W boards)
scripts/build.sh pico2_w                   # one board: pico, pico_w, pico2 or pico2_w
scripts/build-all.sh 1.0.0                 # all four, into dist/, with SHA256SUMS
```

Host test for the HID parser: `gcc -Isrc tests/test_parser.c src/hid_parser.c && ./a.out`

## Releases (automatic)

`.github/workflows/build.yml` builds all four files on every push and pull request, and keeps
them as workflow artifacts. Pushing a version tag also publishes a GitHub Release:

```sh
git tag v1.0.0
git push origin v1.0.0
```

The release takes its notes from `release-notes/<tag>.md` (for example `release-notes/v1.0.0.md`),
attaches every `.uf2` plus `SHA256SUMS`, and stamps the version into the firmware. A tag with a
hyphen, such as `v1.1.0-beta1`, is marked as a pre-release.

## How it works

The NES/SNES Classic talks to its controllers over I²C at address **0x52**, using the Wii
extension protocol:

1. It writes `F0←55` and `FB←00` (unencrypted init).
2. It reads the 6-byte ID from `FA` and receives `01 00 A4 20 xx 01` (a Classic Controller).
3. It writes `FE←03` to choose data format 3; the SNES Classic does this.
4. About once per frame it reads 8 bytes from `00`: LX, RX, LY, RY, LT, RT and two
   active-low button bytes.

`classic_slave.c` keeps a 256-byte register map per player, implements data formats 1, 2 and
3, and rebuilds the report from the latest controller state at the start of each read. Core 0
publishes that state through a hardware spin lock.

## Files

| File | Purpose |
|---|---|
| `src/config.h` | pins, players, mapping options |
| `src/classic_slave.c` | Wii Classic Controller emulation (I²C slave) |
| `src/mapping.c` | player slots, stick→D-pad, Home combo, pad→Classic mapping |
| `src/hid_gamepad.c` | DS4/DS5, Switch Pro handshake, generic HID pads, button-map overrides |
| `src/hid_parser.c` | HID report-descriptor parser |
| `src/xinput_host.c` | TinyUSB class driver for Xbox 360 / One pads |
| `src/main.c` | startup; core 1 = I²C, core 0 = USB |

## Status LED

| LED | Meaning |
|---|---|
| off | no USB pad recognised, and the console isn't reading |
| slow blink (1 Hz) | the console is reading, but no USB pad is recognised: check the pad and OTG adapter |
| fast blink (5 Hz) | the pad is recognised, but the console isn't reading: check SDA/SCL/GND |
| solid | both working; it goes dark while you hold any button |

On a Pico W / Pico 2 W the LED is driven through the wireless chip; the W builds handle that.

## SEGA Genesis / Mega Drive Mini USB Gamepads

* **3-button pad:** B → B, C → A, A → SELECT, Start → START. Hold **A + Start** for one second to open the menu.
* **6-button pad:** B → B, C → A, A → Y, Y → X, X → L, Z → R, Mode → SELECT. Hold **Mode + Start** for one second to open the menu.

## Debugging and adding a pad

* The UART log prints each device's VID:PID when it connects, and its **raw button bits**
  every time they change. If a generic pad's buttons come out in the wrong places, press each
  button, note which bit lights up, and add a line for that VID:PID to `map_overrides[]` in
  `src/hid_gamepad.c`.
* If the console doesn't see the adapter at all, recheck SDA/SCL/GND continuity and DETECT.
  You can also set `DETECT_ALWAYS_HIGH` to 0 or 1 in `config.h` to test both behaviours.
* Bluetooth isn't supported; use pads over a cable.
* Pads that need special handshakes are not supported: Xbox wireless receivers, the PS3
  controller, and 8BitDo receivers in some modes. Switching such a pad to D-input or X-input
  mode usually fixes it.
