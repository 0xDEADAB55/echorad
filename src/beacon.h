#pragma once

#include <stdbool.h>
#include <stdint.h>

// Payload values for one beacon transmission (read from the Controller
// every tick; converted to integer bytes at send time).
struct BeaconData
{
    float dynamicSvH;    // dynamic dose rate, µSv/h
    float staticSvH;     // static dose rate, µSv/h
    float accumulatedSv; // accumulated dose, Sv
    float batteryV;      // battery voltage, V
    bool charging;       // USB bus connected
};

// BLE beacon: when enabled it sends a short advertisement burst every
// intervalMs (2 s .. 10 min), then stays quiet until the next interval —
// repeated indefinitely, not continuous advertising (BLE caps a continuous
// advertise interval at 10.24 s, and bursts keep the radio quiet between
// sends). Each burst is ~3-4 packets 100 ms apart so all three advertising
// channels get covered.
//
// With urgentEnabled, a burst also fires immediately when the dynamic rate
// deviates from the static rate by more than 2x in either direction
// (dyn > 2*stat || dyn < stat/2), but at most once every 2 s. Inert while
// intervalMs == 0 (beacon off).
//
// Advertisement payload (manufacturer-specific data):
//   [0..1]  company ID 0xEC80 (LE)     [2]    format version (1)
//   [3..6]   dynamic in 0.01 µSv/h (uint32 LE)
//   [7..10]  static in 0.01 µSv/h (uint32 LE)
//   [11..14] dose µSv (uint32 LE)      [15]   battery: 255 = USB connected,
//                                              else round(V * 50)
//
// The device advertises under the fixed identity address EC:80:5A:D1:00:00,
// so scanners see one stable ECHORAD instead of a new random address per
// advertising session.
class Beacon
{
public:
    static constexpr uint8_t PAYLOAD_VERSION = 1;

    // Enables the Bluetooth host (asynchronous; the first burst waits until
    // it is ready). Call once from main().
    void init();

    // intervalMs: 0 = off, otherwise the burst period (2000..600000).
    // urgentEnabled: send urgent bursts on dose-rate deviation.
    void configure(uint32_t intervalMs, bool urgentEnabled);

    // Generate a fresh random identity suffix (the EC:80:5A:D1 prefix is
    // immutable), persist it to /lfs/echorad.id and apply it to the live
    // identity so the next burst advertises under it. Called from main.cpp
    // when the Bluetooth submenu requests it.
    void regenerateIdentity();

    // Call every loop iteration with the current millis() and payload data.
    void tick(uint32_t nowMs, const BeaconData &data);

private:
    enum class State : uint8_t
    {
        Idle,
        Bursting
    };

    void startBurst(uint32_t nowMs, const BeaconData &data);
    void stopBurst(uint32_t nowMs);

    uint32_t _intervalMs = 0;
    bool _urgentEnabled = false;
    State _state = State::Idle;
    bool _btReady = false;
    uint32_t _burstStartMs = 0;
    uint32_t _nextSendMs = 0;
    uint32_t _lastSendMs = 0;
    uint8_t _idSuffix[2] = {0x00, 0x00}; // Persisted identity suffix
    uint8_t _identityId = 0xFF;          // Created identity handle (0xFF = none)
};
