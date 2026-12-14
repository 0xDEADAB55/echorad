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
| Button K1 "sound" → **Up** | `PIN_104` | CHANGE ISR (flag only); menu up; on screens: cycle sound mode |
| Button K2 "light" → **Down** | `PIN_011` | CHANGE ISR (flag only); menu down; on screens: toggle light |
| Button K3 "units" → **Select** | `PIN_100` | CHANGE ISR (flag only); menu/select, cycles values |
| Button K4 "mode" → **Switch** | `PIN_024` | short = screen switch (back inside menu); long (700 ms) = display on/off |
| I²C OLED | `Wire.setPins(PIN_115, PIN_113)` | SDA=P1.15, SCL=P1.13, 100 kHz |

Low power: every loop ends in `__SEV(); __WFE(); __WFE();` (sleep until interrupt).

## Code architecture

- `src/main.cpp` — wiring, flag-only button ISRs (all four, CHANGE edge), generic
  `updateButton()` debounce (50 ms) + short/long classification (700 ms) in the loop,
  WFE sleep loop. Dispatches `controller.onButton(ButtonId, isLongPress)`.
- `lib/EchoController` — business logic (`Controller` class):
  - polls RadSens every 2 s: `getRadIntensyDynamic()` (<123 s) / `getRadIntensyStatic()` (500 s),
    ×0.00877 → µSv/h (constant `R_TO_SV_RATIO`; renamed 2026-12-14 from the misleadingly
    named `SV_TO_R_RATIO` — value verified correct: RadSens outputs µR/h, 1 R ≈ 8.77 mSv
    gamma; Display divides by it back to µR/h for the мкР/ч view).
  - battery: SAADC on VDDHDIV5 (nRF52 errata-212 workaround), sample every 10 s,
    100-sample rolling average, charging via `USBREGSTATUS` VBUSDETECT,
    voltage→% interpolation table (4.15 V=100 % … 3.50 V=5 %).
  - UI state (redesign 2026-12-14): `onButton(ButtonId, isLongPress)` is a state machine
    over `UiState {ScreenView, Menu, Submenu}` × `Screen {Main, Accumulated}`, plus a
    modal alarm state (`AlarmState {Idle, Ringing, Snoozing}` × `AlarmKind {Level,
    Accumulated}`) that overrides every screen. Settings: SoundMode, µSv/h vs mR/h,
    static/dynamic observe, display on/off (long-press Switch; any button wakes),
    wake / level-alarm / accumulated-alarm thresholds, snooze modes, auto display-off
    timer. Menus are data-driven (`TOP_MENU` / `INDICATION_MENU`, .cpp anonymous
    namespace). `accumulateDose()` integrates the observed rate over real elapsed
    time; `resetAccumulatedDose()` zeroes dose + timestamp and re-arms alarms/wake.
    Only `setBeaconMode()` is still mocked (radio TODO).
  - Alarm/wake engine (2026-12-14): wake — accumulated ≥ "Пробужд" threshold → display
    on + three 1 s beeps (latched; re-arms on reset/threshold change). Level alarm —
    observed rate ≥ "Трев. ур." → ТРЕВОГА screen ("текущий уровень" + value +
    "< отложить: … >") + 1 s beep / 1 s silence, auto-stop after 60 s, then snooze
    (default 5 м; Up/Down/Select cycle off/5м/1ч/6ч/12ч; "off" suppresses until the
    threshold changes). Accumulated alarm — dose ≥ "Сигнал" → same ring; on stop the
    threshold advances to the next preset ("далее", default; wraps) or off. Auto
    display-off ("Автооткл": 1м/5м/30м/1ч/никогда, default 1м) after button
    inactivity, paused while ringing. main.cpp skips WFE while `isTimingCritical()`
    so beep timing stays accurate.
    Alarms and wake are deferred while the user is actively in a menu (display
    on) — they fire after the menu exit, which saves the settings first. While
    ringing the alarm is modal: Up/Down cycle the snooze/off selection, Select
    applies it right away (off → stop; snooze → stop + schedule resume;
    "далее" → raise the threshold + stop), Switch resets the selections to the
    defaults and applies; the 60 s ring timeout applies the selection if nothing
    is pressed. While snoozing the device shows the normal screens and behaves
    normally — the state machine keeps running, and the alarm screen returns if
    the condition still holds when the snooze expires.
  - Settings persistence (2026-12-14): menu-tunable values (units, sound, light,
    observe, beacon, wake/level/alarm presets, auto-off) are written to LittleFS
    ("/echorad.cfg", magic+version guarded) **only on menu exit** ("Возврат" or
    Switch-back) and loaded at boot. Switch (short) = "back" inside the menu
    (submenu → top menu → exit + save). Accumulated dose lives in a separate
    file ("/echorad.dose": dose + seconds since reset, magic+version guarded),
    written only when the unsaved dose grows by ≥ 10 µSv (never at boot) and
    force-saved on "Сброс дозы"; loaded at boot (alarms/wake re-evaluate
    against the restored dose).
- `lib/Display` (`EchoDisplay::Display`) — SSD1306 128×64 @ 0x3C. Splash 3 s at boot.
  Battery glyph + voltage, uptime (д/ч/м/с), "дин/срд" (dynamic/average) lines,
  status word by threshold: <0.3 НОРМ.ФОН, <1.0 НОРМ+ФОН, <3.0 ПОВЫШЕН,
  <10.0 ВЫСОКИЙ, <100.0 ОПАСНОСТЬ, else АВАРИЯ (µSv/h). Right icon column.
  `repaint()` dispatches on UiState: main screen / accumulated-dose screen (mock:
  "НАКОПЛЕНО" + dose + "с сброса") / top menu (no title; 10 px pitch = 2 px gap,
  8 px top margin, cursor-follow scroll showing 6 of 10 rows (6th partially
  visible on purpose — scroll hint) / Indication
  submenu (16 px rows with sound/light icons). Icon column: sound, light, units,
  observe-mode icon (image_mode_stat/dyn — its pre-redesign slot).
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

- ~~Button ISR-safety smell~~ fixed in the 2026-12-14 redesign: all four ISRs only set
  a volatile flag; debouncing and dispatch happen in the loop.
- `impulseReceived` declared `volatile uint32_t` but assigned `false`; RadSens `init()`
  never called explicitly (constructor handles I²C). `Controller::init()` only stamps
  the accumulated-dose reset timestamp.
- Redesign leftovers (2026-12-14): wake and alarm dose values print their unit
  explicitly ("Пробужд: 100 мкЗв" / "Сигнал: 1 мЗв" — digit-font value + main-font
  unit, same technique as the radiation lines). Alarm presets: [нет, 0.44, 1, 10,
  100, 1000] µSv — 0.44 ≈ 50 µR/h = slightly above background = lowest alarm
  level; ≥1000 prints as мЗв. Level-alarm presets: [нет, 0.5, 1, 3, 10, 100] µSv/h.
  Wake presets: [нет, 0.3, 1, 3, 10, 100] µSv. The 4th icon-column slot shows the
  observe-mode icon again (image_mode_stat/dyn, as before the redesign). Only the
  Bluetooth beacon remains mocked.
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
