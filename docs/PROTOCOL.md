# ECHORAD beacon — BLE advertisement protocol

Wire-level specification of the ECHORAD BLE beacon, written so a receiver
(phone service, base station, desktop tool) can be implemented independently of
the firmware. Firmware source of truth: `src/beacon.{h,cpp}`.

## 1. Radio characteristics

- **Legacy BLE advertising** (primary PHY 1M), **non-connectable**
  (`ADV_IND` not used; the device never accepts connections).
- **Burst model**: one "send" = a ~350 ms burst of advertisement packets spaced
  ~100 ms apart, covering the three advertising channels (37/38/39), then
  silence until the next period. A receiver scanning continuously sees every
  burst; a duty-cycled receiver must wake around a period boundary.
- **Periods** (device menu): off / 2 s / 10 s / 30 s / 1 m / 10 m. Default
  10 s. When off, nothing is transmitted.
- **Urgent sends**: an extra burst is emitted immediately when the dose rate
  deviates (dynamic > 2× static, or dynamic < static/2), with a minimum 2 s
  spacing between sends; inert while the beacon is off.
- **Deduplication for receivers**: one burst contains 3–4 packets from the same
  address within ~350 ms. Collapse packets from the same address arriving
  within a ~1–2 s window into a single sample; treat each collapsed sample as
  one measurement at the burst time.
- **Device address**: identity type *random* (static-random format: top two
  bits of the most-significant byte are `11`). Value: fixed prefix
  `EC:80:5A:D1` followed by a 2-byte random suffix (persisted on the device in
  `/lfs/echorad.id`; regenerable from the device menu). The suffix is stable
  across reboots but may change on user action, so **filter by the prefix
  `EC:80:5A:D1` (or by company ID + name), not by the full address**.
- Advertisement name: `ECHORAD` (Complete Local Name). Flags byte: `0x04`
  (BR/EDR not supported).

## 2. Advertisement structure

A BLE advertisement is a sequence of AD structures:

```
[len][type][data ...]
```

`len` counts the `type` byte plus the data bytes (not `len` itself). Walk with
`offset += len + 1` until the buffer is exhausted.

The device emits exactly three structures, in this order:

| AD type | Name | Payload |
|---|---|---|
| `0x01` | Flags | 1 byte: `0x04` |
| `0x09` | Complete Local Name | ASCII `ECHORAD` (7 bytes) |
| `0xFF` | Manufacturer Specific Data | the measurement payload (§3) |

## 3. Manufacturer payload (AD type 0xFF)

**Byte order: every multi-byte integer is little-endian (LSB first)** — the
BLE AD convention. There is no big-endian field anywhere in this protocol; if
you implement in a big-endian environment, byte-swap every field after
extraction. Example: dose 4058 µSv = `0x00000FDA` travels as `DA 0F 00 00`.

### Current layout (format version 1, AD length `0x11` = 17)

Offsets below are relative to the start of the AD **data** (i.e. after
`len`/`type`), which is where the company ID sits.

| Offset | Size | Type | Field | Units / meaning |
|---|---|---|---|---|
| 0 | 2 | uint16 LE | Company ID | `0xEC80` (travels as `80 EC`) |
| 2 | 1 | uint8 | Format version | `1` |
| 3 | 4 | uint32 LE | Dynamic rate | **0.01 µSv/h** (divide by 100 for µSv/h) |
| 7 | 4 | uint32 LE | Static rate | **0.01 µSv/h** (divide by 100 for µSv/h) |
| 11 | 4 | uint32 LE | Accumulated dose | **µSv** (10⁻⁶ Sv) |
| 15 | 1 | uint8 | Battery | `255` = USB connected; else `round(V × 50)`, so `V = value / 50` volts (0–5.1 V) |

Ranges and clamping: rates are clamped at `0xFFFFFFFF × 0.01` ≈ 42.9 Sv/h
(no practical cap; the 144 mR/h ≈ 1.26 mSv/h floor a receiver may rely on is
covered with large margin). Background rates of 0.05–0.3 µSv/h therefore read
as 5–30 in the rate fields — they are intentionally nonzero at background.

Conversion note: the device internally also speaks µR/h (1 R ≈ 8.77 mSv,
factor 0.00877); the beacon payload carries µSv quantities only.

### Versioning

The version byte gates schema changes: a receiver should accept only the
versions it implements and ignore (or quarantine) others. Future revisions bump
this byte; until the receiver schema settles.
## 4. Sniffed examples (current layout)

Raw advertisement bytes captured from a device (USB-powered, background
radiation), not strictly consecutive:

```
02010408094543484F52414411FF80EC0108000000070000001F040000FF
02010408094543484F52414411FF80EC010700000008000000EC040000FF
02010408094543484F52414411FF80EC010600000007000000C2050000FF
02010408094543484F52414411FF80EC01050000000700000085060000FF
02010408094543484F52414411FF80EC01050000000700000048070000FF
```

Parsed (rates in µSv/h, dose in µSv):

| # | dyn | stat | dose | batt |
|---|-----|------|------|------|
| 1 | 0.08 | 0.07 | 1055 | 255 (USB) |
| 2 | 0.07 | 0.08 | 1260 | 255 (USB) |
| 3 | 0.06 | 0.07 | 1474 | 255 (USB) |
| 4 | 0.05 | 0.07 | 1669 | 255 (USB) |
| 5 | 0.05 | 0.07 | 1864 | 255 (USB) |

## 5. Parsing walkthrough

Take the first example and walk the AD structures:

```
02 01 04                      len=2  type=0x01 Flags   data=04
08 09 45 43 48 4F 52 41 44    len=8  type=0x09 Name    data="ECHORAD"
11 FF 80 EC 01 ...            len=17 type=0xFF Mfg     data=16 bytes below
```

The manufacturer data (16 bytes after `FF`):

```
80 EC      company ID, LE  ->  0xEC80
01         format version 1
08 00 00 00  dyn   u32 LE ->  8      -> 0.08 µSv/h
07 00 00 00  stat  u32 LE ->  7      -> 0.07 µSv/h
1F 04 00 00  dose  u32 LE ->  0x41F  -> 1055 µSv
FF         battery 255    ->  USB connected
```

Note the byte sequence: `1F 04 00 00` is 1055 = 0x0000041F stored **least
significant byte first** — that is the whole little-endian contract.

## 6. Reference parser (Python)

```python
import struct

def parse_adv(hexstr: str):
    """Parse one ECHORAD advertisement (hex string, no separators)."""
    b = bytes.fromhex(hexstr)
    out = {}
    i = 0
    while i < len(b):
        ln, typ = b[i], b[i + 1]
        data = b[i + 2:i + 1 + ln]
        if typ == 0x01:
            out["flags"] = data[0]
        elif typ == 0x09:
            out["name"] = data.decode("ascii")
        elif typ == 0xFF and len(data) >= 12:
            company, version = struct.unpack_from("<HB", data, 0)
            if company != 0xEC80:
                return None                      # not our device
            if version != 1:
                raise ValueError(f"unknown payload version {version}")
            if ln == 0x11:                       # current: u32 rates
                dyn, stat, dose = struct.unpack_from("<III", data, 3)
                batt = data[15]
                out.update(dyn_usvh=dyn / 100.0, stat_usvh=stat / 100.0)
            elif ln == 0x0D:                     # historical: u16 rates
                dyn, stat = struct.unpack_from("<HH", data, 3)
                (dose,) = struct.unpack_from("<I", data, 7)
                batt = data[11]
                out.update(dyn_usvh=float(dyn), stat_usvh=float(stat))
            else:
                raise ValueError(f"unexpected AD length {ln}")
            out["dose_uSV"] = dose
            out["usb"] = batt == 255
            out["battery_v"] = None if batt == 255 else batt / 50.0
        i += ln + 1
    return out
```

Device-side dedup rule for a logging receiver: key samples by source address;
discard a sample if the same address produced one within the last ~1–2 s
(multiple packets of the same burst). Persist one row per accepted sample:
timestamp, dyn, stat, dose, battery/USB flag.