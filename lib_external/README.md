# lib_external — downloaded third-party libraries for the NCS/Zephyr firmware.

Handmade code lives in `src/` and `lib/`; anything downloaded from the web
goes here. Currently: Adafruit_GFX and Adafruit_SSD1306 (vendored from the
Adafruit library ecosystem) as the SSD1306 panel backend — compiled directly
into the app by CMakeLists.txt, with the Print/Wire compatibility shims they
need in `lib/arduino_compat/`.