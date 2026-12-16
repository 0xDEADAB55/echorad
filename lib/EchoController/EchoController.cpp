#include <EchoController.h>
#include <math.h>
#include <zephyr/fs/fs.h> // Step 4: littlefs persistence via the Zephyr FS API
#include <nrf.h>           // Step 5: nRF SDK registers (Zephyr-aware master header)
#include <nrf52_erratas.h> // Step 5: errata checks (nrf52_errata_212)
// Zephyr migration: <InternalFileSystem.h> (Adafruit LittleFS) is replaced by
// the Zephyr FS API over littlefs (same blob format; the filesystem is
// mounted at /lfs via the fstab entry in app.overlay). The Arduino build
// got the SDK headers via <Arduino.h>; here they are included explicitly
// (the mdk include path is added in CMakeLists.txt).

namespace EchoController
{
    namespace
    {
        // Top-level menu (11 items; scrollable, no title).
        constexpr MenuItemDef TOP_MENU[] = {
            {MenuItemKind::Units, "Единицы: "},
            {MenuItemKind::Indication, "Индикация ->"},
            {MenuItemKind::Observe, "Набл.: "},
            {MenuItemKind::Reset, "Сброс ->"},
            {MenuItemKind::DoseMenu, "Доза ->"},
            {MenuItemKind::Beacon, "Bluetooth ->"},
            {MenuItemKind::Wake, "Пробужд: "},
            {MenuItemKind::LevelAlarm, "Трев.уров "},
            {MenuItemKind::Alarm, "Трев.нак "},
            {MenuItemKind::AutoOff, "Автооткл: "},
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

        // "Reset" submenu — the destructive actions live behind two levels of
        // navigation so a stray button press can't wipe them.
        constexpr MenuItemDef RESET_MENU[] = {
            {MenuItemKind::ResetDose, "Сброс дозы"},
            {MenuItemKind::FactoryReset, "Сброс настр."},
            {MenuItemKind::MenuBack, "<- Назад"},
        };
        constexpr uint8_t RESET_MENU_COUNT = sizeof(RESET_MENU) / sizeof(RESET_MENU[0]);

        // "Dose" submenu — manual dose actions (also behind a confirmation).
        constexpr MenuItemDef DOSE_MENU[] = {
            {MenuItemKind::SaveDose, "Сохранить дозу"},
            {MenuItemKind::MenuBack, "<- Назад"},
        };
        constexpr uint8_t DOSE_MENU_COUNT = sizeof(DOSE_MENU) / sizeof(DOSE_MENU[0]);

        // "Bluetooth" submenu — beacon settings + identity regeneration.
        constexpr MenuItemDef BEACON_MENU[] = {
            {MenuItemKind::BeaconInterval, "Интервал: "},
            {MenuItemKind::BeaconUrgent, "Срочно: "},
            {MenuItemKind::BeaconNewId, "Новый ID"},
            {MenuItemKind::MenuBack, "<- Назад"},
        };
        constexpr uint8_t BEACON_MENU_COUNT = sizeof(BEACON_MENU) / sizeof(BEACON_MENU[0]);

        // Beacon send intervals (ms); 0 = off.
        constexpr uint32_t BEACON_INTERVALS[] = {0, 2000, 10000, 30000, 60000, 600000};
        constexpr uint8_t BEACON_INTERVAL_COUNT =
            sizeof(BEACON_INTERVALS) / sizeof(BEACON_INTERVALS[0]);

        // Wake-up dose presets (µSv); 0 = no wake-up / no alarm.
        constexpr float WAKE_PRESETS[] = {0.0f, 0.3f, 1.0f, 3.0f, 10.0f, 100.0f};
        constexpr uint8_t WAKE_PRESET_COUNT = sizeof(WAKE_PRESETS) / sizeof(WAKE_PRESETS[0]);

        // Alarm dose presets (µSv); 0 = no alarm. 0.44 µSv/h ≈ 50 µR/h —
        // slightly above normal background: the lowest alarm level; the rest
        // escalate to 1 mSv (rendered as мЗв).
        constexpr float ALARM_PRESETS[] = {0.0f, 0.44f, 1.0f, 10.0f, 100.0f, 1000.0f};
        constexpr uint8_t ALARM_PRESET_COUNT = sizeof(ALARM_PRESETS) / sizeof(ALARM_PRESETS[0]);

        // Current-level alarm presets (µSv/h); 0 = no level alarm.
        constexpr float LEVEL_ALARM_PRESETS[] = {0.0f,0.25f, 0.5f, 1.0f, 3.0f, 10.0f, 100.0f};
        constexpr uint8_t LEVEL_ALARM_PRESET_COUNT = sizeof(LEVEL_ALARM_PRESETS) / sizeof(LEVEL_ALARM_PRESETS[0]);

        // Snooze delays for the level alarm (seconds); index 0 = off.
        constexpr uint32_t SNOOZE_SECONDS[] = {0, 300, 3600, 21600, 43200}; // off, 5m, 1h, 6h, 12h

        // Auto display-off timer (seconds); index 0 = 1 m (default); 0 = never.
        constexpr uint32_t AUTO_OFF_SECONDS[] = {60, 300, 1800, 3600, 0}; // 1m, 5m, 30m, 1h, never
        constexpr uint8_t AUTO_OFF_COUNT = sizeof(AUTO_OFF_SECONDS) / sizeof(AUTO_OFF_SECONDS[0]);

        // Geiger pulse sound feedback (onGeigerPulseReceived).
        constexpr uint32_t BEEP_FREQ_HZ = 3000;   // Beep tone frequency
        constexpr uint32_t BEEP_DURATION_MS = 50; // Beep duration
        constexpr uint32_t CLICK_DURATION_MS = 3; // Click duration

        // Persisted settings (LittleFS file on internal flash). Written only on
        // menu exit; read at boot. Bump SETTINGS_VERSION when the blob layout
        // changes. Thresholds are stored as values (not preset indices), so
        // editing the preset lists can never scramble a saved configuration.
        // Mounted at /lfs (app.overlay fstab entry).
        constexpr char SETTINGS_PATH[] = "/lfs/echorad.cfg";
        constexpr uint32_t SETTINGS_MAGIC = 0x45434831ul; // "ECH1"
        constexpr uint8_t SETTINGS_VERSION = 3;

        struct SettingsBlob
        {
            uint32_t magic;
            uint8_t version;
            uint8_t units;   // isUsingMicroSieverts
            uint8_t sound;   // SoundMode
            uint8_t light;   // isLightOn
            uint8_t observe; // isModeStatic
            uint8_t beaconInterval; // Index into BEACON_INTERVALS
            uint8_t beaconUrgent;   // Urgent sends enabled
            float wakeSv;    // Threshold values — resolved to preset indices at load
            float levelSv;
            float alarmSv;
            uint8_t autoOffIdx;
        };

        // Index of the preset matching `sv` within a small delta (floats are
        // never compared with ==); 0 ("нет") when nothing matches. The delta is
        // just a small number
        uint8_t findPresetIndex(const float *presets, uint8_t count, float sv)
        {
            for (uint8_t i = 0; i < count; i++)
            {
                const float a = fabsf(presets[i]);
                const float b = fabsf(sv);
                if (fabs(a-b)<1e-6f) return i;
            }
            return 0;
        }

        // Persisted accumulated dose — separate file, written only when the
        // unsaved dose grows by at least DOSE_SAVE_DELTA (never at boot).
        // "Сброс дозы" forces an immediate save so the zero survives reboot.
        constexpr char DOSE_PATH[] = "/lfs/echorad.dose";
        constexpr uint32_t DOSE_MAGIC = 0x45434832ul; // "ECH2"
        constexpr uint8_t DOSE_VERSION = 1;
        constexpr float DOSE_SAVE_DELTA = 10.0f; // µSv since the last save

        struct DoseBlob
        {
            uint32_t magic;
            uint8_t version;
            float doseSv;      // Accumulated dose at save time
            uint32_t sinceSec; // Seconds since reset at save time
        };
    }

    void Controller::init()
    {
        accumulatedSinceMs = millis();
        lastActivityMs = millis();
        // Step 4: littlefs is mounted at boot via the fstab entry in
        // app.overlay (automount) — no explicit mount here (the Arduino
        // InternalFS.begin() equivalent).
        loadSettings();
        loadDose();
    }

    void Controller::tick()
    {
        uint32_t now = millis();
        updateAudio(now);
        if ((now - lastDisplayUpdate) > DISPLAY_UPDATE_PERIOD_MS)
        {
            dynamicRadiationLevel = radSens->getRadIntensyDynamic() * R_TO_SV_RATIO;
            staticRadiationLevel = radSens->getRadIntensyStatic() * R_TO_SV_RATIO;
            // Integrate over the real elapsed time (wake gaps may be sparse).
            accumulateDose((now - lastDisplayUpdate) / MS_PER_HOUR);
            // Persist only when the unsaved dose reaches the delta (no write at boot).
            if (accumulatedDoseSv - doseSavedSv >= DOSE_SAVE_DELTA)
                saveDose();
            lastDisplayUpdate = now;
            updateUI();
        }
        checkAlarms(now);
        checkAutoOff(now);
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
        lastActivityMs = millis(); // Any button resets the auto-off timer

        // Any button wakes the display (legacy behaviour).
        if (!isDisplayOn)
        {
            isDisplayOn = true;
            updateUI();
            return;
        }

        // While ringing the alarm is modal: Up/Down cycle the snooze/off mode,
        // Select applies it, Switch resets both selections to the defaults and
        // applies. While snoozing the device behaves normally — the state machine
        // keeps running and the alarm screen returns if it re-rings.
        if (alarmState == AlarmState::Ringing)
        {
            if (!isLongPress)
            {
                if (id == ButtonId::Up)
                    cycleAlarmSnooze(-1);
                else if (id == ButtonId::Down)
                    cycleAlarmSnooze(1);
                else if (id == ButtonId::Select)
                    applyAlarmSnooze();
                else if (id == ButtonId::Switch) {
                    levelSnoozeIndex = 1;
                    accAlarmIndex = 1;
                    applyAlarmSnooze();
                }

            }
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

        // Confirmation step for confirmed submenu actions: Up/Down choose
        // да/нет (default: нет), Select executes (да) or cancels (нет),
        // Switch cancels.
        if (confirmPending && uiState == UiState::Submenu)
        {
            if (id == ButtonId::Up || id == ButtonId::Down)
                confirmCursor = (confirmCursor + 1) % 2;
            else if (id == ButtonId::Select)
            {
                if (confirmCursor == 0)
                {
                    if (confirmKind == MenuItemKind::ResetDose)
                        resetAccumulatedDose();
                    else if (confirmKind == MenuItemKind::FactoryReset)
                        factoryReset();
                    else if (confirmKind == MenuItemKind::SaveDose)
                        saveDose();
                    else if (confirmKind == MenuItemKind::BeaconNewId)
                        regenIdentityRequest = true;
                }
                confirmPending = false;
            }
            else if (id == ButtonId::Switch)
                confirmPending = false; // cancel → back to the submenu
            updateUI();
            return;
        }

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
            else if (id == ButtonId::Switch)
                exitMenu(); // Switch = "back": leave the menu (saves settings)
            break;

        case UiState::Submenu:
        {
            uint8_t count = 0;
            currentMenu(&count);
            if (id == ButtonId::Up)
                submenuCursor = (submenuCursor + count - 1) % count;
            else if (id == ButtonId::Down)
                submenuCursor = (submenuCursor + 1) % count;
            else if (id == ButtonId::Select)
                activateSubmenuItem();
            else if (id == ButtonId::Switch)
                uiState = UiState::Menu; // Switch = "<- Назад" (not an exit: no save)
        }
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
            activeSubmenu = SubmenuId::Indication;
            uiState = UiState::Submenu;
            submenuCursor = 0;
            break;
        case MenuItemKind::Reset:
            activeSubmenu = SubmenuId::Reset;
            uiState = UiState::Submenu;
            submenuCursor = 0;
            confirmPending = false;
            break;
        case MenuItemKind::DoseMenu:
            activeSubmenu = SubmenuId::Dose;
            uiState = UiState::Submenu;
            submenuCursor = 0;
            confirmPending = false;
            break;
        case MenuItemKind::Observe:
            isModeStatic = !isModeStatic;
            break;
        case MenuItemKind::Beacon:
            activeSubmenu = SubmenuId::Beacon;
            uiState = UiState::Submenu;
            submenuCursor = 0;
            break;
        case MenuItemKind::Wake:
            cycleWakePreset();
            break;
        case MenuItemKind::Alarm:
            cycleAlarmPreset();
            break;
        case MenuItemKind::LevelAlarm:
            cycleLevelAlarmPreset();
            break;
        case MenuItemKind::AutoOff:
            cycleAutoOff();
            break;
        case MenuItemKind::Return:
            // Spec: "Возврат" goes to the default screen (and saves settings).
            exitMenu();
            break;
        default:
            break;
        }
    }

    void Controller::activateSubmenuItem()
    {
        uint8_t count = 0;
        const MenuItemDef *menu = currentMenu(&count);
        const MenuItemDef &item = menu[submenuCursor];
        switch (item.kind)
        {
        case MenuItemKind::Sound:
            soundMode = nextSoundMode(soundMode);
            break;
        case MenuItemKind::Light:
            isLightOn = !isLightOn;
            break;
        case MenuItemKind::BeaconInterval:
            cycleBeaconInterval();
            break;
        case MenuItemKind::BeaconUrgent:
            toggleBeaconUrgent();
            break;
        case MenuItemKind::ResetDose:
        case MenuItemKind::FactoryReset:
        case MenuItemKind::SaveDose:
        case MenuItemKind::BeaconNewId:
            // Confirmed actions require an explicit да/нет confirmation;
            // the default answer is "нет" (the safe side).
            confirmPending = true;
            confirmKind = item.kind;
            confirmTitle = item.title;
            confirmCursor = 1; // нет by default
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
        wakeLatch = false; // Re-arm: a lower threshold may already be exceeded
    }

    void Controller::cycleAlarmPreset()
    {
        alarmPresetIndex = (alarmPresetIndex + 1) % ALARM_PRESET_COUNT;
        accAlarmOff = false; // Changing the threshold re-arms the alarm
    }

    void Controller::cycleLevelAlarmPreset()
    {
        levelPresetIndex = (levelPresetIndex + 1) % LEVEL_ALARM_PRESET_COUNT;
        levelAlarmOff = false; // Changing the threshold re-arms the alarm
    }

    void Controller::cycleAutoOff()
    {
        autoOffIndex = (autoOffIndex + 1) % AUTO_OFF_COUNT;
    }

    void Controller::bumpAccAlarmThreshold()
    {
        // "Next dose value": advance to the next preset (wraps at the top).
        alarmPresetIndex = (alarmPresetIndex + 1) % ALARM_PRESET_COUNT;
        saveSettings();
    }

    void Controller::exitMenu()
    {
        // Leaving the menu ("Возврат" or Switch-back): go to the default screen
        // and persist the settings — the only place they are written.
        uiState = UiState::ScreenView;
        screen = Screen::Main;
        confirmPending = false;
        saveSettings();
    }

    void Controller::factoryReset()
    {
        // Wipe both persisted files and restore the compiled defaults in RAM
        // (maintenance/debug action; the files are NOT rewritten here).
        fs_unlink(SETTINGS_PATH);
        fs_unlink(DOSE_PATH);

        isUsingMicroSieverts = false; // member-initializer defaults
        soundMode = SoundMode::Beep;
        isLightOn = true;
        isModeStatic = true;
        beaconIntervalIndex = 2;
        beaconUrgent = true;
        wakePresetIndex = 0;
        levelPresetIndex = 0;
        alarmPresetIndex = 0;
        autoOffIndex = 0;

        accumulatedDoseSv = 0;
        doseSavedSv = 0;
        accumulatedSinceMs = millis();
        accAlarmOff = false;
        levelAlarmOff = false;
        wakeLatch = false;
        levelSnoozeIndex = 1;
        accAlarmIndex = 1;
        alarmState = AlarmState::Idle;
        alarmKind = AlarmKind::None;
        updateUI();
    }

    // --- Settings persistence (LittleFS; saved only on menu exit) ---

    void Controller::loadSettings()
    {
        struct fs_dirent entry;
        if (fs_stat(SETTINGS_PATH, &entry) != 0)
            return; // First boot: keep the compiled defaults

        struct fs_file_t file;
        fs_file_t_init(&file);
        if (fs_open(&file, SETTINGS_PATH, FS_O_READ) != 0)
            return;

        SettingsBlob blob;
        const int got = fs_read(&file, &blob, sizeof(blob));
        fs_close(&file);
        if (got != (int)sizeof(blob) || blob.magic != SETTINGS_MAGIC ||
            blob.version != SETTINGS_VERSION)
            return; // Corrupt or incompatible file: keep defaults

        isUsingMicroSieverts = blob.units != 0;
        if (blob.sound < (uint8_t)SoundMode::_Count)
            soundMode = (SoundMode)blob.sound;
        isLightOn = blob.light != 0;
        isModeStatic = blob.observe != 0;
        if (blob.beaconInterval < BEACON_INTERVAL_COUNT)
            beaconIntervalIndex = blob.beaconInterval;
        beaconUrgent = blob.beaconUrgent != 0;
        // Thresholds arrive as values; resolve them against the current preset
        // lists. A value no longer listed (preset removed) falls back to 0.
        wakePresetIndex = findPresetIndex(WAKE_PRESETS, WAKE_PRESET_COUNT, blob.wakeSv);
        levelPresetIndex = findPresetIndex(LEVEL_ALARM_PRESETS, LEVEL_ALARM_PRESET_COUNT, blob.levelSv);
        alarmPresetIndex = findPresetIndex(ALARM_PRESETS, ALARM_PRESET_COUNT, blob.alarmSv);
        if (blob.autoOffIdx < AUTO_OFF_COUNT)
            autoOffIndex = blob.autoOffIdx;
    }

    void Controller::saveSettings()
    {
        SettingsBlob blob = {
            SETTINGS_MAGIC, SETTINGS_VERSION,
            (uint8_t)(isUsingMicroSieverts ? 1 : 0), (uint8_t)soundMode,
            (uint8_t)(isLightOn ? 1 : 0), (uint8_t)(isModeStatic ? 1 : 0),
            (uint8_t)beaconIntervalIndex,
            (uint8_t)(beaconUrgent ? 1 : 0),
            getWakeThresholdSv(), getLevelAlarmThresholdSv(), getAlarmThresholdSv(),
            autoOffIndex};

        struct fs_file_t file;
        fs_file_t_init(&file);
        // FS_O_TRUNC rewrites the file on every save (the Arduino code did
        // seek(0)+truncate(0) after FILE_O_WRITE opened at END).
        if (fs_open(&file, SETTINGS_PATH, FS_O_WRITE | FS_O_CREATE | FS_O_TRUNC) != 0)
            return;
        fs_write(&file, (const uint8_t *)&blob, sizeof(blob));
        fs_close(&file);
    }

    // --- Dose persistence (separate file; delta-triggered) ---

    void Controller::loadDose()
    {
        struct fs_dirent entry;
        if (fs_stat(DOSE_PATH, &entry) != 0)
            return; // First boot: start from zero

        struct fs_file_t file;
        fs_file_t_init(&file);
        if (fs_open(&file, DOSE_PATH, FS_O_READ) != 0)
            return;

        DoseBlob blob;
        const int got = fs_read(&file, &blob, sizeof(blob));
        fs_close(&file);
        if (got != (int)sizeof(blob) || blob.magic != DOSE_MAGIC ||
            blob.version != DOSE_VERSION)
            return; // Corrupt or incompatible: start from zero

        accumulatedDoseSv = blob.doseSv;
        doseSavedSv = blob.doseSv;
        // Restore the "since reset" clock. millis() wraps at ~49.7 days, so clamp
        // the stored value to keep the difference arithmetic valid.
        const uint32_t sinceMs =
            blob.sinceSec > 4294967ul ? 4294967000ul : blob.sinceSec * 1000;
        accumulatedSinceMs = millis() - sinceMs;
    }

    void Controller::saveDose()
    {
        DoseBlob blob = {
            DOSE_MAGIC, DOSE_VERSION, accumulatedDoseSv,
            (uint32_t)((millis() - accumulatedSinceMs) / 1000)};

        struct fs_file_t file;
        fs_file_t_init(&file);
        if (fs_open(&file, DOSE_PATH, FS_O_WRITE | FS_O_CREATE | FS_O_TRUNC) != 0)
            return;
        fs_write(&file, (const uint8_t *)&blob, sizeof(blob));
        fs_close(&file);
        doseSavedSv = accumulatedDoseSv;
    }

    // --- Alarm / wake engine ---

    void Controller::updateAudio(uint32_t now)
    {
        if (alarmState == AlarmState::Ringing && now >= nextBeepAtMs)
        {
            // 1 s beep, 1 s silence, until the ring timeout (checkAlarms).
            buzzCallback(BEEP_FREQ_HZ, ALARM_BEEP_MS);
            nextBeepAtMs = now + ALARM_BEEP_MS + ALARM_GAP_MS;
        }
        if (wakeBeepsRemaining > 0 && now >= nextWakeBeepAtMs)
        {
            // Wake sequence: three 1 s beeps with short gaps.
            buzzCallback(BEEP_FREQ_HZ, WAKE_BEEP_MS);
            wakeBeepsRemaining--;
            nextWakeBeepAtMs = now + WAKE_BEEP_MS + WAKE_BEEP_GAP_MS;
        }
    }

    void Controller::checkAlarms(uint32_t now)
    {
        // Alarms and wake are deferred while the user is actively in a menu
        // (display on): they fire after the menu exit — which saves the settings
        // first. With the display off they still fire; the user must not sleep
        // through a real event.
        const bool deferAlarm = (uiState != UiState::ScreenView) && isDisplayOn;

        // Wake-up: accumulated dose reached the (non-zero) threshold once.
        const float wake = getWakeThresholdSv();
        if (wake > 0.0f && accumulatedDoseSv >= wake && !wakeLatch && !deferAlarm)
        {
            wakeLatch = true;
            fireWake(now);
        }

        if (alarmState != AlarmState::Idle)
        {
            if (alarmState == AlarmState::Ringing)
            {
                if (now - ringStartMs >= ALARM_RING_MS)
                    onRingTimeout(now);
            }
            else if (now >= snoozeUntilMs) // Snoozing
            {
                if (alarmConditionTrue())
                    startRinging(now, alarmKind);
                else
                    endAlarm();
            }
            return;
        }

        // Level alarm: observed rate crossed the threshold.
        const float levelThreshold = getLevelAlarmThresholdSv();
        if (levelThreshold > 0.0f && !levelAlarmOff && !deferAlarm &&
            getObservedLevelSv() >= levelThreshold)
        {
            startRinging(now, AlarmKind::Level);
            return;
        }

        // Accumulated alarm: dose crossed the threshold.
        const float accThreshold = getAlarmThresholdSv();
        if (accThreshold > 0.0f && !accAlarmOff && !deferAlarm &&
            accumulatedDoseSv >= accThreshold)
        {
            startRinging(now, AlarmKind::Accumulated);
        }
    }

    bool Controller::alarmConditionTrue() const
    {
        if (alarmKind == AlarmKind::Level)
            return getLevelAlarmThresholdSv() > 0.0f &&
                   getObservedLevelSv() >= getLevelAlarmThresholdSv();
        if (alarmKind == AlarmKind::Accumulated)
            return getAlarmThresholdSv() > 0.0f &&
                   accumulatedDoseSv >= getAlarmThresholdSv();
        return false;
    }

    void Controller::onRingTimeout(uint32_t now)
    {
        if (alarmKind == AlarmKind::Level)
        {
            if (levelSnoozeIndex == 0)
            {
                levelAlarmOff = true; // "off": suppress until the threshold changes
                endAlarm();
            }
            else
            {
                snoozeUntilMs = now + SNOOZE_SECONDS[levelSnoozeIndex] * 1000;
                alarmState = AlarmState::Snoozing;
                updateUI();
            }
        }
        else // Accumulated
        {
            if (accAlarmIndex == 0)
            {
                accAlarmOff = true; // "off": suppress until reset/threshold change
                endAlarm();
            }
            else
            {
                // "Next dose value": raise the threshold; checkAlarms re-evaluates.
                bumpAccAlarmThreshold();
                endAlarm();
            }
        }
    }

    void Controller::startRinging(uint32_t now, AlarmKind kind)
    {
        alarmKind = kind;
        alarmState = AlarmState::Ringing;
        ringStartMs = now;
        nextBeepAtMs = now; // Beep immediately
        // Fresh snooze selection per cycle (defaults: 5 m / next value).
        levelSnoozeIndex = 1;
        accAlarmIndex = 1;
        isDisplayOn = true; // Wake the display
        updateUI();
    }

    void Controller::endAlarm()
    {
        alarmState = AlarmState::Idle;
        alarmKind = AlarmKind::None;
        updateUI();
    }

    void Controller::cycleAlarmSnooze(int dir)
    {
        if (alarmKind == AlarmKind::Level)
        {
            levelSnoozeIndex =
                (levelSnoozeIndex + dir + SNOOZE_MODE_COUNT) % SNOOZE_MODE_COUNT;
            if (alarmState == AlarmState::Snoozing)
            {
                // While snoozing the new selection applies right away.
                if (levelSnoozeIndex == 0)
                {
                    levelAlarmOff = true;
                    endAlarm();
                }
                else
                {
                    snoozeUntilMs = millis() + SNOOZE_SECONDS[levelSnoozeIndex] * 1000;
                }
            }
            // While Ringing the selection is applied by Select — or, if the
            // user never presses it, by the ring timeout (checkAlarms).
        }
        else
        {
            accAlarmIndex =
                (accAlarmIndex + dir + ACC_ALARM_MODE_COUNT) % ACC_ALARM_MODE_COUNT;
        }
    }

    void Controller::applyAlarmSnooze()
    {
        const uint32_t now = millis();
        if (alarmKind == AlarmKind::Level)
        {
            if (levelSnoozeIndex == 0)
            {
                levelAlarmOff = true; // "off": suppress until the threshold changes
                endAlarm();
            }
            else if (alarmState == AlarmState::Ringing)
            {
                // Stop ringing now; re-check after the selected delay.
                snoozeUntilMs = now + SNOOZE_SECONDS[levelSnoozeIndex] * 1000;
                alarmState = AlarmState::Snoozing;
                updateUI();
            }
            else // Snoozing: re-time with the current selection.
            {
                snoozeUntilMs = now + SNOOZE_SECONDS[levelSnoozeIndex] * 1000;
                updateUI();
            }
        }
        else
        {
            if (accAlarmIndex == 0)
            {
                accAlarmOff = true; // "off": suppress until reset/threshold change
                endAlarm();
            }
            else
            {
                // "Next dose value": raise the threshold now and stop ringing.
                bumpAccAlarmThreshold();
                endAlarm();
            }
        }
    }

    void Controller::fireWake(uint32_t now)
    {
        isDisplayOn = true;
        wakeBeepsRemaining = WAKE_BEEP_COUNT;
        nextWakeBeepAtMs = now;
        updateUI();
    }

    void Controller::checkAutoOff(uint32_t now)
    {
        if (!isDisplayOn || alarmState == AlarmState::Ringing)
            return; // The alarm keeps the display on
        const uint32_t timeoutMs = AUTO_OFF_SECONDS[autoOffIndex] * 1000;
        if (timeoutMs == 0 || now - lastActivityMs < timeoutMs)
            return; // Never, or still active
        isDisplayOn = false;
        updateUI();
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
            if (activeSubmenu == SubmenuId::Reset)
            {
                *count = RESET_MENU_COUNT;
                return RESET_MENU;
            }
            if (activeSubmenu == SubmenuId::Dose)
            {
                *count = DOSE_MENU_COUNT;
                return DOSE_MENU;
            }
            if (activeSubmenu == SubmenuId::Beacon)
            {
                *count = BEACON_MENU_COUNT;
                return BEACON_MENU;
            }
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

    bool Controller::getConfirmPending() const
    {
        return confirmPending;
    }

    const char *Controller::getConfirmTitle() const
    {
        return confirmTitle;
    }

    uint8_t Controller::getConfirmCursor() const
    {
        return confirmCursor;
    }

    // --- Mocked settings ---

    uint8_t Controller::getBeaconIntervalIndex() const
    {
        return beaconIntervalIndex;
    }

    uint32_t Controller::getBeaconIntervalMs() const
    {
        return BEACON_INTERVALS[beaconIntervalIndex];
    }

    bool Controller::getBeaconUrgent() const
    {
        return beaconUrgent;
    }

    void Controller::cycleBeaconInterval()
    {
        beaconIntervalIndex = (beaconIntervalIndex + 1) % BEACON_INTERVAL_COUNT;
    }

    void Controller::toggleBeaconUrgent()
    {
        beaconUrgent = !beaconUrgent;
    }

    bool Controller::consumeRegenIdentityRequest()
    {
        bool req = regenIdentityRequest;
        regenIdentityRequest = false;
        return req;
    }

    float Controller::getWakeThresholdSv() const
    {
        return WAKE_PRESETS[wakePresetIndex];
    }

    float Controller::getAlarmThresholdSv() const
    {
        return ALARM_PRESETS[alarmPresetIndex];
    }

    AlarmState Controller::getAlarmState() const
    {
        return alarmState;
    }

    AlarmKind Controller::getAlarmKind() const
    {
        return alarmKind;
    }

    float Controller::getObservedLevelSv() const
    {
        return isModeStatic ? staticRadiationLevel : dynamicRadiationLevel;
    }

    float Controller::getLevelAlarmThresholdSv() const
    {
        return LEVEL_ALARM_PRESETS[levelPresetIndex];
    }

    uint32_t Controller::getLevelSnoozeSeconds() const
    {
        return SNOOZE_SECONDS[levelSnoozeIndex];
    }

    uint8_t Controller::getAccAlarmOffMode() const
    {
        return accAlarmIndex;
    }

    uint32_t Controller::getAutoOffSeconds() const
    {
        return AUTO_OFF_SECONDS[autoOffIndex];
    }

    bool Controller::isTimingCritical() const
    {
        return alarmState == AlarmState::Ringing || wakeBeepsRemaining > 0;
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
        // Dose always integrates the dynamic (short-window) rate: windowed-rate
    // integration tiles time, so the integral equals total counts x
    // conversion and stays unbiased across exposure transitions. The static
    // average's sliding-window lag would undercount onset and credit dose
    // after leaving. The observe toggle therefore only drives the displayed
    // value and zone bands, not the accumulator.
    accumulatedDoseSv += dynamicRadiationLevel * deltaHours;
    }

    void Controller::resetAccumulatedDose()
    {
        accumulatedDoseSv = 0;
        accumulatedSinceMs = millis();
        accAlarmOff = false; // Reset re-arms the accumulated alarm
        wakeLatch = false;   // ... and the wake-up latch
        saveDose();          // Force: the zero must survive a power cycle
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
