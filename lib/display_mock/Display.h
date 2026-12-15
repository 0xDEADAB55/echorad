#pragma once

#include <zephyr/kernel.h>

namespace EchoDisplay
{
    // Mock display for the migration period (steps 1-2): same public surface
    // as the real EchoDisplay::Display (lib/Display), but renders nothing —
    // it only logs to the console. The real SSD1306/GFX backend is ported in
    // a later step; the old Arduino display files stay in lib/ for reference.
    class Display
    {
    public:
        Display() = default;

        void init();
        void update();
        void turnOn();
        void turnOff();
    };
}
