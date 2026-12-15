#pragma once

#include <EchoController.h>

namespace EchoDisplay
{
    // Console-dump mock display for the migration period (steps 3-5): the
    // public surface the real EchoDisplay::Display (lib/Display) exposes to
    // main, but instead of rendering to the SSD1306 it prints the
    // controller's UI state to the console whenever the controller flags a
    // UI change. The real SSD1306/GFX backend is ported in step 6; the old
    // Arduino display files stay in lib/Display for reference.
    class Display
    {
    public:
        explicit Display(EchoController::Controller *controller) : controller(controller) {}

        void init();
        void update();
        void turnOn();
        void turnOff();

    private:
        void dumpState();

        EchoController::Controller *controller{0};
    };
}
