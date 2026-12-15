#pragma once

// Wire-compatible adapter over a Zephyr I2C master bus (hand-written
// migration seam for the vendored Adafruit_SSD1306, which talks to the
// panel through Arduino's Wire API). The driver's call sequence —
// beginTransmission(addr) / write(bytes) / endTransmission() — is kept
// byte-identical; endTransmission() issues one Zephyr i2c_write()
// (START, addr+W, buffered data, STOP), matching Wire's behavior.
//
// Buffering matches Wire: bytes accumulate between beginTransmission() and
// endTransmission(). MAX_TRANSFER covers the driver's chunked writes
// (WIRE_MAX = 32-byte chunks plus one control byte).

#include <zephyr/drivers/i2c.h>

#include <stdint.h>

class I2cBusAdapter
{
public:
    static constexpr size_t MAX_TRANSFER = 256;

    explicit I2cBusAdapter(const struct device *i2c) : _i2c(i2c), _addr(0), _len(0) {}

    // --- Arduino Wire API surface used by Adafruit_SSD1306 ---

    void begin() {} // Zephyr I2C is configured from devicetree

    void setWireTimeout(uint32_t, bool) {} // CONFIG_I2C_NRFX_TRANSFER_TIMEOUT covers this

    void setClock(uint32_t) {} // Bus clock is fixed via devicetree

    void beginTransmission(uint8_t addr)
    {
        _addr = addr;
        _len = 0;
    }

    size_t write(uint8_t data)
    {
        if (_len < MAX_TRANSFER)
        {
            _buf[_len++] = data;
            return 1;
        }
        return 0;
    }

    size_t write(const uint8_t *data, size_t size)
    {
        size_t n = 0;
        while (size--)
        {
            if (write(*data++))
                n++;
            else
                break;
        }
        return n;
    }

    uint8_t endTransmission()
    {
        if (_len == 0)
            return 0;
        return i2c_write(_i2c, _buf, _len, _addr) == 0 ? 0 : 1;
    }

private:
    const struct device *_i2c;
    uint8_t _addr;
    size_t _len;
    uint8_t _buf[MAX_TRANSFER];
};
