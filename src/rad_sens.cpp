#include "rad_sens.h"

#include <zephyr/drivers/i2c.h>

// Register map (names/values from CG_RadSens.h)
static constexpr uint8_t RS_RAD_INTENSY_DYNAMIC_RG = 0x03; // 24-bit, uR/h * 10
static constexpr uint8_t RS_RAD_INTENSY_STATIC_RG = 0x06;  // 24-bit, uR/h * 10

RadSens::RadSens(const struct device *i2c, uint8_t sensorAddress)
    : _i2c(i2c), _sensorAddress(sensorAddress)
{
}

bool RadSens::readReg(uint8_t regAddr, uint8_t *dest, uint8_t num)
{
    // Same two-transaction sequence as the Arduino Wire code:
    //   Wire.beginTransmission(addr); Wire.write(reg); Wire.endTransmission();
    //   Wire.requestFrom(addr, num); ...
    // (endTransmission() sends STOP; the read is a separate transaction.)
    // Per-transfer timeout: CONFIG_I2C_TRANSFER_TIMEOUT_MS (50 ms — the
    // Arduino firmware's Wire.setTimeout(50)).
    if (i2c_write(_i2c, &regAddr, 1, _sensorAddress) != 0)
        return false;

    if (i2c_read(_i2c, dest, num, _sensorAddress) != 0)
        return false;

    return true;
}

float RadSens::getRadIntensyDynamic()
{
    uint8_t res[3];
    if (readReg(RS_RAD_INTENSY_DYNAMIC_RG, res, 3))
    {
        // Same parsing as CG_RadSens: 24-bit big-endian, value / 10.0 (uR/h)
        float temp =
            (((uint32_t)res[0] << 16) | ((uint16_t)res[1] << 8) | res[2]) / 10.0;
        return temp;
    }
    // Quirk #3, ported as-is: I2C failure reads as 0.0, no error state.
    return 0;
}

float RadSens::getRadIntensyStatic()
{
    uint8_t res[3];
    if (readReg(RS_RAD_INTENSY_STATIC_RG, res, 3))
    {
        return (((uint32_t)res[0] << 16) | ((uint16_t)res[1] << 8) | res[2]) / 10.0;
    }
    return 0;
}
