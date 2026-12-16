#include <Display.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <FontTimesNR.h>
#include <FontFreeMono.h>
#include <FontBat6.h>
// Zephyr port: k_msleep replaces Arduino delay(); fabs for the float abs().
#include <zephyr/kernel.h>
#include <math.h>

namespace EchoDisplay
{
    void Display::init()
    {
        display.begin(SSD1306_SWITCHCAPVCC, OLED_I2C_ADDRESS);
        display.setFont(&TimesNRCyr6pt8b);
        display.clearDisplay();
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        drawSplash();
        display.display();
        k_msleep(SPLASH_SHOW_MS); // Show the splash screen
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

        // Only while Ringing is the alarm modal; while Snoozing the device shows
        // its normal screens (the state machine keeps running in the background).
        if (controller->getAlarmState() == EchoController::AlarmState::Ringing)
        {
            renderAlarmScreen(); // The alarm is modal: overrides screens/menu
            display.display();
            return;
        }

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
        drawIconColumn(); // Same icon column as the main screen

        display.setCursor(ACCUM_X, ACCUM_TITLE_Y);
        display.setFont(MAIN_FONT);
        display.println("НАКОПЛЕНО");

        // Dose value (mock: accumulator stays at 0 until implemented).
        const bool usingSv = controller->getIsUsingMicroSieverts();
        const float doseSv = controller->getAccumulatedDoseSv();
        const float dose = usingSv ? doseSv : doseSv / R_TO_SV_RATIO;
        char doseStr[STR_BUF];
        formatFloat(doseStr, sizeof(doseStr), dose, ACCUM_WIDTH, ACCUM_DECIMALS);
        display.setCursor(ACCUM_X, ACCUM_VALUE_Y);
        display.setFont(LARGE_FONT);
        display.print(doseStr);
        display.setFont(MAIN_FONT);
        display.print(usingSv ? "мкЗв" : "мкР");

        // Time since the last reset.
        char sinceStr[STR_BUF];
        formatUptime(sinceStr, sizeof(sinceStr), controller->getAccumulatedSinceSeconds());
        display.setCursor(ACCUM_X, ACCUM_SINCE_Y);
        display.setFont(MAIN_FONT);
        display.print("период: ");
        display.setFont(DIGIT_FONT);
        display.print(sinceStr);
    }

    void Display::renderAlarmScreen()
    {
        const bool isLevel = controller->getAlarmKind() == EchoController::AlarmKind::Level;

        display.setCursor(0, 16);
        display.setFont(LARGE_FONT);
        display.println("ТРЕВОГА");

        display.setCursor(0, 26);
        display.setFont(MAIN_FONT);
        display.println(isLevel ? "текущий уровень" : "накоплено >");

        // Value: level = observed rate (µSv/h); accumulated = dose
        // (adaptive мкЗв / мЗв, same rule as the alarm menu row).
        char valueStr[STR_BUF];
        display.setCursor(0, 45);
        display.setFont(LARGE_FONT);
        if (isLevel)
        {
            formatFloat(valueStr, sizeof(valueStr), controller->getObservedLevelSv(),
                        RATE_WIDTH_SV, RATE_DECIMALS_SV);
            display.print(valueStr);
            display.setFont(MAIN_FONT);
            display.println(" мкЗв/ч");
        }
        else
        {
            const float dose = controller->getAccumulatedDoseSv();
            if (dose >= MSIV_SCALE)
                snprintf(valueStr, sizeof(valueStr), "%ld", (long)(dose / MSIV_SCALE));
            else
                formatFloat(valueStr, sizeof(valueStr), dose, ACCUM_WIDTH, ACCUM_DECIMALS);
            display.print(valueStr);
            display.setFont(MAIN_FONT);
            display.println(dose >= MSIV_SCALE ? " мЗв" : " мкЗв");
        }

        // Snooze/off mode row: the label is built in a char array and printed
        // between "<" and ">" inside a fixed glyph width, so cycling the options
        // never shifts the row.
        char snoozeStr[32]; // 16 glyphs + UTF-8 Cyrillic headroom + NUL
        if (isLevel)
        {
            char label[32];
            const uint32_t sec = controller->getLevelSnoozeSeconds();
            if (sec == 0)
                snprintf(label, sizeof(label), "отл: выкл");
            else
            {
                char dur[8];
                formatDurationShort(dur, sizeof(dur), sec);
                snprintf(label, sizeof(label), "отл: %s", dur);
            }
            formatFixedWidthRow(snoozeStr, sizeof(snoozeStr), label, SNOOZE_ROW_WIDTH);
        }
        else
        {
            const char *label = controller->getAccAlarmOffMode() == 0 ? "выкл" : "след.ур";
            formatFixedWidthRow(snoozeStr, sizeof(snoozeStr), label, SNOOZE_ROW_WIDTH);
        }
        display.setCursor(0, 60);
        display.setFont(MAIN_FONT);
        display.println(snoozeStr);
    }

    void Display::formatDurationShort(char *out, size_t outSize, uint32_t seconds)
    {
        // Compact Russian duration: "1м", "5м", "30м", "1ч", "6ч", "12ч", "1д".
        if (seconds >= SECONDS_PER_DAY && seconds % SECONDS_PER_DAY == 0)
            snprintf(out, outSize, "%luд", (unsigned long)(seconds / SECONDS_PER_DAY));
        else if (seconds >= SECONDS_PER_HOUR && seconds % SECONDS_PER_HOUR == 0)
            snprintf(out, outSize, "%luч", (unsigned long)(seconds / SECONDS_PER_HOUR));
        else if (seconds >= SECONDS_PER_MINUTE && seconds % SECONDS_PER_MINUTE == 0)
            snprintf(out, outSize, "%luм", (unsigned long)(seconds / SECONDS_PER_MINUTE));
        else
            snprintf(out, outSize, "%lus", (unsigned long)seconds);
    }

    // Number of UTF-8 glyphs (code points); continuation bytes don't count.
    static uint8_t utf8GlyphCount(const char *s)
    {
        uint8_t n = 0;
        for (; *s != '\0'; ++s)
        {
            if (((uint8_t)*s & 0xC0) != 0x80)
                ++n;
        }
        return n;
    }

    void Display::formatFixedWidthRow(char *out, size_t outSize, const char *label, uint8_t totalWidth)
    {
        // "< label >" centred inside a fixed glyph width, so cycling options
        // never shifts the row. A label that doesn't fit is printed as-is
        // ("<label>", no padding). The output is always NUL-terminated and never
        // writes past outSize.
        if (outSize < 2)
        {
            if (outSize > 0)
                out[0] = '\0';
            return;
        }
        const int inner = (int)totalWidth - 2; // room between < and >
        const int len = utf8GlyphCount(label);
        size_t pos = 0;
        out[pos++] = '<';
        int left = 0;
        if (len < inner)
        {
            left = (inner - len + 1) / 2; // extra space goes on the left
            for (int i = 0; i < left && pos + 1 < outSize; i++)
                out[pos++] = ' ';
        }
        for (const char *p = label; *p != '\0' && pos + 1 < outSize; p++)
            out[pos++] = *p;
        if (len < inner)
        {
            const int right = inner - len - left;
            for (int i = 0; i < right && pos + 1 < outSize; i++)
                out[pos++] = ' ';
        }
        if (pos + 1 < outSize)
            out[pos++] = '>';
        out[pos] = '\0'; // pos <= outSize - 1: the guards above leave room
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

            display.setCursor(MENU_CURSOR_X, y);
            display.setFont(MAIN_FONT);
            display.print(i == cursor ? ">" : " ");
            display.setCursor(MENU_LABEL_X, y);

            const auto kind = controller->getMenuKind(i);
            if (kind == EchoController::MenuItemKind::Wake ||
                kind == EchoController::MenuItemKind::Alarm ||
                kind == EchoController::MenuItemKind::LevelAlarm)
            {
                // Wake/alarm/level-threshold: same print technique as the
                // radiation lines — title + value in digit font + explicit
                // unit in main font. Dose values are µSv (≥ 1 mSv prints as
                // мЗв); the level threshold is a rate (µSv/h).
                display.print(controller->getMenuTitle(i));
                float sv;
                const char *rateUnit = " мкЗв";
                bool adaptive = false;
                if (kind == EchoController::MenuItemKind::Wake)
                    sv = controller->getWakeThresholdSv();
                else if (kind == EchoController::MenuItemKind::Alarm)
                {
                    sv = controller->getAlarmThresholdSv();
                    adaptive = true;
                }
                else
                {
                    sv = controller->getLevelAlarmThresholdSv();
                    rateUnit = " мкЗв/ч";
                }
                if (sv <= 0.0f)
                {
                    display.print("нет");
                }
                else
                {
                    char value[MENU_VALUE_BUF];
                    const char *unit;
                    if (adaptive && sv >= MSIV_SCALE)
                    {
                        snprintf(value, sizeof(value), "%ld", (long)(sv / MSIV_SCALE));
                        unit = " мЗв";
                    }
                    else if (sv >= MENU_WHOLE_UNIT)
                    {
                        snprintf(value, sizeof(value), "%ld", (long)sv);
                        unit = rateUnit;
                    }
                    else
                    {
                        formatFloat(value, sizeof(value), sv, MENU_VALUE_WIDTH, MENU_VALUE_DECIMALS); // "0.3", "0.4"
                        unit = rateUnit;
                    }
                    display.setFont(DIGIT_FONT);
                    display.print(value);
                    display.setFont(MAIN_FONT);
                    display.print(unit);
                }
            }
            else
            {
                char label[MENU_LABEL_BUF];
                formatMenuItemLabel(label, sizeof(label), i);
                display.print(label);
            }
        }
        drawMenuButtons();
    }

    void Display::renderSubmenu()
    {
        if (controller->getConfirmPending())
        {
            renderConfirmPrompt(); // да/нет step for destructive actions
            drawMenuButtons();
            return;
        }

        const uint8_t count = controller->getMenuCount();
        const uint8_t cursor = controller->getMenuCursor();

        for (uint8_t i = 0; i < count; i++)
        {
            const int y = SUBMENU_TOP + i * SUBMENU_ROW_HEIGHT;
            char label[MENU_LABEL_BUF];
            formatMenuItemLabel(label, sizeof(label), i);

            display.setFont(MAIN_FONT);
            display.setCursor(MENU_CURSOR_X, y);
            display.print(i == cursor ? ">" : " ");
            display.setCursor(MENU_LABEL_X, y);
            display.print(label);
        }
        drawMenuButtons();
    }

    void Display::renderConfirmPrompt()
    {
        // Explicit confirmation for the destructive reset actions.
        display.setCursor(MENU_LABEL_X, 16);
        display.setFont(MAIN_FONT);
        display.println(controller->getConfirmTitle());

        display.setCursor(MENU_LABEL_X, 30);
        display.setFont(MAIN_FONT);
        display.println("выполнить?");

        display.setCursor(MENU_CURSOR_X, 44);
        display.setFont(MAIN_FONT);
        display.print(controller->getConfirmCursor() == 0 ? ">" : " ");
        display.print("да");

        display.setCursor(MENU_CURSOR_X, 54);
        display.setFont(MAIN_FONT);
        display.print(controller->getConfirmCursor() == 1 ? ">" : " ");
        display.print("нет");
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
        // Note: MenuItemKind::Wake, ::Alarm and ::LevelAlarm have no string
        // labels — renderMenu() draws them with mixed fonts (title + digit-font
        // value + explicit unit).
        case EchoController::MenuItemKind::AutoOff:
        {
            const uint32_t sec = controller->getAutoOffSeconds();
            if (sec == 0)
            {
                snprintf(buf, bufSize, "%s%s", title, "никогда");
            }
            else
            {
                char dur[8];
                formatDurationShort(dur, sizeof(dur), sec);
                snprintf(buf, bufSize, "%s%s", title, dur);
            }
            break;
        }
        case EchoController::MenuItemKind::Sound:
        {
            const char *modeName;
            switch (controller->GetSoundMode())
            {
            case EchoController::SoundMode::NoSound:
                modeName = "нет";
                break;
            case EchoController::SoundMode::Beep:
                modeName = "писк";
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
        case EchoController::MenuItemKind::BeaconInterval:
        {
            static const char *const names[] = {"выкл", "2с", "10с", "30с", "1м", "10м"};
            const uint8_t idx = controller->getBeaconIntervalIndex();
            snprintf(buf, bufSize, "%s%s", title,
                     idx < (sizeof(names) / sizeof(names[0])) ? names[idx] : "?");
            break;
        }
        case EchoController::MenuItemKind::BeaconUrgent:
            snprintf(buf, bufSize, "%s%s", title,
                     controller->getBeaconUrgent() ? "вкл" : "выкл");
            break;
        default:
            snprintf(buf, bufSize, "%s", title);
            break;
        }
    }

    void Display::drawIconColumn()
    {
        drawSound();
        drawLight();
        drawMenuIcon();
        drawModeIndicator();
    }


    void Display::drawMenuButtons()
    {
        // arrow_up
        display.drawBitmap(122, 1, image_arrow_up_bits, 5, 7, 1);
        // arrow_down
        display.drawBitmap(122, 16, image_arrow_down_bits, 5, 7, 1);
        // arrow_return
        display.drawBitmap(120, 54, image_arrow_return_bits, 7, 5, 1);
        // arrow_right
        display.drawBitmap(120, 35, image_arrow_right_bits, 7, 5, 1);
    }


    void Display::drawModeIndicator()
    {
        // Draw icon according to screen
        if (controller->getScreen() == EchoController::Screen::Main)
        {
            display.drawBitmap(ICON_COL_X, ICON_SCREEN_Y, image_mode_dyn_bits, 15, 15, 1);
        }
        else
        {
            display.drawBitmap(ICON_COL_X, ICON_SCREEN_Y, image_mode_stat_bits, 15, 15, 1);
        }
    }

    void Display::drawBatteryLevel()
    {

        const auto percentage = controller->getBatteryLevelPercentage();
        const float voltage = controller->getBatteryLevelVoltage();

        display.setCursor(BATTERY_X, BATTERY_Y);
        display.setFont(&Bat6pt7b);
        char level = '0';
        if (percentage >= BAT_LEVEL_1_PCT)
        {
            level = '1';
        }
        if (percentage >= BAT_LEVEL_2_PCT)
        {
            level = '2';
        }
        if (percentage >= BAT_LEVEL_3_PCT)
        {
            level = '3';
        }
        if (percentage >= BAT_LEVEL_4_PCT)
        {
            level = '4';
        }

        display.print(level);
        if (controller->getIsBatteryCharging())
        {
            display.drawBitmap(CHARGING_ICON_X, CHARGING_ICON_Y, image_battery_charging_bits, 6, 10, 1);
            return;
        }
        display.setFont(DIGIT_FONT);
        display.print(voltage, BATTERY_VOLT_DECIMALS);
        display.print('B');
    }

    void Display::drawRadiationLevel()
    {
        const float dynLevelSv = controller->getDynamicRadiationLevel();
        const float statLevelSv = controller->getStaticRadiationLevel();

        if (controller->getIsUsingMicroSieverts())
        {
            char dynRadiationStr[STR_BUF];
            formatFloat(dynRadiationStr, sizeof(dynRadiationStr), dynLevelSv, RATE_WIDTH_SV, RATE_DECIMALS_SV);

            char statRadiationStr[STR_BUF];
            formatFloat(statRadiationStr, sizeof(statRadiationStr), statLevelSv, RATE_WIDTH_SV, RATE_DECIMALS_SV);
            display.setCursor(RADIATION_X, RADIATION_Y);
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
            char dynRadiationStr[STR_BUF];
            formatFloat(dynRadiationStr, sizeof(dynRadiationStr), dynLevelR, RATE_WIDTH_R, RATE_DECIMALS_R);

            char statRadiationStr[STR_BUF];
            formatFloat(statRadiationStr, sizeof(statRadiationStr), statLevelR, RATE_WIDTH_R, RATE_DECIMALS_R);
            display.setCursor(RADIATION_X, RADIATION_Y);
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
        if (observedLevelSv < STATUS_T_NORM_BACKGROUND)
            status = "НОРМ.ФОН";
        else if (observedLevelSv < STATUS_T_NORM_PLUS)
            status = "НОРМ+ФОН";
        else if (observedLevelSv < STATUS_T_ELEVATED)
            status = "ПОВЫШЕН";
        else if (observedLevelSv < STATUS_T_HIGH)
            status = "ВЫСОКИЙ";
        else if (observedLevelSv < STATUS_T_DANGER)
            status = "ОПАСНОСТЬ";
        else
            status = "АВАРИЯ";

        display.setCursor(STATUS_X, STATUS_Y);
        display.setFont(LARGE_FONT);
        display.println(status);
    }

    void Display::drawSound()
    {
        auto soundMode = controller->GetSoundMode();

        switch (soundMode)
        {
        case EchoController::SoundMode::NoSound:
            display.drawBitmap(ICON_COL_X, ICON_SOUND_Y, image_volume_no_sound_bits, 18, 16, 1);
            break;

        case EchoController::SoundMode::Beep:
            display.drawBitmap(ICON_COL_X + 1, ICON_SOUND_Y, image_volume_sound_bits, 14, 15, 1);
            break;

        case EchoController::SoundMode::Click:
            display.drawBitmap(ICON_COL_X + 1, ICON_SOUND_Y, image_volume_click_bits, 13, 15, 1);
            break;

        default:
            display.drawBitmap(ICON_COL_X, ICON_SOUND_Y, image_volume_no_sound_bits, 18, 16, 1);
            break;
        }
    }

    void Display::drawLight()
    {
        // Placeholder for drawing light icon
        if (controller->getIsLightOn())
        {
            // light
            display.drawBitmap(ICON_COL_X, ICON_LIGHT_Y, image_light_bits, 16, 16, 1);
        }
        else
        {
            // no_ligth
            display.drawBitmap(ICON_COL_X + 4, ICON_LIGHT_Y + 1, image_no_ligth_bits, 8, 14, 1);
        }
    }

    void Display::drawUnits()
    {
        if (controller->getIsUsingMicroSieverts())
        {
            // mkSv/h units
            display.drawBitmap(ICON_COL_X, ICON_UNITS_Y, image_unit_bits, 15, 15, 1);
        }
        else
        {
            // mkR/H units
            display.drawBitmap(ICON_COL_X, ICON_UNITS_Y, image_no_unit_bits, 15, 15, 1);
        }
    }

    
    void Display::drawMenuIcon()
    {
            // display.drawBitmap(ICON_COL_X, ICON_UNITS_Y, image_menu_bits, 15, 15, 1); // Old style menu, just M
            display.drawBitmap(ICON_COL_X, ICON_UNITS_Y, image_menu_gear_bits, 14, 14, 1);
    }

    void Display::drawSplash()
    {
        // echo_splash
        display.drawBitmap(0, 0, image_echo_splash_bits, SCREEN_WIDTH, SCREEN_HEIGHT, 1);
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
        char uptimeStr[STR_BUF];

        formatUptime(
            uptimeStr,
            sizeof(uptimeStr),
            controller->getUptimeSeconds());
        display.setCursor(UPTIME_X, UPTIME_Y);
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
        long whole = (long)fabs(value);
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
        const uint32_t days = uptimeSeconds / SECONDS_PER_DAY;
        const uint32_t hours = (uptimeSeconds % SECONDS_PER_DAY) / SECONDS_PER_HOUR;
        const uint32_t minutes = (uptimeSeconds % SECONDS_PER_HOUR) / SECONDS_PER_MINUTE;
        const uint32_t seconds = uptimeSeconds % SECONDS_PER_MINUTE;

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
