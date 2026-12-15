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
  src/rad_sens.cpp
  lib/display_mock/Display.cpp
  # --- added in later migration steps ---
  # lib/EchoController/EchoController.cpp   # step 3: business logic
)

target_include_directories(app PRIVATE
  lib
  lib/display_mock
  include
)
