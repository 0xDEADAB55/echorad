#include <Display.h>

#include <zephyr/sys/printk.h>

namespace EchoDisplay
{
    void Display::init()
    {
        printk("ECHORAD: mock display init\n");
    }

    void Display::update()
    {
        // Renders nothing for now; the real SSD1306 backend comes later.
    }

    void Display::turnOn()
    {
        printk("ECHORAD: mock display ON\n");
    }

    void Display::turnOff()
    {
        printk("ECHORAD: mock display OFF\n");
    }
}
