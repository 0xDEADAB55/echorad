#pragma once

#include <zephyr/device.h>

#include <stdint.h>

// RadSens (ClimateGuard) Geiger counter module — Zephyr driver.
//
// Rewrite of the Arduino CG_RadSens library (github.com/climateguard/RadSens),
// keeping the wire protocol and the method names used by EchoController
// (including the original "Intensy" spelling) so the controller code ports
// unchanged.
//
// Protocol (from CG_RadSens.cpp, ARDUINO path): write the register address,
// then read N bytes — the same two-transaction sequence as
// Wire.beginTransmission()/write()/endTransmission() + requestFrom().
//
// Agreed migration differences from the Arduino library:
//  - register 0x09 (pulse counter) is never read: the module resets its
//    accumulated counter on read, and we must not clear it.
//  - no init(): the Arduino Controller never called it either.

// Default RadSens I2C address (RS_DEFAULT_I2C_ADDRESS)
static constexpr uint8_t RS_DEFAULT_I2C_ADDRESS = 0x66;

class RadSens
{
public:
    RadSens(const struct device *i2c, uint8_t sensorAddress);

    // Radiation intensity, dynamic period (T < 123 s), register 0x03, uR/h.
    float getRadIntensyDynamic();

    // Radiation intensity, static period (T = 500 s), register 0x06, uR/h.
    float getRadIntensyStatic();

    uint8_t getSensorAddress() const { return _sensorAddress; }

private:
    // Named readReg (not i2c_read) to avoid shadowing the global Zephyr
    // i2c_read() inside this class.
    bool readReg(uint8_t regAddr, uint8_t *dest, uint8_t num);

    const struct device *_i2c;
    uint8_t _sensorAddress;
};
