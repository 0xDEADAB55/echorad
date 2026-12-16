# ECHORAD

Portable Geiger-counter dosimeter based on the **ClimateGuard RadSens** module
(I²C @ 0x66). Firmware for an **nRF52840 board**: AliExpress ProMicro clone,
"somewhat compatible with nice!nano v2" (nice!nano v2 footprint, S140 SoftDevice,
UF2 bootloader). Custom PCB designed in KiCad/EasyEDA.

[EasyEDA project](https://oshwlab.com/aslan150495/echorad)

**Firmware stack: [nRF Connect SDK](https://www.nordicsemi.com/Products/Development-tools/nRF-Connect-SDK)
(NCS) 3.4.3 = Zephyr 4.4.2**, board target `promicro_nrf52840/nrf52840/uf2`.
Migrated from PlatformIO/Arduino in December 2026 — the full architecture,
migration record and preserved quirks live in
[AGENTS.md](AGENTS.md).

## Hardware

| Function | Pin | Note |
|---|---|---|
| Geiger pulse input | P1.06 | falling-edge ISR |
| Buzzer | P0.02 | PWM2 channel 0 |
| Pulse indicator LED | P0.17 | blinks per pulse |
| Onboard red LED | P0.15 | unused |
| Button K1 → Up | P1.04 | |
| Button K2 → Down | P0.11 | |
| Button K3 → Select | P1.00 | |
| Button K4 → Switch | P0.24 | short = screen/back; long = display on/off |
| I²C (OLED 0x3C + RadSens 0x66) | SDA P1.15, SCL P1.13 | 100 kHz |

Pin numbers are physical nRF52840 pins and match the Arduino `PIN_xxx` constants
1:1 (the nicenano variant's pin map is an identity map). I²C is deliberately
**not** on the promicro board's default pins (P1.00/P0.11): those are the
Select/Down buttons — `app.overlay` remaps I2C0 to P1.15/P1.13, which preserves
the Arduino layout rather than changing it.

Pinout references: `docs/pinout.png`, nRF52840 PS v1.11 (`docs/`),
[nice!nano pinout](https://nicekeyboards.com/docs/nice-nano/pinout-schematic/).

## Build & flash

Prerequisite: nRF Connect SDK 3.4.3 installed (toolchain + `west`).

```
west build -b promicro_nrf52840/nrf52840/uf2 .
```

Output: `build/echorad/zephyr/zephyr.uf2` (~213 KB). Flash by copying the UF2
onto the board's UF2 drive (enter the bootloader with a double reset press), or
use `west flash -d build`. `commands.md` has the exact notes used on the dev
machine.

## Project layout

| Path | What |
|---|---|
| `src/main.cpp` | Zephyr app: platform layer (millis seam, button debounce/long-press, PWM buzzer, Geiger ISR, console) + controller/display wiring |
| `src/rad_sens.{h,cpp}` | RadSens I²C driver (regs 0x03/0x06 only) |
| `src/main_arduino.cpp` | original Arduino main — reference only |
| `lib/EchoController` | business logic (`Controller` class) |
| `lib/display_zephyr` | SSD1306 display port (rendering logic byte-identical to the Arduino original) |
| `lib/arduino_compat` | hand-made Arduino seams: minimal `Print` + Wire-compatible I²C adapter |
| `lib_external/` | vendored Adafruit_GFX + Adafruit_SSD1306 (patched for Zephyr, I2C-only) |
| `lib/Display`, `lib/display_mock` | Arduino-era display (reference) / console-dump mock (out of the build) |
| `lib/Font*` | GFX font headers |
| `include/echorad_platform.h` | platform seam (`millis()`) replacing `<Arduino.h>` |
| `app.overlay` | littlefs fstab + PWM2 routing + I2C0 pin remap |
| `prj.conf`, `CMakeLists.txt` | Zephyr config / build |
| `AGENTS.md` | architecture, migration record, quirks — the deep doc |
| `docs/PROTOCOL.md` | BLE beacon wire protocol — layout, byte order, examples, parser |
| `commands.md` | build/flash notes for the dev machine |

## PlatformIO: parked

The PlatformIO/Arduino tree is **parked reference-only** — nothing in the Zephyr
build touches it: `platformio.ini`, `build.ps1`/`build.sh` (portable PIO
wrappers), `boards/nicenano.json`, `vendor/variants/nicenano`, `.pio-home/`
(gitignored PIO package cache), `lib/Display`, `src/main_arduino.cpp`. It
documents the original firmware and how it was built; the NCS build above is
the primary one.

## Credits / links

- RadSens: https://github.com/climateguard/RadSens
- Fonts: https://github.com/immortalserg/AdafruitGFXRusFonts
- nice!nano v2 Arduino core: https://github.com/selimmeric/Adafruit_nRF52_Arduino_Nice-NanoV2
- Board-ecosystem research history: AGENTS.md
