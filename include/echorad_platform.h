#pragma once

// Platform seam for the Zephyr port of EchoController. The only legacy
// facility the controller uses is millis(); it is implemented in
// src/main.cpp as a k_uptime_get() shim with the same 32-bit wrap, so the
// controller's wrap-handling logic stays valid unchanged.
#include <stdint.h>

uint32_t millis();
