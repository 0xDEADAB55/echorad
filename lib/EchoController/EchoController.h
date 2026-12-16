#pragma once

#include <echorad_platform.h> // millis() seam replacing <Arduino.h>
#include "rad_sens.h"         // Zephyr RadSens driver (src/)

namespace EchoController
{

    typedef void (*BlinkCallback)(void);
    typedef void (*BuzzerCallback)(uint32_t freq, uint32_t durationMs);
    typedef bool (*BatteryChargingCallback)(void);

    // Roentgen->Sievert factor: uSv/h = uR/h * value (1 R ~= 8.77 mSv for gamma).
    // RadSens reports intensity in uR/h (sensitivity register is Imp/uR).
    static constexpr float R_TO_SV_RATIO = 0.00877f;

    struct BatteryPoint
    {
        float voltage;
        uint8_t percent;
    };

    constexpr BatteryPoint batteryTable[] = {
        {4.15f, 100},
        {4.05f, 80},
        {3.95f, 60},
        {3.85f, 40},
        {3.78f, 20},
        {3.70f, 10},
        {3.50f, 5},
    };

    enum class SoundMode : uint8_t
    {
        NoSound,
        Beep,
        Click,
        _Count
    };

    // Logical button ids (physical buttons were repurposed in the UI redesign):
    //   K1 (was "sound")  -> Up    (menu up; on screens: cycle sound mode)
    //   K2 (was "light")  -> Down  (menu down; on screens: toggle light)
    //   K3 (was "units")  -> Select (menu / cycle value / confirm)
    //   K4 (was "mode")   -> Switch (screen switch; long press = display on/off)
    enum class ButtonId : uint8_t
    {
        Up,
        Down,
        Select,
        Switch
    };

    enum class Screen : uint8_t
    {
        Main,       // Default radiation screen
        Accumulated // Accumulated dose screen (mock)
    };

    enum class UiState : uint8_t
    {
        ScreenView, // Main or Accumulated screen
        Menu,       // Top-level menu
        Submenu     // Submenu ("Indication", "Reset" or "Dose")
    };

    enum class MenuItemKind : uint8_t
    {
        Units,      // Toggle µSv/h <-> µR/h
        Indication, // Open submenu (sound + light)
        Reset,      // Open submenu (destructive resets, two levels deep)
        DoseMenu,   // Open submenu (manual dose save)
        Observe,    // Toggle dynamic <-> static observation
        ResetDose,  // Action: reset accumulated dose
        Beacon,     // Open submenu (beacon settings)
        BeaconInterval, // Submenu: cycle beacon send interval
        BeaconUrgent,   // Submenu: toggle urgent sends
        BeaconNewId,    // Submenu: generate a new identity address
        Wake,       // Cycle wake-up dose presets (mock)
        Alarm,      // Cycle alarm dose presets (mock)
        LevelAlarm, // Cycle current-level alarm presets (µSv/h)
        AutoOff,    // Cycle auto display-off timer
        FactoryReset, // Action: wipe both persisted files, restore defaults
        SaveDose,   // Confirmed action: persist the current accumulated dose
        Return,     // Action: return to default screen
        Sound,      // Submenu: cycle sound mode
        Light,      // Submenu: toggle light
        MenuBack    // Submenu: back to top menu
    };

    enum class SubmenuId : uint8_t
    {
        Indication, // Sound + light
        Reset,      // Destructive actions (dose reset, factory reset)
        Dose,       // Manual dose save
        Beacon      // Beacon settings + identity regeneration
    };

    enum class AlarmKind : uint8_t
    {
        None,
        Level,      // Current dose rate exceeded its threshold
        Accumulated // Accumulated dose exceeded its threshold
    };

    enum class AlarmState : uint8_t
    {
        Idle,
        Ringing, // Beeping (1 s on / 1 s off), auto-stops after 1 minute
        Snoozing // Waiting before re-checking the level-alarm condition
    };

    struct MenuItemDef
    {
        MenuItemKind kind;
        const char *title; // Static label part; the renderer appends the current value
    };

    class Controller
    {
    public:
        explicit Controller(RadSens *radSens, BuzzerCallback buzz, BlinkCallback blink) : radSens(radSens), buzzCallback(buzz), blinkCallback(blink) {}

        void init();

        // tick when something happens
        void tick();

        void onGeigerPulseReceived();

        // Unified button input. Debouncing and short/long classification are
        // done in main.cpp; this method is the UI state machine.
        void onButton(ButtonId id, bool isLongPress);

        // --- UI state (read by Display) ---
        UiState getUiState() const;
        Screen getScreen() const;
        uint8_t getMenuCount() const;  // Items at the current menu level
        uint8_t getMenuCursor() const; // Cursor at the current menu level
        MenuItemKind getMenuKind(uint8_t index) const;
        const char *getMenuTitle(uint8_t index) const;

        // --- Confirmation step (read by Display) ---
        bool getConfirmPending() const;
        const char *getConfirmTitle() const; // Action being confirmed
        uint8_t getConfirmCursor() const;    // 0 = да, 1 = нет

        // --- Beacon settings (step 9: real BLE beacon) ---
        uint8_t getBeaconIntervalIndex() const; // Index into BEACON_INTERVALS
        uint32_t getBeaconIntervalMs() const;   // Current interval in ms (0 = off)
        bool getBeaconUrgent() const;
        float getWakeThresholdSv() const; // 0 = "нет" (no wake-up)
        float getAlarmThresholdSv() const; // 0 = "нет" (no alarm)

        // --- Alarm / wake state (read by Display) ---
        AlarmState getAlarmState() const;
        AlarmKind getAlarmKind() const;
        float getObservedLevelSv() const;       // static/dynamic per the observe setting
        float getLevelAlarmThresholdSv() const; // 0 = "нет" (no level alarm)
        uint32_t getLevelSnoozeSeconds() const; // 0 = off; else snooze delay
        uint8_t getAccAlarmOffMode() const;     // 0 = off, 1 = next dose value
        uint32_t getAutoOffSeconds() const;     // 0 = never
        // True while time-critical audio is scheduled (alarm/wake beeps);
        // main.cpp must not deep-sleep then.
        bool isTimingCritical() const;

        // --- Accumulated dose (mock seams; implement bodies later) ---
        float getAccumulatedDoseSv() const;
        uint32_t getAccumulatedSinceSeconds() const;
        void accumulateDose(float deltaHours); // Integrates observed rate × elapsed time
        void resetAccumulatedDose();           // Really zeroes the accumulator
        void cycleBeaconInterval();
        void toggleBeaconUrgent();
        // Consumed by main.cpp: the submenu requested a new beacon identity;
        // the beacon module regenerates it and persists the suffix.
        bool consumeRegenIdentityRequest();

        // Returns whether the UI changed between two consecutive calls to needUpdateUI() (i.e. whether the display needs to be updated)
        bool needUpdateUI();

        // Always in µSv/h
        float getDynamicRadiationLevel() const;

        // Always in µSv/h
        float getStaticRadiationLevel() const;

        SoundMode GetSoundMode() const;
        bool getIsUsingMicroSieverts() const;
        bool getIsLightOn() const;
        bool getIsModeObserveStatic() const;
        bool getIsDisplayOn() const;
        float getBatteryLevelVoltage() const;
        bool getIsBatteryCharging() const;
        uint8_t getBatteryLevelPercentage() const;
        uint32_t getUptimeSeconds() const;

    private:
        RadSens *radSens;
        BuzzerCallback buzzCallback;
        BlinkCallback blinkCallback;

        static constexpr uint32_t DISPLAY_UPDATE_PERIOD_MS = 2000;
        static constexpr uint32_t BATTERY_SAMPLE_PERIOD_MS = 10000;
        static constexpr float MS_PER_HOUR = 3600000.0f; // Milliseconds in one hour

        // VDDH recovery constants (VDDHDIV5 SAADC path; errata-212 workaround
        // in readBatteryVoltage()).
        static constexpr double ADC_SCALE_FACTOR = 2.4;
        static constexpr double ADC_FULL_SCALE = 4095.0; // 12-bit converter
        static constexpr double ADC_RANGE_VOLTS = 5.0;

        // Alarm / wake audio + timing.
        static constexpr uint32_t ALARM_RING_MS = 60000;  // Ring auto-stop
        static constexpr uint32_t ALARM_BEEP_MS = 1000;   // Alarm beep length
        static constexpr uint32_t ALARM_GAP_MS = 1000;    // Alarm silence gap
        static constexpr uint32_t WAKE_BEEP_MS = 1000;    // Wake beep length
        static constexpr uint32_t WAKE_BEEP_GAP_MS = 500; // Wake beep gap
        static constexpr uint8_t WAKE_BEEP_COUNT = 1;     // Wake beeps total
        static constexpr uint8_t SNOOZE_MODE_COUNT = 3;   // off/5m/1h/6h/12h
        static constexpr uint8_t ACC_ALARM_MODE_COUNT = 3; // off/next value

        float dynamicRadiationLevel = 0;   // Micro Sieverts per hour (µSv/h)
        float staticRadiationLevel = 0;    // Micro Sieverts per hour (µSv/h)
        bool isUsingMicroSieverts = false; // true for µSv/h, false for mR/h
        SoundMode soundMode = SoundMode::Beep;
        bool isLightOn = true;
        bool isDisplayOn = true;
        bool isModeStatic = true;
        bool needUIUpdate = false;

        uint32_t lastDisplayUpdate = 0;
        uint32_t lastBatterySample = 0;
        bool isBatteryCharging = false;

        // Geiger impulse processing
        bool isGeigerPulseReceived = false;
        uint32_t geigerPulseReceivedAtTick = 0;

        // Battery
        float averageBatteryLevelVoltage = 0; // Battery level as voltage

        static constexpr uint16_t BATTERY_SAMPLE_COUNT = 100;
        float samples[BATTERY_SAMPLE_COUNT];
        float sampleSum = 0;

        uint8_t sampleIndex = 0;
        uint8_t samplesFilled = 0;

        // UI navigation state
        UiState uiState = UiState::ScreenView;
        Screen screen = Screen::Main;
        uint8_t menuCursor = 0;    // Top menu
        uint8_t submenuCursor = 0; // Active submenu
        SubmenuId activeSubmenu = SubmenuId::Indication; // Which submenu is open

        // Explicit confirmation step for destructive submenu actions
        bool confirmPending = false;
        MenuItemKind confirmKind = MenuItemKind::ResetDose;
        const char *confirmTitle = "";
        uint8_t confirmCursor = 1; // 0 = да, 1 = нет — default: нет (safe side)

        // Beacon settings (step 9)
        uint8_t beaconIntervalIndex = 2; // Default: 10 s (index into BEACON_INTERVALS)
        bool beaconUrgent = true;
        bool regenIdentityRequest = false;
        uint8_t wakePresetIndex = 0; // Index into WAKE_PRESETS (0 = off)
        uint8_t alarmPresetIndex = 0; // Index into ALARM_PRESETS (0 = off)
        uint8_t levelPresetIndex = 0; // Index into LEVEL_ALARM_PRESETS (0 = off)
        uint8_t autoOffIndex = 0;     // Index into AUTO_OFF_SECONDS (0 = 1 m)

        // Alarm state machine
        AlarmState alarmState = AlarmState::Idle;
        AlarmKind alarmKind = AlarmKind::None;
        uint32_t ringStartMs = 0;
        uint32_t nextBeepAtMs = 0;
        uint32_t snoozeUntilMs = 0;
        uint8_t levelSnoozeIndex = 1; // Default: snooze 5 m
        uint8_t accAlarmIndex = 1;    // Default: next dose value
        bool levelAlarmOff = false;   // "off" selected for the level alarm
        bool accAlarmOff = false;     // "off" selected for the accumulated alarm
        bool wakeLatch = false;       // Wake already fired for the current threshold
        uint8_t wakeBeepsRemaining = 0;
        uint32_t nextWakeBeepAtMs = 0;
        uint32_t lastActivityMs = 0; // For the auto display-off timer
        float doseSavedSv = 0;       // Accumulated dose at last save/load (delta base)

        // Accumulated dose (mock)
        float accumulatedDoseSv = 0;
        uint32_t accumulatedSinceMs = 0;

        const MenuItemDef *currentMenu(uint8_t *count) const;
        void activateTopMenuItem();
        void activateSubmenuItem();
        void cycleWakePreset();
        void cycleAlarmPreset();
        void cycleLevelAlarmPreset();
        void cycleAutoOff();
        void bumpAccAlarmThreshold();
        // Alarm / wake engine
        void updateAudio(uint32_t now);
        void checkAlarms(uint32_t now);
        void checkAutoOff(uint32_t now);
        void startRinging(uint32_t now, AlarmKind kind);
        void onRingTimeout(uint32_t now);
        void endAlarm();
        void cycleAlarmSnooze(int dir);
        void applyAlarmSnooze();
        void fireWake(uint32_t now);
        bool alarmConditionTrue() const;

        // Settings persistence (LittleFS; saved only on menu exit)
        void loadSettings();
        void saveSettings();
        void exitMenu();
        void factoryReset();

        // Dose persistence (separate file; delta-triggered writes)
        void loadDose();
        void saveDose();

        void addBatterySample(float sample);
        static float readBatteryVoltage();
        static SoundMode nextSoundMode(SoundMode mode);

        // UI
        void updateUI();
    };

}
