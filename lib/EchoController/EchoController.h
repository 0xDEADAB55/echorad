#pragma once

#include <Arduino.h>
#include <CG_RadSens.h>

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
        Submenu     // Submenu (currently only "Indication")
    };

    enum class MenuItemKind : uint8_t
    {
        Units,      // Toggle µSv/h <-> µR/h
        Indication, // Open submenu (sound + light)
        Observe,    // Toggle dynamic <-> static observation
        ResetDose,  // Action: reset accumulated dose
        Beacon,     // Toggle Bluetooth beacon (mock)
        Wake,       // Cycle wake-up dose presets (mock)
        Alarm,      // Cycle alarm dose presets (mock)
        Return,     // Action: return to default screen
        Sound,      // Submenu: cycle sound mode
        Light,      // Submenu: toggle light
        MenuBack    // Submenu: back to top menu
    };

    struct MenuItemDef
    {
        MenuItemKind kind;
        const char *title; // Static label part; the renderer appends the current value
    };

    class Controller
    {
    public:
        explicit Controller(CG_RadSens *radSens, BuzzerCallback buzz, BlinkCallback blink) : radSens(radSens), buzzCallback(buzz), blinkCallback(blink) {}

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

        // --- Mocked settings (values stored; hardware behaviour TODO) ---
        bool getBeaconEnabled() const;
        float getWakeThresholdSv() const; // 0 = "нет" (no wake-up)
        float getAlarmThresholdSv() const; // 0 = "нет" (no alarm)

        // --- Accumulated dose (mock seams; implement bodies later) ---
        float getAccumulatedDoseSv() const;
        uint32_t getAccumulatedSinceSeconds() const;
        void accumulateDose(float deltaHours); // Called from tick(); stub for now
        void resetAccumulatedDose();           // Really zeroes the accumulator
        void setBeaconMode(bool enabled);      // Stores flag; radio TODO
        void applyWakeUpPolicy();              // No-op stub (wake/alarm logic TODO)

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
        CG_RadSens *radSens;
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
        uint8_t submenuCursor = 0; // "Indication" submenu

        // Mocked settings
        bool beaconEnabled = false;
        uint8_t wakePresetIndex = 0; // Index into WAKE_PRESETS (0 = off)
        uint8_t alarmPresetIndex = 0; // Index into ALARM_PRESETS (0 = off)

        // Accumulated dose (mock)
        float accumulatedDoseSv = 0;
        uint32_t accumulatedSinceMs = 0;

        const MenuItemDef *currentMenu(uint8_t *count) const;
        void activateTopMenuItem();
        void activateSubmenuItem();
        void cycleWakePreset();
        void cycleAlarmPreset();

        void addBatterySample(float sample);
        static float readBatteryVoltage();
        static SoundMode nextSoundMode(SoundMode mode);

        // UI
        void updateUI();
    };

}
