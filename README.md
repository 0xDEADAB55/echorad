ECHORAD project, Dosimeter based on RadSense module

Project uses ProMicro from aliexpress, somewhat compatible with nice!nano v2

[EasyEDA project](https://oshwlab.com/aslan150495/echorad)


## Build

The build is self-contained: the `nicenano` board definition
(`boards/nicenano.json`) and its variant (`vendor/variants/nicenano`) are
vendored in the repository, so no patched global PlatformIO installation
is needed. The old "install option 1" step from
https://github.com/ICantMakeThings/Nicenano-NRF52-Supermini-PlatformIO-Support
is no longer required (that repo is credited as the source of the board
and variant files).

Run the portable build wrapper. It keeps all PlatformIO packages (platform,
toolchain, framework, libraries) inside the project's `.pio-home` directory
instead of the global `~/.platformio`:

- Windows: `.\build.ps1` (extra args are passed to `pio run`, e.g. `.\build.ps1 -t clean`).
  If running scripts is disabled on your system (the Windows default), use
  `powershell -ExecutionPolicy Bypass -File .\build.ps1` instead.
- Linux/macOS: `./build.sh`

The only global prerequisite is PlatformIO Core itself
(https://docs.platformio.org/en/latest/core_installation.html).
The first build downloads the nRF52 toolchain and framework into
`.pio-home`; afterwards the project builds offline, and the folder can be
copied as-is to another machine with the same OS. If you use an IDE or
plain `pio` instead of the wrapper, set the `PLATFORMIO_CORE_DIR`
environment variable to `<project>\.pio-home`.

Arduino core for nice!nano v2
- https://github.com/selimmeric/Adafruit_nRF52_Arduino_Nice-NanoV2

Some pinout and docs
https://nicekeyboards.com/docs/nice-nano/pinout-schematic/

Some useful platfromio recources:
- https://github.com/platformio/platform-nordicnrf52/blob/develop/boards/nrf52840_mdk.json
- https://github.com/platformio/platform-nordicnrf52/tree/develop/builder
- https://github.com/platformio/platform-nordicnrf52/tree/master/examples/arduino-ble-led
- https://github.com/platformio/platform-nordicnrf52

EasyEDA used for schematics
- https://pro.easyeda.com/editor

Used fonts:
- https://github.com/immortalserg/AdafruitGFXRusFonts

Portable build notes:
- the vendored variant is compiled via `board_build.variants_dir`, the
  mechanism from https://github.com/platformio/builder-framework-arduino-nrf5/pull/12
  (merged upstream and part of the nordicnrf52 platform builder)
- board manifests in the project `boards/` folder are picked up natively
  by PlatformIO as the highest-priority board search path
