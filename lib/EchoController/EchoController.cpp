#include <EchoController.h>
#include <math.h>
#include <nrf52_erratas.h>

namespace EchoController
{
    namespace
    {
        // Top-level menu (8 items; rendered as 8 rows of 8 px, no title).
        constexpr MenuItemDef TOP_MENU[] = {
            {MenuItemKind::Units, "Единицы: "},
            {MenuItemKind::Indication, "Индикация"},
            {MenuItemKind::Observe, "Набл.: "},
            {MenuItemKind::ResetDose, "Сброс дозы"},
            {MenuItemKind::Beacon, "Bluetooth: "},
            {MenuItemKind::Wake, "Пробужд: "},
            {MenuItemKind::Alarm, "Сигнал: "},
            {MenuItemKind::Return, "Возврат"},
        };
        constexpr uint8_t TOP_MENU_COUNT = sizeof(TOP_MENU) / sizeof(TOP_MENU[0]);

        // "Indication" submenu.
        constexpr MenuItemDef INDICATION_MENU[] = {
            {MenuItemKind::Sound, "Звук: "},
            {MenuItemKind::Light, "Свет: "},
            {MenuItemKind::MenuBack, "<- Назад"},
        };
        constexpr uint8_t INDICATION_MENU_COUNT = sizeof(INDICATION_MENU) / sizeof(INDICATION_MENU[0]);

        // Wake-up dose presets (µSv); 0 = no wake-up / no alarm.
        constexpr float WAKE_PRESETS[] = {0.0f, 0.3f, 1.0f, 3.0f, 10.0f, 100.0f};
        constexpr uint8_t WAKE_PRESET_COUNT = sizeof(WAKE_PRESETS) / sizeof(WAKE_PRESETS[0]);

        // Alarm dose presets (µSv); 0 = no alarm. 0.44 µSv/h ≈ 50 µR/h —
        // slightly above normal background: the lowest alarm level; the rest
        // escalate to 1 mSv (rendered as мЗв).
        constexpr float ALARM_PRESETS[] = {0.0f, 0.44f, 1.0f, 10.0f, 100.0f, 1000.0f};
        constexpr uint8_t ALARM_PRESET_COUNT = sizeof(ALARM_PRESETS) / sizeof(ALARM_PRESETS[0]);

        // Geiger pulse sound feedback (onGeigerPulseReceived).
        constexpr uint32_t BEEP_FREQ_HZ = 3000;   // Beep tone frequency
        constexpr uint32_t BEEP_DURATION_MS = 50; // Beep duration
        constexpr uint32_t CLICK_DURATION_MS = 3; // Click duration
    }

    void Controller::init()
    {
        accumulatedSinceMs = millis();
    }

    void Controller::tick()
    {
        uint32_t now = millis();
        if ((now - lastDisplayUpdate) > DISPLAY_UPDATE_PERIOD_MS)
        {
            dynamicRadiationLevel = radSens->getRadIntensyDynamic() * R_TO_SV_RATIO;
            staticRadiationLevel = radSens->getRadIntensyStatic() * R_TO_SV_RATIO;
            accumulateDose(DISPLAY_UPDATE_PERIOD_MS / MS_PER_HOUR); // Mock seam
            lastDisplayUpdate = now;
            updateUI();
        }
        if ((now - lastBatterySample) > BATTERY_SAMPLE_PERIOD_MS)
        {

            float batteryVoltage = readBatteryVoltage();
            isBatteryCharging = NRF_POWER->USBREGSTATUS &
                                POWER_USBREGSTATUS_VBUSDETECT_Msk;
            addBatterySample(batteryVoltage);
            lastBatterySample = now;
        }
    }

    bool Controller::needUpdateUI()
    {
        auto needUpdate = this->needUIUpdate;
        needUIUpdate = false;
        return needUpdate;
    }

    void Controller::updateUI()
    {
        needUIUpdate = true;
    }

    void Controller::onButton(ButtonId id, bool isLongPress)
    {
        // Any button wakes the display (legacy behaviour).
        if (!isDisplayOn)
        {
            isDisplayOn = true;
            updateUI();
            return;
        }

        // Long press is meaningful only for the Switch button: display on/off.
        if (id == ButtonId::Switch && isLongPress)
        {
            isDisplayOn = false;
            updateUI();
            return;
        }

        if (isLongPress)
            return;

        switch (uiState)
        {
        case UiState::ScreenView:
            if (id == ButtonId::Select)
            {
                uiState = UiState::Menu;
                menuCursor = 0;
            }
            else if (id == ButtonId::Switch)
            {
                screen = (screen == Screen::Main) ? Screen::Accumulated : Screen::Main;
            }
            else if (id == ButtonId::Up)
            {
                // Restored legacy function: cycle sound mode.
                soundMode = nextSoundMode(soundMode);
            }
            else if (id == ButtonId::Down)
            {
                // Restored legacy function: toggle light.
                isLightOn = !isLightOn;
            }
            break;

        case UiState::Menu:
            if (id == ButtonId::Up)
                menuCursor = (menuCursor + TOP_MENU_COUNT - 1) % TOP_MENU_COUNT;
            else if (id == ButtonId::Down)
                menuCursor = (menuCursor + 1) % TOP_MENU_COUNT;
            else if (id == ButtonId::Select)
                activateTopMenuItem();
            break;

        case UiState::Submenu:
            if (id == ButtonId::Up)
                submenuCursor = (submenuCursor + INDICATION_MENU_COUNT - 1) % INDICATION_MENU_COUNT;
            else if (id == ButtonId::Down)
                submenuCursor = (submenuCursor + 1) % INDICATION_MENU_COUNT;
            else if (id == ButtonId::Select)
                activateSubmenuItem();
            break;
        }

        updateUI();
    }

    void Controller::activateTopMenuItem()
    {
        const MenuItemDef &item = TOP_MENU[menuCursor];
        switch (item.kind)
        {
        case MenuItemKind::Units:
            isUsingMicroSieverts = !isUsingMicroSieverts;
            break;
        case MenuItemKind::Indication:
            uiState = UiState::Submenu;
            submenuCursor = 0;
            break;
        case MenuItemKind::Observe:
            isModeStatic = !isModeStatic;
            break;
        case MenuItemKind::ResetDose:
            resetAccumulatedDose();
            break;
        case MenuItemKind::Beacon:
            setBeaconMode(!beaconEnabled);
            break;
        case MenuItemKind::Wake:
            cycleWakePreset();
            break;
        case MenuItemKind::Alarm:
            cycleAlarmPreset();
            break;
        case MenuItemKind::Return:
            // Spec: "Возврат" goes to the default screen.
            uiState = UiState::ScreenView;
            screen = Screen::Main;
            break;
        default:
            break;
        }
    }

    void Controller::activateSubmenuItem()
    {
        const MenuItemDef &item = INDICATION_MENU[submenuCursor];
        switch (item.kind)
        {
        case MenuItemKind::Sound:
            soundMode = nextSoundMode(soundMode);
            break;
        case MenuItemKind::Light:
            isLightOn = !isLightOn;
            break;
        case MenuItemKind::MenuBack:
            uiState = UiState::Menu;
            break;
        default:
            break;
        }
    }

    void Controller::cycleWakePreset()
    {
        wakePresetIndex = (wakePresetIndex + 1) % WAKE_PRESET_COUNT;
        applyWakeUpPolicy();
    }

    void Controller::cycleAlarmPreset()
    {
        alarmPresetIndex = (alarmPresetIndex + 1) % ALARM_PRESET_COUNT;
        // TODO: trigger the alarm (sound/blink) once the dose reaches this threshold.
    }

    // --- UI state accessors ---

    UiState Controller::getUiState() const
    {
        return uiState;
    }

    Screen Controller::getScreen() const
    {
        return screen;
    }

    const MenuItemDef *Controller::currentMenu(uint8_t *count) const
    {
        if (uiState == UiState::Submenu)
        {
            *count = INDICATION_MENU_COUNT;
            return INDICATION_MENU;
        }
        *count = TOP_MENU_COUNT;
        return TOP_MENU;
    }

    uint8_t Controller::getMenuCount() const
    {
        uint8_t count = 0;
        currentMenu(&count);
        return count;
    }

    uint8_t Controller::getMenuCursor() const
    {
        return uiState == UiState::Submenu ? submenuCursor : menuCursor;
    }

    MenuItemKind Controller::getMenuKind(uint8_t index) const
    {
        uint8_t count = 0;
        const MenuItemDef *menu = currentMenu(&count);
        return index < count ? menu[index].kind : MenuItemKind::Return;
    }

    const char *Controller::getMenuTitle(uint8_t index) const
    {
        uint8_t count = 0;
        const MenuItemDef *menu = currentMenu(&count);
        return index < count ? menu[index].title : "";
    }

    // --- Mocked settings ---

    bool Controller::getBeaconEnabled() const
    {
        return beaconEnabled;
    }

    float Controller::getWakeThresholdSv() const
    {
        return WAKE_PRESETS[wakePresetIndex];
    }

    float Controller::getAlarmThresholdSv() const
    {
        return ALARM_PRESETS[alarmPresetIndex];
    }

    void Controller::setBeaconMode(bool enabled)
    {
        beaconEnabled = enabled;
        // TODO: enable/disable BLE beacon (mock for now)
    }

    void Controller::applyWakeUpPolicy()
    {
        // TODO: when accumulated dose >= getWakeThresholdSv() (if non-zero),
        // wake the display and trigger the alarm at alarmIntensity.
    }

    // --- Accumulated dose (mock) ---

    float Controller::getAccumulatedDoseSv() const
    {
        return accumulatedDoseSv;
    }

    uint32_t Controller::getAccumulatedSinceSeconds() const
    {
        return (millis() - accumulatedSinceMs) / 1000;
    }

    void Controller::accumulateDose(float deltaHours)
    {
        // TODO: integrate the observed dose rate into accumulatedDoseSv.
        (void)deltaHours;
    }

    void Controller::resetAccumulatedDose()
    {
        accumulatedDoseSv = 0;
        accumulatedSinceMs = millis();
    }

    float Controller::getBatteryLevelVoltage() const
    {
        return averageBatteryLevelVoltage;
    }

    bool Controller::getIsBatteryCharging() const
    {
        return isBatteryCharging;
    }

    bool Controller::getIsUsingMicroSieverts() const
    {
        return isUsingMicroSieverts;
    }

    bool Controller::getIsLightOn() const
    {
        return isLightOn;
    }

    bool Controller::getIsDisplayOn() const
    {
        return isDisplayOn;
    }

    uint8_t Controller::getBatteryLevelPercentage() const
    {

        constexpr size_t count = sizeof(batteryTable) / sizeof(batteryTable[0]);
        float voltage = averageBatteryLevelVoltage;
        if (voltage >= batteryTable[0].voltage)
            return 100;

        if (voltage < batteryTable[count - 1].voltage)
            return 0;

        for (size_t i = 0; i < count - 1; ++i)
        {
            const auto &high = batteryTable[i];
            const auto &low = batteryTable[i + 1];

            if (voltage >= low.voltage)
            {
                float t = (voltage - low.voltage) /
                          (high.voltage - low.voltage);

                return static_cast<uint8_t>(
                    low.percent +
                    t * (high.percent - low.percent) +
                    0.5f);
            }
        }

        return 0;
    }

    SoundMode Controller::GetSoundMode() const
    {
        return soundMode;
    }

    float Controller::getDynamicRadiationLevel() const
    {
        return dynamicRadiationLevel;
    }

    float Controller::getStaticRadiationLevel() const
    {
        return Controller::staticRadiationLevel;
    }

    bool Controller::getIsModeObserveStatic() const
    {
        return isModeStatic;
    }

    void Controller::onGeigerPulseReceived()
    {
        switch (soundMode)
        {
        case SoundMode::NoSound:
            break;

        case SoundMode::Beep:
            buzzCallback(BEEP_FREQ_HZ, BEEP_DURATION_MS);
            break;

        case SoundMode::Click:
            buzzCallback(BEEP_FREQ_HZ, CLICK_DURATION_MS);
            break;

        default:
            break;
        }
        if (isLightOn)
            blinkCallback();
    }

    SoundMode Controller::nextSoundMode(SoundMode mode)
    {
        auto value = static_cast<uint8_t>(mode);

        value++;
        if (value >= static_cast<uint8_t>(SoundMode::_Count))
        {
            value = 0;
        }

        return static_cast<SoundMode>(value);
    }

    void Controller::addBatterySample(float voltage)
    {
        if (isBatteryCharging)
        {
            averageBatteryLevelVoltage = voltage;
            samplesFilled = 0;
            sampleSum = 0;
            sampleIndex = 0;
            return;
        }
        if (samplesFilled < BATTERY_SAMPLE_COUNT)
        {
            samples[sampleIndex] = voltage;
            sampleSum += voltage;
            samplesFilled++;
        }
        else
        {
            sampleSum -= samples[sampleIndex];
            samples[sampleIndex] = voltage;
            sampleSum += voltage;
        }

        sampleIndex++;
        if (sampleIndex >= BATTERY_SAMPLE_COUNT)
        {
            sampleIndex = 0;
        }
        averageBatteryLevelVoltage = sampleSum / samplesFilled;
    }

    uint32_t Controller::getUptimeSeconds() const
    {
        return millis() / 1000;
    }

    float Controller::readBatteryVoltage()
    {

        // The volatile keyword is a type qualifier in C/C++ that tells the compiler a variable's value might change in ways that the compiler cannot detect from the code alone.
        // Essentially, it says: "Don't optimize access to this variable because its value might change unexpectedly."
        volatile uint32_t raw_value = 0;
        // Configure SAADC
        NRF_SAADC->ENABLE = 1;
        NRF_SAADC->RESOLUTION = SAADC_RESOLUTION_VAL_12bit;

        NRF_SAADC->CH[0].CONFIG =
            (SAADC_CH_CONFIG_GAIN_Gain1_4 << SAADC_CH_CONFIG_GAIN_Pos) |
            (SAADC_CH_CONFIG_MODE_SE << SAADC_CH_CONFIG_MODE_Pos) |
            (SAADC_CH_CONFIG_REFSEL_Internal << SAADC_CH_CONFIG_REFSEL_Pos);

        NRF_SAADC->CH[0].PSELP = SAADC_CH_PSELP_PSELP_VDDHDIV5;
        NRF_SAADC->CH[0].PSELN = SAADC_CH_PSELN_PSELN_NC;

        // Sample
        NRF_SAADC->RESULT.PTR = (uint32_t)&raw_value;
        NRF_SAADC->RESULT.MAXCNT = 1;
        NRF_SAADC->TASKS_START = 1;
        while (!NRF_SAADC->EVENTS_STARTED)
            ;
        NRF_SAADC->EVENTS_STARTED = 0;
        NRF_SAADC->TASKS_SAMPLE = 1;
        while (!NRF_SAADC->EVENTS_END)
            ;

        NRF_SAADC->EVENTS_END = 0;
        NRF_SAADC->TASKS_STOP = 1;
        while (!NRF_SAADC->EVENTS_STOPPED)
            ;
        NRF_SAADC->EVENTS_STOPPED = 0;

        // Errata 212 workaround
        // https://github.com/NordicPlayground/nRF52-ADC-examples/blob/master/nrfx_saadc_simple_low_power_app_timer_multichannel_oversample/main.c
        if (nrf52_errata_212())
        {
            volatile uint32_t temp1 = *(volatile uint32_t *)0x40007640ul;
            volatile uint32_t temp2 = *(volatile uint32_t *)0x40007644ul;
            volatile uint32_t temp3 = *(volatile uint32_t *)0x40007648ul;
            *(volatile uint32_t *)0x40007FFCul = 0ul;
            *(volatile uint32_t *)0x40007FFCul;
            *(volatile uint32_t *)0x40007FFCul = 1ul;
            *(volatile uint32_t *)0x40007640ul = temp1;
            *(volatile uint32_t *)0x40007644ul = temp2;
            *(volatile uint32_t *)0x40007648ul = temp3;
        }

        NRF_SAADC->ENABLE = 0;

        // Force explicit double-precision calculations
        double raw_double = (double)raw_value;
        double step1 = raw_double * ADC_SCALE_FACTOR;
        double step2 = step1 / ADC_FULL_SCALE;
        double vddh = ADC_RANGE_VOLTS * step2;

        return (float)vddh;
    }
}
