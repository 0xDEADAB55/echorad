# ECHORAD — nRF Connect SDK / Zephyr application.
#
# Board: promicro_nrf52840/nrf52840/uf2 (nice!nano / Pro Micro nRF52840 clone)
#
# Build (from an NCS toolchain shell):
#   west build -b promicro_nrf52840/nrf52840/uf2 .
#
# The firmware is C++ (CONFIG_CPP in prj.conf). Handmade libraries live in
# lib/, downloaded third-party code will live in lib_external/.
# The PlatformIO tree (platformio.ini, boards/nicenano.json, vendor/, ...)
# is untouched and parked until the migration is complete.

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(echorad)

target_sources(app PRIVATE
  src/main.cpp
  src/beacon.cpp
  src/rad_sens.cpp
  lib/display_zephyr/Display.cpp
  lib/arduino_compat/Print.cpp
  lib_external/Adafruit_GFX/Adafruit_GFX.cpp
  lib_external/Adafruit_SSD1306/Adafruit_SSD1306.cpp
  lib/EchoController/EchoController.cpp
)

target_include_directories(app PRIVATE
  lib
  lib/display_zephyr
  lib/EchoController
  lib/arduino_compat
  lib_external/Adafruit_GFX
  lib_external/Adafruit_SSD1306
  lib/FontTimesNR
  lib/FontFreeMono
  lib/FontBat6
  include
  src
)

# PROGMEM is a no-op on ARM (data lives in flash anyway); the vendored
# Adafruit sources and Display.h use it for AVR compatibility (step 6).
zephyr_compile_definitions(PROGMEM=)

# nRF SDK (MDK) register headers for the battery code (step 5): nrf.h is
# Zephyr-aware (pulls in the nrfx wrapper's mdk_config.h) and selects the
# chip from NRF52840_XXAA. The nrfx module wrapper computes MDK_DIR but
# does not put bsp/stable/mdk on the include path, so add it here.
zephyr_include_directories(${ZEPHYR_BASE}/../modules/hal/nordic/nrfx/bsp/stable/mdk)
