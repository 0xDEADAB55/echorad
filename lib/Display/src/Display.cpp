#include <Display.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <FontTimesNR.h>
#include <FontFreeMono.h>
#include <FontBat6.h>

namespace EchoDisplay
{
    void Display::init()
    {
        display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
        display.setFont(&TimesNRCyr6pt8b);
        display.clearDisplay();
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        drawSplash();
        display.display();
        delay(3000); // Show splash screen for 2 seconds
    }

    void Display::clear()
    {
        display.clearDisplay();
    }

    void Display::print(const char *text)
    {
        display.println(text);
        display.display();
    }

    void Display::printNumber(uint32_t number)
    {
        display.clearDisplay();
        display.setCursor(0, 10);
        display.setFont(DIGIT_FONT);
        display.print(number);
        display.display();
    }

    void Display::update()
    {
        frame++;
        if (controller->needUpdateUI())
        {
            repaint();
        }
    }

    void Display::repaint()
    {
        if (!controller->getIsDisplayOn())
        {
            turnOff();
            return;
        }
        turnOn();
        display.clearDisplay();

        switch (controller->getUiState())
        {
        case EchoController::UiState::Menu:
            renderMenu();
            break;
        case EchoController::UiState::Submenu:
            renderSubmenu();
            break;
        default:
            if (controller->getScreen() == EchoController::Screen::Accumulated)
                renderAccumulatedScreen();
            else
                renderMainScreen();
            break;
        }

        display.display();
    }

    void Display::renderMainScreen()
    {
        drawBatteryLevel();
        drawUptime();
        drawRadiationLevel();
        drawIconColumn();
    }

    void Display::renderAccumulatedScreen()
    {
        drawBatteryLevel();
        drawUptime();

        display.setCursor(0, 22);
        display.setFont(MAIN_FONT);
        display.println("НАКОПЛЕНО");

        // Dose value (mock: accumulator stays at 0 until implemented).
        const bool usingSv = controller->getIsUsingMicroSieverts();
        const float doseSv = controller->getAccumulatedDoseSv();
        const float dose = usingSv ? doseSv : doseSv / R_TO_SV_RATIO;
        char doseStr[16];
        formatFloat(doseStr, sizeof(doseStr), dose, 7, 3);
        display.setCursor(0, 40);
        display.setFont(LARGE_FONT);
        display.print(doseStr);
        display.setFont(MAIN_FONT);
        display.print(usingSv ? " мкЗв" : " мкР");

        // Time since the last reset.
        char sinceStr[16];
        formatUptime(sinceStr, sizeof(sinceStr), controller->getAccumulatedSinceSeconds());
        display.setCursor(0, 52);
        display.setFont(MAIN_FONT);
        display.print("с сброса: ");
        display.setFont(DIGIT_FONT);
        display.print(sinceStr);
    }

    void Display::renderMenu()
    {
        const uint8_t count = controller->getMenuCount();
        const uint8_t cursor = controller->getMenuCursor();
        const uint8_t visible = MENU_VISIBLE_ROWS;

        // Cursor-follow scroll; clamped so rows are never clipped. Re-entering
        // the menu resets the cursor to 0, which pulls the scroll back to top.
        if (cursor < menuScrollTop)
            menuScrollTop = cursor;
        else if (cursor >= menuScrollTop + visible)
            menuScrollTop = cursor - visible + 1;
        if (count > visible && menuScrollTop > count - visible)
            menuScrollTop = count - visible;

        for (uint8_t i = menuScrollTop; i < count && i < menuScrollTop + visible; i++)
        {
            const int y = MENU_TOP + (i - menuScrollTop) * MENU_ROW_HEIGHT;

            display.setCursor(0, y);
            display.setFont(MAIN_FONT);
            display.print(i == cursor ? ">" : " ");
            display.setCursor(8, y);

            if (controller->getMenuKind(i) == EchoController::MenuItemKind::Wake)
            {
                // Wake threshold: same print technique as the radiation lines —
                // title + value in digit font + unit in main font. The threshold
                // is stored in µSv, so the unit is always мкЗв (never converted).
                display.print(controller->getMenuTitle(i));
                const float sv = controller->getWakeThresholdSv();
                if (sv <= 0.0f)
                {
                    display.print("нет");
                }
                else
                {
                    char value[8];
                    if (sv >= 1.0f)
                        snprintf(value, sizeof(value), "%ld", (long)sv);
                    else
                        formatFloat(value, sizeof(value), sv, 3, 1); // "0.3"
                    display.setFont(DIGIT_FONT);
                    display.print(value);
                    display.setFont(MAIN_FONT);
                    display.print(" мкЗв");
                }
            }
            else
            {
                char label[32];
                formatMenuItemLabel(label, sizeof(label), i);
                display.print(label);
            }
        }
    }

    void Display::renderSubmenu()
    {
        const uint8_t count = controller->getMenuCount();
        const uint8_t cursor = controller->getMenuCursor();

        for (uint8_t i = 0; i < count; i++)
        {
            const int y = SUBMENU_TOP + i * SUBMENU_ROW_HEIGHT;
            char label[32];
            formatMenuItemLabel(label, sizeof(label), i);

            display.setFont(MAIN_FONT);
            display.setCursor(0, y);
            display.print(i == cursor ? ">" : " ");
            display.setCursor(8, y);
            display.print(label);

            drawSubmenuRowIcon(y, controller->getMenuKind(i));
        }
    }

    void Display::formatMenuItemLabel(char *buf, size_t bufSize, uint8_t index)
    {
        const char *title = controller->getMenuTitle(index);

        switch (controller->getMenuKind(index))
        {
        case EchoController::MenuItemKind::Units:
            snprintf(buf, bufSize, "%s%s", title,
                     controller->getIsUsingMicroSieverts() ? "мкЗв/ч" : "мкР/ч");
            break;
        case EchoController::MenuItemKind::Observe:
            snprintf(buf, bufSize, "%s%s", title,
                     controller->getIsModeObserveStatic() ? "стат" : "динам");
            break;
        case EchoController::MenuItemKind::Beacon:
            snprintf(buf, bufSize, "%s%s", title,
                     controller->getBeaconEnabled() ? "вкл" : "выкл");
            break;
        case EchoController::MenuItemKind::Wake:
        {
            const float sv = controller->getWakeThresholdSv();
            if (sv <= 0.0f)
            {
                snprintf(buf, bufSize, "%s%s", title, "нет");
            }
            else
            {
                char value[8];
                formatFloat(value, sizeof(value), sv, 4, 1);
                snprintf(buf, bufSize, "%s%s", title, value);
            }
            break;
        }
        case EchoController::MenuItemKind::Alarm:
            snprintf(buf, bufSize, "%s%u", title, controller->getAlarmIntensity());
            break;
        case EchoController::MenuItemKind::Sound:
        {
            const char *modeName;
            switch (controller->GetSoundMode())
            {
            case EchoController::SoundMode::NoSound:
                modeName = "нет";
                break;
            case EchoController::SoundMode::Beep:
                modeName = "гудок";
                break;
            case EchoController::SoundMode::Click:
                modeName = "щелчок";
                break;
            default:
                modeName = "?";
                break;
            }
            snprintf(buf, bufSize, "%s%s", title, modeName);
            break;
        }
        case EchoController::MenuItemKind::Light:
            snprintf(buf, bufSize, "%s%s", title,
                     controller->getIsLightOn() ? "вкл" : "выкл");
            break;
        default:
            snprintf(buf, bufSize, "%s", title);
            break;
        }
    }

    void Display::drawSubmenuRowIcon(int y, EchoController::MenuItemKind kind)
    {
        switch (kind)
        {
        case EchoController::MenuItemKind::Sound:
            switch (controller->GetSoundMode())
            {
            case EchoController::SoundMode::NoSound:
                display.drawBitmap(106, y, image_volume_no_sound_bits, 18, 16, 1);
                break;
            case EchoController::SoundMode::Beep:
                display.drawBitmap(110, y, image_volume_sound_bits, 14, 15, 1);
                break;
            case EchoController::SoundMode::Click:
                display.drawBitmap(111, y, image_volume_click_bits, 13, 15, 1);
                break;
            default:
                break;
            }
            break;
        case EchoController::MenuItemKind::Light:
            if (controller->getIsLightOn())
            {
                display.drawBitmap(108, y, image_light_bits, 16, 16, 1);
            }
            else
            {
                display.drawBitmap(112, y + 1, image_no_ligth_bits, 8, 14, 1);
            }
            break;
        default:
            break;
        }
    }

    void Display::drawIconColumn()
    {
        drawSound();
        drawLight();
        drawUnits();
        drawScreenIndicator();
    }

    void Display::drawScreenIndicator()
    {
        // Placeholder: unit bitmaps until dedicated screen icons are made.
        if (controller->getScreen() == EchoController::Screen::Accumulated)
        {
            display.drawBitmap(112, 47, image_no_unit_bits, 15, 15, 1);
        }
        else
        {
            display.drawBitmap(112, 47, image_unit_bits, 15, 15, 1);
        }
    }

    void Display::drawBatteryLevel()
    {

        const auto percentage = controller->getBatteryLevelPercentage();
        const float voltage = controller->getBatteryLevelVoltage();

        display.setCursor(0, 10);
        display.setFont(&Bat6pt7b);
        char level = '0';
        if (percentage >= 20)
        {
            level = '1';
        }
        if (percentage >= 30)
        {
            level = '2';
        }
        if (percentage >= 60)
        {
            level = '3';
        }
        if (percentage >= 80)
        {
            level = '4';
        }

        display.print(level);
        if (controller->getIsBatteryCharging())
        {
            display.drawBitmap(17, 2, image_battery_charging_bits, 6, 10, 1);
            return;
        }
        display.setFont(DIGIT_FONT);
        display.print(voltage, 2);
        display.print('B');
    }

    void Display::drawRadiationLevel()
    {
        const float dynLevelSv = controller->getDynamicRadiationLevel();
        const float statLevelSv = controller->getStaticRadiationLevel();

        if (controller->getIsUsingMicroSieverts())
        {
            char dynRadiationStr[16];
            formatFloat(dynRadiationStr, sizeof(dynRadiationStr), dynLevelSv, 6, 3);

            char statRadiationStr[16];
            formatFloat(statRadiationStr, sizeof(statRadiationStr), statLevelSv, 6, 3);
            display.setCursor(0, 20);
            display.setFont(MAIN_FONT);
            display.print("дин ");
            display.setFont(DIGIT_FONT);
            display.print(dynRadiationStr);
            display.setFont(MAIN_FONT);
            display.println(" мкЗв/ч");
            display.print("срд ");
            display.setFont(DIGIT_FONT);
            display.print(statRadiationStr);
            display.setFont(MAIN_FONT);
            display.println(" мкЗв/ч");
        }
        else
        {
            const float dynLevelR = controller->getDynamicRadiationLevel() / R_TO_SV_RATIO;
            const float statLevelR = controller->getStaticRadiationLevel() / R_TO_SV_RATIO;
            char dynRadiationStr[16];
            formatFloat(dynRadiationStr, sizeof(dynRadiationStr), dynLevelR, 7, 1);

            char statRadiationStr[16];
            formatFloat(statRadiationStr, sizeof(statRadiationStr), statLevelR, 7, 1);
            display.setCursor(0, 20);
            display.setFont(MAIN_FONT);
            display.print("дин ");
            display.setFont(DIGIT_FONT);
            display.print(dynRadiationStr);
            display.setFont(MAIN_FONT);
            display.println(" мкР/ч");
            display.print("срд ");
            display.setFont(DIGIT_FONT);
            display.print(statRadiationStr);
            display.setFont(MAIN_FONT);
            display.println(" мкР/ч");
        }

        float observedLevelSv = dynLevelSv;

        if (controller->getIsModeObserveStatic())
        {
            observedLevelSv = statLevelSv;
        }

        const char *status;
        if (observedLevelSv < 0.3f)
            status = "НОРМ.ФОН";
        else if (observedLevelSv < 1.0f)
            status = "НОРМ+ФОН";
        else if (observedLevelSv < 3.0f)
            status = "ПОВЫШЕН";
        else if (observedLevelSv < 10.0f)
            status = "ВЫСОКИЙ";
        else if (observedLevelSv < 100.0f)
            status = "ОПАСНОСТЬ";
        else
            status = "АВАРИЯ";

        display.setCursor(0, 55);
        display.setFont(LARGE_FONT);
        display.println(status);
    }

    void Display::drawSound()
    {
        auto soundMode = controller->GetSoundMode();

        switch (soundMode)
        {
        case EchoController::SoundMode::NoSound:
            display.drawBitmap(112, 1, image_volume_no_sound_bits, 18, 16, 1);
            break;

        case EchoController::SoundMode::Beep:
            display.drawBitmap(113, 1, image_volume_sound_bits, 14, 15, 1);
            break;

        case EchoController::SoundMode::Click:
            display.drawBitmap(113, 1, image_volume_click_bits, 13, 15, 1);
            break;

        default:
            display.drawBitmap(112, 1, image_volume_no_sound_bits, 18, 16, 1);
            break;
        }
    }

    void Display::drawLight()
    {
        // Placeholder for drawing light icon
        if (controller->getIsLightOn())
        {
            // light
            display.drawBitmap(112, 16, image_light_bits, 16, 16, 1);
        }
        else
        {
            // no_ligth
            display.drawBitmap(116, 17, image_no_ligth_bits, 8, 14, 1);
        }
    }

    void Display::drawUnits()
    {
        if (controller->getIsUsingMicroSieverts())
        {
            // mkSv/h units
            display.drawBitmap(112, 32, image_unit_bits, 15, 15, 1);
        }
        else
        {
            // mkR/H units
            display.drawBitmap(112, 32, image_no_unit_bits, 15, 15, 1);
        }
    }

    void Display::drawSplash()
    {
        // echo_splash
        display.drawBitmap(0, 0, image_echo_splash_bits, 128, 64, 1);
    }

    void Display::turnOn()
    {
        display.ssd1306_command(SSD1306_DISPLAYON);
    }

    void Display::turnOff()
    {
        display.ssd1306_command(SSD1306_DISPLAYOFF);
    }

    void Display::drawUptime()
    {
        display.setFont(DIGIT_FONT);
        char uptimeStr[16];

        formatUptime(
            uptimeStr,
            sizeof(uptimeStr),
            controller->getUptimeSeconds());
        display.setCursor(58, 10);
        display.print(uptimeStr);
    }

    void Display::formatFloat(char *out,
                              size_t outSize,
                              float value,
                              uint8_t width,
                              uint8_t decimals)
    {
        // Count digits in the whole part
        uint8_t wholeDigits = 1; // at least 1
        long whole = (long)abs(value);
        while (whole >= 10)
        {
            whole /= 10;
            wholeDigits++;
        }
        // Account for minus sign
        if (value < 0)
            wholeDigits++;

        // dot takes 1 character, so available space for decimals is:
        // width - wholeDigits - 1 (for the dot)
        int availableDecimals = (int)width - (int)wholeDigits - 1;

        // Clamp: don't exceed requested decimals, don't go below 0
        if (availableDecimals < 0)
            availableDecimals = 0;
        if (availableDecimals > decimals)
            availableDecimals = decimals;

        // If no room for decimals, skip the dot too
        if (availableDecimals == 0)
            snprintf(out, outSize, "%*ld", width, (long)value);
        else
            snprintf(out, outSize, "%*.*f", width, availableDecimals, value);
    }

    void Display::formatUptime(
        char *out,
        size_t outSize,
        uint32_t uptimeSeconds)
    {
        const uint32_t days = uptimeSeconds / 86400;
        const uint32_t hours = (uptimeSeconds % 86400) / 3600;
        const uint32_t minutes = (uptimeSeconds % 3600) / 60;
        const uint32_t seconds = uptimeSeconds % 60;

        if (days > 0)
        {
            snprintf(out, outSize, "%luд%luч",
                     (unsigned long)days,
                     (unsigned long)hours);
        }
        else if (hours > 0)
        {
            snprintf(out, outSize, "%luч%luм",
                     (unsigned long)hours,
                     (unsigned long)minutes);
        }
        else if (minutes > 0)
        {
            snprintf(out, outSize, "%luм%luс",
                     (unsigned long)minutes,
                     (unsigned long)seconds);
        }
        else
        {
            snprintf(out, outSize, "%luс",
                     (unsigned long)seconds);
        }
    }
}
