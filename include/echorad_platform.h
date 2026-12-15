#pragma once

// Platform seam replacing <Arduino.h> for the Zephyr port of EchoController.
// The only Arduino facility the controller uses is millis(); it is
// implemented in src/main.cpp as a k_uptime_get() shim with the same 32-bit
// wrap, so the controller's wrap-handling logic stays valid unchanged.
#include <stdint.h>

uint32_t millis();
