// BLE beacon (step 8): periodic advertisement bursts + urgent sends.
//
// Model (user spec): when enabled, send an advertisement, wait the selected
// interval (2 s .. 10 min), repeat indefinitely — not continuous advertising
// within the period. BLE caps a continuous advertise interval at 10.24 s,
// so anything longer must be scheduled bursts; each burst is ~3-4 packets
// 100 ms apart so all three advertising channels get covered (a single packet
// per interval would rotate channels and a fixed-channel scanner would miss
// most of them).
//
// Urgent send: when enabled, fire a burst immediately when the dynamic rate
// deviates from the static rate by more than 2x in either direction
// (dyn > 2*stat || dyn < stat/2), at most once every 2 s. Inert when the
// beacon is off.

#include "beacon.h"

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>
#include <zephyr/random/random.h>
#include <zephyr/sys/util.h>

#define DEVICE_NAME CONFIG_BT_DEVICE_NAME
#define DEVICE_NAME_LEN (sizeof(DEVICE_NAME) - 1)

// BLE advertise intervals are expressed in units of 0.625 ms.
#define BLE_UNITS(ms) (((ms) * 1000) / 625)

namespace
{
constexpr uint32_t BURST_MS = 350;              // burst duration
constexpr uint16_t BURST_ADV_INTERVAL_MS = 100; // packet spacing inside a burst
constexpr uint32_t URGENT_MIN_GAP_MS = 2000;    // min spacing between sends

// Set by the bt_enable() callback when the radio is ready (bt_enable is
// asynchronous; this Zephyr version has no bt_is_enabled() poll).
volatile bool s_btReady = false;
void btReadyCb(int err)
{
    if (err == 0)
        s_btReady = true;
    else
        printk("Beacon: bt_enable callback error (%d)\n", err);
}

// Manufacturer payload: company ID 0xEC80 (LE: 80 EC) + format version +
// dynamic + static (0.01 µSv/h, uint32 LE) + dose (µSv, uint32 LE) +
// battery byte. Filled in at every burst start, so each send carries fresh
// values.
constexpr size_t MFG_PAYLOAD_LEN = 2 + 1 + 4 + 4 + 4 + 1;
uint8_t mfgBuf[MFG_PAYLOAD_LEN] = {
    0x80, 0xEC, Beacon::PAYLOAD_VERSION, // company ID 0xEC80 (LE) + version
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

const uint8_t flagsData[] = {BT_LE_AD_NO_BREDR};

// Non-connectable (pure beacon — no pairing, bonding, or connection), fixed
// short interval for the burst. USE_IDENTITY is essential: without it the
// host gives non-connectable advertising a fresh private (NRPA) address per
// session (bt_id_set_adv_own_addr's non-identity path); with it, advertising
// uses the identity address created in tick() — our fixed EC:80:5A:D1:00:00.
struct bt_le_adv_param burst_param = {
    .options = BT_LE_ADV_OPT_USE_IDENTITY,
    .interval_min = BLE_UNITS(BURST_ADV_INTERVAL_MS),
    .interval_max = BLE_UNITS(BURST_ADV_INTERVAL_MS),
};

const struct bt_data ad[] = {
    {BT_DATA_FLAGS, sizeof(flagsData), flagsData},
    {BT_DATA_NAME_COMPLETE, DEVICE_NAME_LEN, (const uint8_t *)DEVICE_NAME},
    {BT_DATA_MANUFACTURER_DATA, MFG_PAYLOAD_LEN, mfgBuf},
};

// Identity suffix file: only the two suffix bytes persist — the EC:80:5A:D1
// prefix is immutable and lives in code. Magic + version guard corrupt reads,
// same house style as the settings/dose blobs.
constexpr char ID_PATH[] = "/lfs/echorad.id";
constexpr uint32_t ID_MAGIC = 0x45434833ul; // "ECH3"
constexpr uint8_t ID_VERSION = 1;

struct IdBlob
{
    uint32_t magic;
    uint8_t version;
    uint8_t suffix[2];
};

void saveIdentitySuffix(const uint8_t suffix[2])
{
    IdBlob blob = {ID_MAGIC, ID_VERSION, {suffix[0], suffix[1]}};
    struct fs_file_t file;
    fs_file_t_init(&file);
    if (fs_open(&file, ID_PATH, FS_O_CREATE | FS_O_WRITE) == 0)
    {
        fs_write(&file, &blob, sizeof(blob));
        fs_close(&file);
    }
    else
    {
        printk("Beacon: cannot save identity suffix\n");
    }
}

void loadIdentitySuffix(uint8_t suffix[2])
{
    struct fs_dirent entry;
    if (fs_stat(ID_PATH, &entry) == 0)
    {
        struct fs_file_t file;
        IdBlob blob;
        fs_file_t_init(&file);
        if (fs_open(&file, ID_PATH, FS_O_READ) == 0)
        {
            const int got = fs_read(&file, &blob, sizeof(blob));
            fs_close(&file);
            if (got == (int)sizeof(blob) && blob.magic == ID_MAGIC &&
                blob.version == ID_VERSION)
            {
                suffix[0] = blob.suffix[0];
                suffix[1] = blob.suffix[1];
                return;
            }
        }
    }
    // First boot (or unreadable file): random suffix, persisted right away.
    uint32_t r = sys_rand32_get();
    suffix[0] = (r >> 8) & 0xFF;
    suffix[1] = r & 0xFF;
    saveIdentitySuffix(suffix);
}
} // namespace

void Beacon::init()
{
    // Load the identity suffix (persisted; random on first boot). The
    // identity itself is created once the stack is ready (tick()).
    loadIdentitySuffix(_idSuffix);

    int err = bt_enable(btReadyCb);
    if (err)
    {
        printk("Beacon: bt_enable failed (%d)\n", err);
        return;
    }
    // bt_enable() is asynchronous; the callback sets s_btReady, which tick()
    // picks up before the first burst.
}

void Beacon::configure(uint32_t intervalMs, bool urgentEnabled)
{
    if (intervalMs == _intervalMs && urgentEnabled == _urgentEnabled)
        return; // Nothing changed; keep the current schedule
    _intervalMs = intervalMs;
    _urgentEnabled = urgentEnabled;
    if (intervalMs == 0)
    {
        // Beacon off: stop a running burst right away.
        if (_state == State::Bursting)
            stopBurst(k_uptime_get_32());
        return;
    }
    if (_btReady)
    {
        // Reschedule from now so the new period takes effect immediately.
        _nextSendMs = k_uptime_get_32() + intervalMs;
    }
}

void Beacon::startBurst(uint32_t nowMs, const BeaconData &data)
{
    // Float -> integer payload bytes (round, then clamp).
    auto toU32 = [](float v) -> uint32_t {
        if (v <= 0.0f)
            return 0;
        if (v >= 4294967296.0f)
            return 0xFFFFFFFFu;
        return (uint32_t)(v + 0.5f);
    };

    // Rates in 0.01 µSv/h units so background rates (0.1-0.3 µSv/h) read as
    // 10-30 instead of rounding to 0. uint32 fields keep the full scale far
    // above any physical requirement (u32 * 0.01 covers up to ~42.9 Sv/h;
    // the 144 mR/h floor needs only ~1.26 mSv/h). Version byte stays 1 by
    // request until the receiver schema settles.
    uint32_t dyn = toU32(data.dynamicSvH * 100.0f);
    uint32_t stat = toU32(data.staticSvH * 100.0f);
    uint32_t dose = toU32(data.accumulatedSv * 1000000.0f); // Sv -> µSv
    uint8_t batt;
    if (data.charging)
    {
        batt = 255; // USB bus connected
    }
    else
    {
        float v = data.batteryV * 50.0f; // round(V * 100 / 2)
        batt = (v <= 0.0f) ? 0 : (v >= 255.0f) ? 255 : (uint8_t)(v + 0.5f);
    }

    mfgBuf[3] = dyn & 0xFF;
    mfgBuf[4] = (dyn >> 8) & 0xFF;
    mfgBuf[5] = (dyn >> 16) & 0xFF;
    mfgBuf[6] = (dyn >> 24) & 0xFF;
    mfgBuf[7] = stat & 0xFF;
    mfgBuf[8] = (stat >> 8) & 0xFF;
    mfgBuf[9] = (stat >> 16) & 0xFF;
    mfgBuf[10] = (stat >> 24) & 0xFF;
    mfgBuf[11] = dose & 0xFF;
    mfgBuf[12] = (dose >> 8) & 0xFF;
    mfgBuf[13] = (dose >> 16) & 0xFF;
    mfgBuf[14] = (dose >> 24) & 0xFF;
    mfgBuf[15] = batt;

    int err = bt_le_adv_start(&burst_param, ad, ARRAY_SIZE(ad), NULL, 0);
    // Diagnostics (step 8): log every burst attempt with the controller's
    // result. On failure, retry after 1 s instead of spinning at the 1 ms
    // loop cadence (the schedule fields below are not updated on failure).
    printk("Beacon: burst start @%u adv_err=%d\n", nowMs, err);
    if (err)
    {
        _nextSendMs = nowMs + 1000;
        return;
    }
    _state = State::Bursting;
    _burstStartMs = nowMs;
    _lastSendMs = nowMs;
    _nextSendMs = nowMs + _intervalMs; // the period runs from this send
}

void Beacon::stopBurst(uint32_t nowMs)
{
    bt_le_adv_stop();
    _state = State::Idle;
    printk("Beacon: burst end @%u\n", nowMs);
}

void Beacon::tick(uint32_t nowMs, const BeaconData &data)
{
    if (_intervalMs == 0)
    {
        // Beacon off: nothing is sent; the urgent setting stays inert.
        if (_state == State::Bursting)
            stopBurst(nowMs);
        return;
    }

    if (!_btReady)
    {
        if (!s_btReady)
            return;
        // The stack is up and the default identity exists (slot 0 can neither
        // be reset nor deleted), so create the fixed identity EC:80:5A:D1:00:00
        // in the extra slot CONFIG_BT_ID_MAX=2 provides and advertise under
        // it. Top two bits of 0xEC are 11 = static random format, not RPA.
        // irk stays NULL (privacy is off).
        bt_addr_le_t addr = {};
        addr.type = BT_ADDR_LE_RANDOM;
        addr.a.val[5] = 0xEC;
        addr.a.val[4] = 0x80;
        addr.a.val[3] = 0x5A;
        addr.a.val[2] = 0xD1;
        addr.a.val[1] = _idSuffix[0];
        addr.a.val[0] = _idSuffix[1];
        int newId = bt_id_create(&addr, NULL);
        if (newId >= 0)
        {
            burst_param.id = (uint8_t)newId;
            _identityId = (uint8_t)newId;
            printk("Beacon: identity %d EC:80:5A:D1:%02X:%02X\n", newId,
                   _idSuffix[0], _idSuffix[1]);
        }
        else
        {
            printk("Beacon: bt_id_create failed (%d)\n", newId);
        }
        _btReady = true;
        _nextSendMs = nowMs; // first burst right after the radio is ready
        printk("Beacon: BLE ready, burst interval %u ms\n", _intervalMs);
    }

    if (_state == State::Bursting)
    {
        if ((uint32_t)(nowMs - _burstStartMs) >= BURST_MS)
            stopBurst(nowMs);
        return;
    }

    // Periodic burst.
    if ((int32_t)(nowMs - _nextSendMs) >= 0)
    {
        startBurst(nowMs, data);
        return;
    }

    // Urgent burst: dynamic deviates from static by more than 2x (either
    // direction) and at least URGENT_MIN_GAP_MS passed since the last send.
    if (_urgentEnabled &&
        (uint32_t)(nowMs - _lastSendMs) >= URGENT_MIN_GAP_MS &&
        (data.dynamicSvH > 2.0f * data.staticSvH ||
         data.dynamicSvH < 0.5f * data.staticSvH))
    {
        startBurst(nowMs, data);
    }
}

void Beacon::regenerateIdentity()
{
    // Fresh random suffix, persisted, then applied to the live identity so
    // the next burst advertises under it. bt_id_reset fails with -EBUSY if
    // a burst happens to be advertising at that moment; the request can be
    // repeated from the menu.
    uint32_t r = sys_rand32_get();
    _idSuffix[0] = (r >> 8) & 0xFF;
    _idSuffix[1] = r & 0xFF;
    saveIdentitySuffix(_idSuffix);

    if (_btReady && _identityId != 0xFF)
    {
        bt_addr_le_t addr = {};
        addr.type = BT_ADDR_LE_RANDOM;
        addr.a.val[5] = 0xEC;
        addr.a.val[4] = 0x80;
        addr.a.val[3] = 0x5A;
        addr.a.val[2] = 0xD1;
        addr.a.val[1] = _idSuffix[0];
        addr.a.val[0] = _idSuffix[1];
        int err = bt_id_reset(_identityId, &addr, NULL);
        if (err)
            printk("Beacon: bt_id_reset failed (%d)\n", err);
        else
            printk("Beacon: identity %d -> EC:80:5A:D1:%02X:%02X\n",
                   _identityId, _idSuffix[0], _idSuffix[1]);
    }
    else
    {
        printk("Beacon: identity suffix saved; applies at next enable\n");
    }
}
