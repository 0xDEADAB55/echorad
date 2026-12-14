# ECHORAD — Project Summary (memory for future sessions)

_Last updated: 2026-12-14_

## What it is

Portable Geiger-counter dosimeter based on the **ClimateGuard RadSens** module
(I²C @ 0x66), firmware for an **nRF52840 board**: AliExpress ProMicro-nRF52840
clone, "somewhat compatible with nice!nano v2" (nice!nano v2 = ProMicro
footprint, S140 SoftDevice, UF2 bootloader). Custom PCB designed in KiCad/EasyEDA.

## Hardware / pin map (from src/main.cpp)

| Function | Constant | Note |
|---|---|---|
| Geiger pulse input | `PIN_106` (P1.06) | falling-edge ISR; stale comment in code says "P1.00" |
| Buzzer | `PIN_002` (P0.02) | `tone()` |
| Pulse indicator LED | `PIN_017` (P0.17) | 50 ms blink per pulse |
| Onboard red LED | `PIN_015` (P0.15) | nice!nano clone "LED" |
| Button K1 sound | `PIN_104` | FALLING ISR, cycles sound mode |
| Button K2 light | `PIN_011` | CHANGE ISR + debounce(50 ms)/long-press(700 ms) in loop |
| Button K3 units | `PIN_100` | FALLING ISR, µSv/h ↔ mR/h |
| Button K4 mode | `PIN_024` | FALLING ISR, static ↔ dynamic |
| I²C OLED | `Wire.setPins(PIN_115, PIN_113)` | SDA=P1.15, SCL=P1.13, 100 kHz |

Low power: every loop ends in `__SEV(); __WFE(); __WFE();` (sleep until interrupt).

## Code architecture

- `src/main.cpp` — wiring, ISRs, button debounce/long-press, WFE sleep loop.
- `lib/EchoController` — business logic (`Controller` class):
  - polls RadSens every 2 s: `getRadIntensyDynamic()` (<123 s) / `getRadIntensyStatic()` (500 s),
    ×0.00877 → µSv/h (constant `R_TO_SV_RATIO`; renamed 2026-12-14 from the misleadingly
    named `SV_TO_R_RATIO` — value verified correct: RadSens outputs µR/h, 1 R ≈ 8.77 mSv
    gamma; Display divides by it back to µR/h for the мкР/ч view).
  - battery: SAADC on VDDHDIV5 (nRF52 errata-212 workaround), sample every 10 s,
    100-sample rolling average, charging via `USBREGSTATUS` VBUSDETECT,
    voltage→% interpolation table (4.15 V=100 % … 3.50 V=5 %).
  - UI state: SoundMode {NoSound, Beep, Click}, µSv/h vs mR/h, static/dynamic,
    display on/off; any button wakes a turned-off display; per-button 200 ms debounce.
- `lib/Display` (`EchoDisplay::Display`) — SSD1306 128×64 @ 0x3C. Splash 3 s at boot.
  Battery glyph + voltage, uptime (д/ч/м/с), "дин/срд" (dynamic/average) lines,
  status word by threshold: <0.3 НОРМ.ФОН, <1.0 НОРМ+ФОН, <3.0 ПОВЫШЕН,
  <10.0 ВЫСОКИЙ, <100.0 ОПАСНОСТЬ, else АВАРИЯ (µSv/h). Right icon column.
- `lib/FontTimesNR|FontFreeMono|FontBat6|FontBahamas` — GFX font headers
  (Times New Roman Cyrillic 6 pt main font, FreeMono digits, Bat6 battery glyph).

## Build setup (portable, since 2026-12-14)

- `platformio.ini`: env `nice_nano_v2`, `platform = nordicnrf52@10.11.0` (pinned),
  `board = nicenano`, `framework = arduino`, `debug_tool = cmsis-dap`,
  `board_build.variants_dir = vendor/variants`.
- **Portable by design** (user requirement: nothing installed "directly in pio"):
  - `boards/nicenano.json` — vendored board manifest; PlatformIO picks up the
    project `boards/` dir natively (highest-priority board search path).
    The registry platform-nordicnrf52 does NOT ship a nicenano board.
  - `vendor/variants/nicenano/variant.{h,cpp}` — vendored variant (from the
    ICantMakeThings overlay), compiled via `board_build.variants_dir`
    (builder feature from builder-framework-arduino-nrf5 PR #12, merged upstream).
  - `build.ps1` / `build.sh` — wrappers setting `PLATFORMIO_CORE_DIR=<project>\.pio-home`
    so platform/toolchain/framework install into the project, not `~/.platformio`.
    `.pio-home/` is gitignored. Only global prerequisite: PlatformIO Core itself.
  - Windows execution policy blocks `.\build.ps1` by default →
    `powershell -ExecutionPolicy Bypass -File .\build.ps1`.
- `lib_deps`: `adafruit/Adafruit SSD1306@^2.5.14`;
  `https://github.com/selimmeric/Adafruit_nRF52_Arduino_Nice-NanoV2` (git core fork —
  as a lib_dep it contributes the **Adafruit LittleFS** library whose headers
  `main.cpp` includes: `<Adafruit_LittleFS.h>`, `<InternalFileSystem.h>` — keep it);
  `https://github.com/climateguard/RadSens`.
- Verified 2026-12-14: fresh full build via wrapper → SUCCESS (~64 s incl. downloads),
  RAM 3.9 % (9724 B), Flash 10.5 % (85408 B). Old global-home flow also works without
  the ICantMakeThings patch anymore (board+variant come from the project).
- **User instruction: do NOT git commit anything** (changes stay in working tree).

## Board-ecosystem research (2026-12-14)

- No native PlatformIO support for nicenano/ProMicro-nRF52840 clones:
  open requests platformio/platform-nordicnrf52 #195, #205, #210; PR #211 (ICantMakeThings)
  unmerged, blocked on adafruit/Adafruit_nRF52_Arduino#857 (open) and
  zephyrproject-rtos/zephyr#99108 (closed unmerged).
- Zephyr mainline has `promicro_nrf52840` (board "type", not actively maintained);
  ZMK supports nice!nano v2 natively (different build system).
- Arduino IDE: pdcook/nRFMicro-Arduino-Core BSP (Boards Manager URL; SuperMini/nice!Nano v2/nRFMicro).
- PlatformIO community: LeeorNahum/platform-n-able-pro-micro-nrf52840 (NimBLE-focused,
  sandeepmistry core lineage — would require code porting).
- If upstream ever merges nicenano board+variant, `boards/` and `vendor/` can be deleted.

## Other notes / known quirks

- Button ISRs call `controller.on*ButtonPressed()` which mutates non-volatile state and
  calls `millis()` — ISR-safety smell, works in practice with WFE sleep.
- `impulseReceived` declared `volatile uint32_t` but assigned `false`; `Controller::init()`
  is a no-op; RadSens `init()` never called explicitly (constructor handles I²C).
- Unused code (audited 2026-12-14): `RED_LED` (main.cpp), `loops`/`frame` counters
  (write-only), `BatteryChargingCallback` typedef, `Display::clear/print/printNumber`
  (never called), `Display::isUsbConnected` (declared, never defined or called),
  `image_bluetooth_connected_bits` / `image_bluetooth_not_connected_bits` (never drawn).
- Upload: board json uses nrfutil protocol + 1200 bps touch; ICantMakeThings notes
  "press upload twice"; their custom UF2 bootloader: ICantMakeThingsBootloader.UF2.
- `docs/`: nRF52840 PS v1.11 PDF, pinout.png. `kikad/`: KiCad schematic/PCB with custom
  Nice_Nano_V2 footprints. EasyEDA: https://oshwlab.com/aslan150495/echorad
- Git history arc: display/i2c bring-up → Cyrillic fonts → v1 release → debounce →
  click sound → battery averaging/uptime → charging indication → display-off long press →
  battery interpolation → EasyEDA.
