# ECHORAD — AGENTS.md (project memory for future sessions)

_Last updated: 2026-12-16 (migration steps 1–9 complete, BLE beacon verified on
hardware, legacy PlatformIO tree purged)_

## What it is

Portable Geiger-counter dosimeter based on the **ClimateGuard RadSens** module
(I²C @ 0x66), firmware for an **nRF52840 board**: AliExpress ProMicro-nRF52840
clone, "somewhat compatible with nice!nano v2" (nice!nano v2 = ProMicro
footprint, S140 SoftDevice, UF2 bootloader). Custom PCB designed in KiCad/EasyEDA.
Device UI language is Russian; working language in the repo is English.

## Status

Firmware was ported from PlatformIO/Arduino to **nRF Connect SDK 3.4.3
(= Zephyr 4.4.2)**, board target `promicro_nrf52840/nrf52840/uf2`. Branch
`migrate-to-zephyr`; the Arduino-era tip is commit `cd7cfd9` (reference diff
point — the Arduino tree itself was deleted in the legacy purge, see below).

Migration rules (user): port current logic only during the migration phase —
no new logic, no fixes; keep C++; pins must not move; dead code deleted; buzzer
on hardware PWM; work one step at a time; **commit only when the user says so**
(after they flash and verify on hardware). New features (BLE beacon etc.) are
user-requested exceptions to "no new logic".

Steps and commits (chronological):

1–2. `0e414eb` — Zephyr scaffold + platform layer (`src/main.cpp`: millis seam,
   flag-only button ISRs + debounce/long-press, PWM2 buzzer, Geiger ISR,
   console) + RadSens driver (`src/rad_sens.{h,cpp}`, regs 0x03/0x06 only).
3. `9696b81` — EchoController wired into the app; console-dump mock display
   (`lib/display_mock`, removed in the legacy purge).
4. `020b375` — persistence: littlefs on the Storage partition (`/lfs`, fstab in
   `app.overlay`); blobs `/lfs/echorad.cfg` + `/lfs/echorad.dose` (magic/version
   guarded).
5. `b475757` — battery: `readBatteryVoltage()` + USBREGSTATUS charging detect;
   SDK register headers from the nrfx module
   (`modules/hal/nordic/nrfx/bsp/stable/mdk`, added to the include path in
   CMakeLists — the nrfx wrapper computes MDK_DIR but never adds it); `<nrf.h>`
   + `<nrf52_erratas.h>` included explicitly.
6. `0a280e1` — real SSD1306 display: Adafruit_GFX + Adafruit_SSD1306 vendored
   into `lib_external/`; hand-made `lib/arduino_compat` (minimal Print,
   Wire-compatible I2C adapter); `lib/display_zephyr` port with only the
   transport seam changed (rendering logic byte-identical);
   `CONFIG_HEAP_MEM_POOL_SIZE=4096` (driver mallocs its 1 KiB framebuffer) +
   `CONFIG_PICOLIBC_IO_FLOAT=y`. WIRE_MAX restored to the Arduino value (63).
7. `aa6e1c0` — docs: Zephyr-era README + migration record.
   — `fc07577` — dose: integrate the dynamic rate, not the toggle-selected
   observed rate (static average's sliding-window lag undercounts exposure
   onset; the observe toggle now only drives display/zone bands).
8–9. `e9dc0ed` — BLE beacon + Bluetooth submenu (milestone, verified on
   hardware and against sniffer captures; see "BLE beacon" below).
   — pending — legacy purge: PlatformIO tree, dead Arduino main, unused libs
   (`lib/Display`, `lib/display_mock`, `lib/FontBahamas`), PIO boilerplate
   READMEs, PIO-era `.vscode` files deleted; all direct Arduino-era comments
   removed or reworded (useful non-Arduino comments kept).

Deferred / TBD (future phases):

1. Power management — consider WFE or longer sleeps (the loop currently ends
   in `k_msleep(1)`; the Arduino original used `__SEV()/__WFE()`).
2. Complete separation of logic and hardware so the code is easily portable
   to ESP32 (platform seam behind EchoController/Display; an ESP32 port would
   reuse the controller logic and the wire protocol in `docs/PROTOCOL.md`).

## Hardware / pin map (from src/main.cpp)

| Function | Constant | Note |
|---|---|---|
| Geiger pulse input | `PIN_GEIGER` (P1.06) | falling-edge ISR, flag-only |
| Buzzer | `PIN_BUZZER` (P0.02) | PWM2 ch0 routed in app.overlay |
| Pulse indicator LED | `PIN_LED_INDICATOR` (P0.17) | 50 ms blink per pulse |
| Button Up | `PIN_BTN_UP` (P1.04) | CHANGE ISR (flag only); menu up; on screens: cycle sound mode |
| Button Down | `PIN_BTN_DOWN` (P0.11) | CHANGE ISR (flag only); menu down; on screens: toggle light |
| Button Select | `PIN_BTN_SELECT` (P1.00) | CHANGE ISR (flag only); menu/select, cycles values |
| Button Switch | `PIN_BTN_SWITCH` (P0.24) | short = screen switch / back in menu; long (700 ms) = display on/off |
| I²C OLED + RadSens | I2C0 remapped in app.overlay | SDA=P1.15, SCL=P1.13, 100 kHz (board defaults collide with Select/Down) |

Low power: the Zephyr loop ends in `k_msleep(1)` until the power-optimization
phase (the Arduino original slept with `__SEV()/__WFE()`).

## Code architecture

- `src/main.cpp` — Zephyr app: wiring, flag-only button ISRs, generic
  `updateButton()` debounce (50 ms) + short/long classification (700 ms), loop
  dispatches `controller.onButton(ButtonId, isLongPress)`, feeds the beacon.
- `src/beacon.{h,cpp}` — BLE beacon (see below).
- `src/rad_sens.{h,cpp}` — RadSens driver rewrite (CG_RadSens protocol):
  regs 0x03/0x06 only, two-transaction read, 50 ms per-transfer I2C timeout.
- `lib/EchoController` — business logic (`Controller` class):
  - polls RadSens every 2 s: dynamic (<123 s window) / static (500 s window),
    ×0.00877 → µSv/h (constant `R_TO_SV_RATIO`; RadSens outputs µR/h,
    1 R ≈ 8.77 mSv gamma; Display divides back for the µR/h view).
  - battery: SAADC on VDDHDIV5 (nRF52 errata-212 workaround), 10 s sampling,
    100-sample rolling average, charging via `USBREGSTATUS` VBUSDETECT,
    voltage→% interpolation (4.15 V=100 % … 3.50 V=5 %).
  - UI state machine `UiState {ScreenView, Menu, Submenu}` ×
    `Screen {Main, Accumulated}` + modal alarm state; data-driven menus
    (`TOP_MENU` / `INDICATION_MENU` / `RESET_MENU` / `DOSE_MENU` /
    `BEACON_MENU` in the .cpp anonymous namespace).
  - `accumulateDose()` integrates the **dynamic** rate over real elapsed time
    (commit `fc07577`); `resetAccumulatedDose()` zeroes dose + timestamp and
    re-arms alarms/wake.
  - Alarm/wake engine: wake — accumulated ≥ "Пробужд" threshold → display on +
    three 1 s beeps (latched). Level alarm — observed rate ≥ "Трев. ур." →
    ТРЕВОГА screen + ring/snooze state machine (60 s auto-stop, snooze presets
    off/5м/1ч/6ч/12ч). Accumulated alarm — dose ≥ "Сигнал" → same ring; on stop
    the threshold advances to the next preset ("далее", wraps) or off. Auto
    display-off ("Автооткл") after button inactivity, paused while ringing.
    Alarms/wake deferred while the user is in a menu (display on).
  - Settings persistence: menu-tunable values written to `/lfs/echorad.cfg`
    (magic+version, blob version **3**: units, sound, light, observe,
    beaconInterval, beaconUrgent, wake/level/alarm presets, auto-off) only on
    menu exit; dose in `/lfs/echorad.dose` (written when unsaved dose grows
    ≥ 10 µSv, force-saved on "Сброс дозы"). Blob version mismatch → defaults
    (one-time resets on schema bumps are acceptable to the user).
- `lib/display_zephyr` (`EchoDisplay::Display`) — SSD1306 128×64 @ 0x3C via
  the vendored Adafruit driver + `lib/arduino_compat` I2C adapter. Splash 3 s
  at boot; battery glyph + voltage; uptime; "дин/срд" lines; status word by
  threshold (<0.3 НОРМ.ФОН … else АВАРИЯ, µSv/h); on-demand repaints
  (`needUpdateUI()`: 2 s periodic + state changes); full-frame flush ~92 ms.
- `lib/arduino_compat` — **live** compatibility layer (name kept): minimal
  Print class + Wire-compatible I2C adapter (`i2c_bus_adapter.h`, included by
  the vendored Adafruit_SSD1306). Not legacy debris.
- `lib/FontTimesNR|FontFreeMono|FontBat6` — GFX font headers (Times New Roman
  Cyrillic 6 pt main font, FreeMono digits, Bat6 battery glyph).
- `lib_external/` — vendored third-party: Adafruit_GFX + Adafruit_SSD1306
  (see `lib_external/README.md`).

## BLE beacon (steps 8–9)

- **Model**: non-connectable legacy advertising in bursts. Each send = ~350 ms
  window of packets at ~100 ms spacing (covers the 3 adv channels), then quiet
  until the next period. Periods (menu): off / 2 s / 10 s / 30 s / 1 m / 10 m,
  default 10 s. Urgent burst on dose-rate deviation (dyn > 2×stat or
  dyn < stat/2), min 2 s spacing, inert when off. Burst interval caps force
  the burst model (BLE adv interval max 10.24 s).
- **Payload**: manufacturer-specific data, company ID **0xEC80** (wire `80 EC`
  little-endian), version byte 1, rates in **0.01 µSv/h** (uint32 LE), dose in
  µSv (uint32 LE), battery byte (255 = USB, else round(V×50)). Full wire spec,
  byte order, sniffed examples and a parse walkthrough: **`docs/PROTOCOL.md`**
  — read it before writing any receiver.
- **Identity**: fixed prefix `EC:80:5A:D1` + 2-byte random suffix, persisted in
  `/lfs/echorad.id` (suffix only; prefix immutable in code); submenu action
  "Новый ID" regenerates the suffix behind a да/нет confirmation. Mechanics:
  `CONFIG_BT_ID_MAX=2` (default identity slot can neither be reset nor
  deleted), `bt_id_create()` at stack-ready, and
  `BT_LE_ADV_OPT_USE_IDENTITY` on the adv param — **without that option the
  host gives non-connectable advertising a fresh private (NRPA) address per
  session**, which is why early captures showed five "ECHORAD" devices.
- **Menu**: top "Bluetooth ->" opens `BEACON_MENU`: Интервал (cycle),
  Срочно (toggle), Новый ID (confirmed), back. Settings blob v3 persists
  interval + urgent.
- Verified on hardware: single stable ECHORAD in scanners, bursts at the
  configured period, sniffer-decoded payload matching the spec.

## Build (Zephyr/NCS)

- Prerequisite: nRF Connect SDK 3.4.3 (toolchain + `west`). Dev machine: NCS at
  `C:\tools\ncs\v3.4.3`, toolchain `C:\ncs\toolchains\5f5ef0cea0`.
- Build: `west build -b promicro_nrf52840/nrf52840/uf2 .` from the project root
  (`ZEPHYR_BASE` must point at the NCS zephyr dir when west is not on PATH).
  Output: `build/echorad/zephyr/zephyr.uf2` (~394 KB; FLASH ~24 %, RAM ~15 %).
- Flash: copy the UF2 onto the board's UF2 drive (double reset press), or
  `west flash -d build`. See `commands.md`.
- Config highlights (`prj.conf`): CPP, GPIO/PWM/I2C,
  `I2C_NRFX_TRANSFER_TIMEOUT=50`, `MAIN_STACK_SIZE=4096`, littlefs + flash map,
  `PICOLIBC_IO_FLOAT=y`, `HEAP_MEM_POOL_SIZE=4096`, `BT=y` + `BT_PERIPHERAL=y`
  + `BT_DEVICE_NAME="ECHORAD"` + `BT_ID_MAX=2`. `app.overlay`: littlefs fstab
  (`/lfs`, storage_partition @ 0xEC000, 32 KB, automount + format-on-first-
  mount), PWM2 routing, I2C0 remap to P1.15/P1.13.
- The build is self-contained apart from NCS/Zephyr/compiler: no PlatformIO
  dependency anywhere.

## Legacy purge (2026-12-16)

The PlatformIO/Arduino tree is **deleted** (not parked): `.pio/`, `.pio-home/`,
`platformio.ini`, `build.ps1/sh`, `boards/`, `vendor/`, `test/`,
`src/main_arduino.cpp`, `lib/Display/`, `lib/display_mock/`,
`lib/FontBahamas/`, PIO-boilerplate READMEs, PIO-era `.vscode` files. Arduino-
era code lives only in git history (`cd7cfd9` and earlier). Comments that
directly referenced the Arduino era were removed or reworded; useful
non-Arduino comments were kept. `lib/arduino_compat` stays (live code).

## Board-ecosystem research (history, 2026-12-14)

- No native PlatformIO support for nicenano/ProMicro-nRF52840 clones:
  open requests platformio/platform-nordicnrf52 #195, #205, #210; PR #211
  (ICantMakeThings) unmerged. Zephyr mainline has `promicro_nrf52840` (board
  "type", not actively maintained) — the target this firmware uses.
- Arduino IDE: pdcook/nRFMicro-Arduino-Core BSP. PlatformIO community:
  LeeorNahum/platform-n-able-pro-micro-nrf52840 (NimBLE-focused).

## Other notes / known quirks (preserved verbatim in the Zephyr driver)

- `impulseReceived` declared `volatile uint32_t` but assigned `false` (two
  pulses per loop iteration coalesce); RadSens `init()` never called
  explicitly (constructor handles I²C) — both preserved.
- I²C failure reads as `0.0`, no error state (kept from Arduino).
- **Do not clear the module** (user's explicit rule): the RadSens driver must
  NEVER read reg 0x09 (pulse counter) — reading it resets the module's
  accumulated counter.
- Display flush: every repaint flushes the full 128×64 framebuffer (~92 ms at
  100 kHz); repaints are on-demand. Big screen changes show the flush sweep.
- Alarm presets: [нет, 0.44, 1, 10, 100, 1000] µSv (0.44 ≈ 50 µR/h); level
  alarm: [нет, 0.5, 1, 3, 10, 100] µSv/h; wake: [нет, 0.3, 1, 3, 10, 100] µSv.
- Beacon payload rate resolution: 0.01 µSv/h in uint32 fields (background
  0.05–0.3 µSv/h must stay nonzero on receivers). The u16-rate revision that
  existed briefly before the milestone is distinguishable by AD length — see
  `docs/PROTOCOL.md`.
- Upload: UF2 drag-and-drop or `west flash`; the board's bootloader expects
  UF2 (nice!nano-style).
- `docs/`: nRF52840 PS v1.11 PDF, pinout.png, PROTOCOL.md (beacon wire spec).
  `kikad/`: KiCad schematic/PCB with custom Nice_Nano_V2 footprints.
  EasyEDA: https://oshwlab.com/aslan150495/echorad
- Git history arc: display/i2c bring-up → Cyrillic fonts → v1 release →
  debounce → click sound → battery averaging/uptime → charging indication →
  display-off long press → battery interpolation → EasyEDA → Zephyr migration
  steps 1–7 → dose integrator fix → BLE beacon milestone → legacy purge.