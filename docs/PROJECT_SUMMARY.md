# ECHORAD — Project Summary (memory for future sessions)

_Last updated: 2026-12-16 (Zephyr/NCS migration complete — see below)_

## What it is

Portable Geiger-counter dosimeter based on the **ClimateGuard RadSens** module
(I²C @ 0x66), firmware for an **nRF52840 board**: AliExpress ProMicro-nRF52840
clone, "somewhat compatible with nice!nano v2" (nice!nano v2 = ProMicro
footprint, S140 SoftDevice, UF2 bootloader). Custom PCB designed in KiCad/EasyEDA.

## Zephyr/NCS migration (2026-12-15/16 — steps 1–6 complete)

The firmware was ported from PlatformIO/Arduino to **nRF Connect SDK 3.4.3
(= Zephyr 4.4.2)**, board target `promicro_nrf52840/nrf52840/uf2` (the Zephyr
in-tree board for this ProMicro clone — see "Board-ecosystem research" below
for why this path was chosen). Branch `migrate-to-zephyr`; the Arduino-era tip
is commit `cd7cfd9` (the reference diff point).

Migration rules (user): port current logic only — no new logic, no fixes; keep
C++; pins must not move; dead code deleted; buzzer on hardware PWM; work one
step at a time, commit only after the user verifies on hardware.

Steps and commits:

1–2. `0e414eb` — Zephyr scaffold + platform layer (`src/main.cpp`: millis seam,
   flag-only button ISRs + debounce/long-press, PWM2 buzzer, Geiger ISR,
   console) + RadSens driver (`src/rad_sens.{h,cpp}`, regs 0x03/0x06 only).
3. `9696b81` — EchoController wired into the app; console-dump mock display
   (`lib/display_mock`, out of the build since step 6).
4. `020b375` — persistence: littlefs on the Storage partition (`/lfs`, fstab in
   `app.overlay`); blobs `/lfs/echorad.cfg` + `/lfs/echorad.dose` (same
   magic/version format as the Arduino LittleFS files).
5. `b475757` — battery: `readBatteryVoltage()` + USBREGSTATUS charging detect
   restored byte-for-byte; SDK register headers taken from the nrfx module
   (`modules/hal/nordic/nrfx/bsp/stable/mdk`, added to the include path in
   CMakeLists — the nrfx wrapper computes MDK_DIR but never adds it); `<nrf.h>`
   + `<nrf52_erratas.h>` included explicitly. Hardware verification was
   deferred by the user (now checkable on the OLED main screen).
6. `0a280e1` — real SSD1306 display: Adafruit_GFX + Adafruit_SSD1306 vendored
   into `lib_external/` (copied from the PIO libdeps cache; the build no longer
   touches PlatformIO), patched I2C-only; hand-made `lib/arduino_compat`
   (minimal Print, Wire-compatible I2C adapter); `lib/display_zephyr` port with
   only the transport seam changed (rendering logic byte-identical);
   `CONFIG_HEAP_MEM_POOL_SIZE=4096` (the driver mallocs its 1 KiB framebuffer;
   the heap was off by default) + `CONFIG_PICOLIBC_IO_FLOAT=y` (printFloat uses
   snprintf %f). WIRE_MAX restored to the Arduino value (63). Verified on
   hardware by the user.

Deferred (later phases): power optimization (the loop currently ends in
`k_msleep(1)`; the Arduino original used `__SEV()/__WFE()`), BLE beacon (still
mocked; the menu item was commented out in `cd7cfd9`).

The PlatformIO tree is parked — see "Build setup — PlatformIO (parked)" below.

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

> Arduino-era constants. The Zephyr app uses the same physical pins via
> `gpio0`/`gpio1` (identity map — the nicenano variant's `g_ADigitalPinMap` is
> identity); buzzer = PWM2 ch0 (P0.02); I²C = I2C0 remapped to P1.15/P1.13 in
> `app.overlay` (the board-default P1.00/P0.11 collide with Select/Down).

Low power: every loop ends in `__SEV(); __WFE(); __WFE();` (sleep until interrupt).
The Zephyr port uses `k_msleep(1)` until the power-optimization phase.

## Code architecture

> The Arduino-era description below still documents the business logic, which
> the Zephyr port preserves byte-for-byte. File-level changes in the Zephyr
> tree: `src/main.cpp` is now the Zephyr app (platform layer + wiring; the
> Arduino main survives as `src/main_arduino.cpp`); the display lives in
> `lib/display_zephyr` (+ `lib/arduino_compat`, `lib_external/Adafruit_*`);
> persistence is Zephyr-FS littlefs (`/lfs/...`); battery uses the nRF SDK
> SAADC headers directly.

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

## Build (Zephyr/NCS — primary, since 2026-12-16)

- Prerequisite: nRF Connect SDK 3.4.3 (toolchain + `west`). Dev machine: NCS at
  `C:\tools\ncs\v3.4.3`, toolchain `C:\ncs\toolchains\5f5ef0cea0`.
- Build: `west build -b promicro_nrf52840/nrf52840/uf2 .` from the project root
  (`ZEPHYR_BASE` must point at the NCS zephyr dir when west is not on PATH).
  Output: `build/echorad/zephyr/zephyr.uf2` (~213 KB; FLASH ~13 %, RAM ~9 %).
- Flash: copy the UF2 onto the board's UF2 drive (double reset press), or
  `west flash -d build`. See `commands.md`.
- Config highlights (`prj.conf`): CPP, GPIO/PWM/I2C,
  `I2C_NRFX_TRANSFER_TIMEOUT=50`, `MAIN_STACK_SIZE=4096`, littlefs + flash map,
  `PICOLIBC_IO_FLOAT=y`, `HEAP_MEM_POOL_SIZE=4096`. `app.overlay`: littlefs
  fstab (`/lfs`, storage_partition @ 0xEC000, 32 KB, automount +
  format-on-first-mount), PWM2 routing, I2C0 remap to P1.15/P1.13.

## Build setup — PlatformIO (parked since 2026-12-16)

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
- ~~User instruction: do NOT git commit anything~~ (Arduino era). Superseded
  2026-12-15: the user commits after each verified migration step (branch
  `migrate-to-zephyr`).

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
- `impulseReceived` declared `volatile uint32_t` but assigned `false` (two pulses per
  loop iteration coalesce); RadSens `init()` never called explicitly (constructor handles
  I²C) — both preserved verbatim in the Zephyr driver (`src/rad_sens.{h,cpp}`, regs
  0x03/0x06 only). `Controller::init()` only stamps the accumulated-dose reset timestamp.
- I²C failure reads as `0.0`, no error state (kept from Arduino).
- **Do not clear the module** (user's explicit rule): the RadSens driver must NEVER
  read reg 0x09 (pulse counter).
- Display flush: every repaint flushes the full 128×64 framebuffer (~92 ms at
  100 kHz) — same as Arduino; repaints are on-demand (`needUpdateUI()` flag:
  2 s periodic + button/state changes). Big screen changes show the flush sweep;
  small changes (digits, cursor) are visually indistinguishable from it.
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
