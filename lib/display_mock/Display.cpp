#include "Display.h"

#include <zephyr/sys/printk.h>

namespace EchoDisplay
{
    void Display::init()
    {
        printk("ECHORAD: mock display init\n");
    }

    void Display::turnOn()
    {
        printk("ECHORAD: mock display ON\n");
    }

    void Display::turnOff()
    {
        printk("ECHORAD: mock display OFF\n");
    }

    // Dumps the controller UI state to the console whenever the controller
    // flags a UI change (the same trigger the real renderer uses): every
    // 2-second controller tick, plus every menu/action change.
    void Display::update()
    {
        if (controller == 0 || !controller->needUpdateUI())
            return;

        dumpState();
    }

    void Display::dumpState()
    {
        using EchoController::Controller;

        // Floats formatted without a float-printf dependency: scaled to
        // integers and printed with fixed decimal counts.
        const float levelSv = controller->getObservedLevelSv();
        const uint32_t levelM = (uint32_t)(levelSv * 1000.0f + 0.5f); // uSv/h x1000
        const float doseSv = controller->getAccumulatedDoseSv();
        const uint32_t doseM = (uint32_t)(doseSv * 1000.0f + 0.5f); // uSv x1000
        const float volt = controller->getBatteryLevelVoltage();
        const uint32_t voltC = (uint32_t)(volt * 100.0f + 0.5f); // V x100

        static const char *const uiStateNames[] = {"Screen", "Menu", "Submenu"};
        static const char *const screenNames[] = {"Main", "Accumulated"};
        static const char *const soundNames[] = {"none", "beep", "click"};
        static const char *const alarmNames[] = {"idle", "RINGING", "snoozing"};

        printk("--- UI: %s | screen: %s | level: %lu.%03lu uSv/h (%s, %s) ---\n",
               uiStateNames[(uint8_t)controller->getUiState()],
               screenNames[(uint8_t)controller->getScreen()],
               (unsigned long)(levelM / 1000), (unsigned long)(levelM % 1000),
               controller->getIsModeObserveStatic() ? "static" : "dynamic",
               controller->getIsUsingMicroSieverts() ? "uSv" : "mR");

        // Menu / submenu items with the cursor marked.
        const uint8_t count = controller->getMenuCount();
        if (controller->getUiState() != EchoController::UiState::ScreenView && count > 0)
        {
            const uint8_t cursor = controller->getMenuCursor();
            for (uint8_t i = 0; i < count; i++)
            {
                printk("  %s %s\n", i == cursor ? ">" : " ",
                       controller->getMenuTitle(i));
            }
        }

        if (controller->getConfirmPending())
        {
            printk("  confirm: \"%s\" @ %s\n", controller->getConfirmTitle(),
                   controller->getConfirmCursor() == 0 ? "yes" : "no");
        }

        printk("    dose: %lu.%03lu uSv (since %lu s) | batt: %u%% %lu.%02lu V "
               "charging:%s | up: %lu s | alarm: %s | sound: %s | light: %s | disp: %s\n",
               (unsigned long)(doseM / 1000), (unsigned long)(doseM % 1000),
               (unsigned long)controller->getAccumulatedSinceSeconds(),
               controller->getBatteryLevelPercentage(),
               (unsigned long)(voltC / 100), (unsigned long)(voltC % 100),
               controller->getIsBatteryCharging() ? "yes" : "no",
               (unsigned long)controller->getUptimeSeconds(),
               alarmNames[(uint8_t)controller->getAlarmState()],
               soundNames[(uint8_t)controller->GetSoundMode()],
               controller->getIsLightOn() ? "on" : "off",
               controller->getIsDisplayOn() ? "on" : "off");
    }
}
