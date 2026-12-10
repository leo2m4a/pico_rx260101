# pico_rx260101

Raspberry Pi Pico (RP2040) firmware for a LoRa slave node. The device receives RF commands from a master, reads sensor data, controls a relay, and responds with sensor readings over LoRa.

> **This project is part of a master/slave pair and must be used together with the master node project [pico_mst_260219](https://github.com/leo2m4a/pico_mst_260219).**

## Target Board

This project is designed for the **宅老大 Pico LoRa** development board, which integrates a Raspberry Pi Pico (RP2040) with an SX1262 LoRa module.

- [Purchase](https://www.makdev.net/p/store.html)
- [Pinout](https://www.makdev.net/p/pico-lora-mesh-solar-shield-pinout.html)

## Features

- LoRa RF communication via SX1262 (922.5 MHz, SF7, BW 125 kHz)
- Temperature reading via DS18B20 (OneWire)
- Temperature & humidity reading via SHT40 (I2C)
- ADC voltage measurement (GPIO26, with resistor divider)
- Relay output (GPIO28)
- Time-scheduled relay control
- I2C LCD display
- UART debug output (115200 baud)

## Hardware

| Peripheral | Interface | Pins |
|---|---|---|
| SX1262 LoRa | SPI1 | MISO=12, MOSI=11, SCK=10, CS=3 |
| SX1262 control | GPIO | DIO1=20, RST=15, BUSY=2 |
| I2C LCD (0x27 or 0x3F, auto-detected) | I2C1 | SDA=6, SCL=7 |
| SHT40 (0x44, optional) | I2C0 | SDA=4, SCL=5 |
| DS18B20 | OneWire | GPIO16 |
| UART1 | UART | TX=8, RX=9 |
| Relay K0 | GPIO | GPIO28 |
| ADC input | ADC0 | GPIO26 |

## Dependencies

### Pico SDK

This project requires **Pico SDK 2.3.1** (set as `sdkVersion` in `CMakeLists.txt`). Follow the [official setup guide](https://datasheets.raspberrypi.com/pico/getting-started-with-pico.pdf) to install the SDK.

### RadioLib (Required — must be cloned manually)

This project uses [RadioLib](https://github.com/jgromes/RadioLib) by Jan Gromeš, licensed under the MIT License.

RadioLib is **not included** in this repository. Clone **version 7.8.1** into the project root before building:

```bash
git clone --branch 7.8.1 https://github.com/jgromes/RadioLib.git
```

> **Use RadioLib 7.8.1.** RadioLib 8.0.0 replaced `SX1262::begin(freq, bw, sf, cr, syncWord, power)` with `begin(const ConfigLoRa_t&)`, so this project does not compile against 8.x.
> If you already cloned the latest version: `cd RadioLib && git fetch --tags && git checkout 7.8.1`

The directory structure should look like this:

```
pico_rx260101/
├── RadioLib/          <-- cloned here
├── onewire_library/
├── usr_lib/
├── pico_rx260101.cpp
├── CMakeLists.txt
└── ...
```

## Build

```bash
mkdir build
cd build
cmake ..
make
```

Flash the resulting `.uf2` file to the Pico by holding BOOTSEL and dragging the file onto the USB drive.

## RF Protocol

The device operates as a slave node (SID `0x84`). It reads each received LoRa packet at its actual length, up to 32 bytes (longer packets are truncated), and replies with sensor data. Command processing is handled in `slv_rf_cmd_proc.cpp`.

The full UART/RF packet format is documented in [`docs/pico_lora_cmd2604091.ods`](docs/pico_lora_cmd2604091.ods) (LibreOffice Calc spreadsheet).

### Write commands (`0x78`, subcmd `0x11`)

The slave only acts on a write whose SID (byte 3) matches its own. Byte 5 selects the target:

| Addr (byte 5) | Request data | Effect | Reply |
|---|---|---|---|
| `0x00` | Byte 6 `0x1e` (enable) or `0xf1` (disable), bytes 8–9 password | Turns schedule control on or off; unchanged if the password is wrong. When on, the schedule overrides manual relay writes within 1 s | 16 bytes: `0x89`, `0x10`, `0x00`, SID, `0x11`, `0x00`, current state (`0x1e`/`0xf1`) in byte 6, zeros |
| `0x04` | Byte 6 write-enable mask, byte 7 value | Sets the relay bits selected by the mask | 16 bytes: `0x89`, `0x10`, …, `0x11`, `0x04`, sensor data in bytes 6–14, `0xaa` |
| `0x10` | Bytes 6–13 | Stores `gSCH_RLY[0..7]` | 16 bytes, see below |
| `0x11` | Bytes 6–13 | Stores `gSCH_RLY[8..15]` | 16 bytes, see below |
| `0x12` | Bytes 6–13 | Stores `gSCH_RLY[16..23]` | 16 bytes, see below |

The schedule write reply sends back the stored bytes so the master can check them: `0x89`, `0x10`, `0x00`, SID, `0x11`, addr, the 8 stored bytes in bytes 6–13, `0x00`, addr.

### Settings storage (slave flash)

The slave saves its relay schedule (`gSCH_RLY`, 96 bytes) and the schedule enable flag (`gCTRL_SCH_EN`) in the Pico's own flash, so they survive a reset. The code is in `cfg_flash.c` / `cfg_flash.h`.

**When it saves:** each write to addr `0x00` (schedule enable/disable) or `0x10`–`0x12` (schedule) marks the settings as changed. The main loop saves them after the RF reply has gone out, because writing flash disables interrupts for tens of milliseconds.

**Where:** the last two 4 KB sectors of flash, located from `PICO_FLASH_SIZE_BYTES`:

| Sector | Role |
|---|---|
| Second to last | Primary: the stored settings, read at boot |
| Last | Secondary: scratch copy used while saving, normally erased |

**Record format** (one 256-byte flash page at the start of the sector):

| Offset | Size | Contents |
|---|---|---|
| `0` | 4 | Magic `SCFG` |
| `4` | 1 | Version (`1`) |
| `5` | 1 | Reserved |
| `6` | 2 | Payload length, little endian |
| `8` | 2 | CRC-16/CCITT-FALSE of the payload, little endian |
| `10` | 2 | Reserved |
| `12` | 97 | Payload: schedule enable (1 byte), then `gSCH_RLY` (96 bytes) |

A record is valid only if the magic, version, length and CRC all match.

**Saving** (`cfg_flash_save`): write the record to the secondary sector, then to the primary, read the primary back to verify it, then erase the secondary. If power is lost partway, the complete copy in the secondary sector is still there.

**At boot** (`cfg_flash_boot`):
- If the secondary sector holds a valid record, the last save was interrupted: it is copied to the primary sector and the secondary is erased.
- Otherwise the primary record is loaded.
- If neither is valid (a new board), the defaults from `param_init()` are kept.

**LCD indicator** (row 0, column 14):

| Char | Meaning |
|---|---|
| `P` | Boot: loaded from the primary sector |
| `R` | Boot: recovered from the secondary sector |
| `D` | Boot: no saved settings, using defaults |
| `S` | Save succeeded |
| `F` | Save failed verification (the secondary copy is kept and restored at next boot) |

> Flash writes assume only core 0 is running. If core 1 is ever used, `cfg_flash.c` must switch to the `multicore_lockout` API.

### Schedule storage (master EEPROM)

The master also keeps schedules on its AT24C32 EEPROM (I2C `0x57`, 32-byte pages). See [pico_mst_260219](https://github.com/leo2m4a/pico_mst_260219) and the **EEPROM** sheet in the packet format spreadsheet.

| Address | Contents |
|---|---|
| `0x0000` | Reserved for system info |
| `0x0080` | Default relay schedules, 96 bytes (`24 × 4`), loaded by the master at startup |
| `0x0100 + 0x20·n` | Relay n record (relays 0–3), one 32-byte page each |

Relay record layout:

| Offset | Size | Contents |
|---|---|---|
| `+0x00` | 16 | Schedule bytes 0–15 |
| `+0x10` | 8 | Schedule bytes 16–23 |
| `+0x18` | 2 | Signature `0x16`, `0x88`; the record is used only if both match |
| `+0x1A` | 6 | Unused |

At startup the master loads `0x0080`, then each relay with a valid record uses that record instead.

### Poll reply

The poll reply is 20 bytes, with length byte `0x14`: temperature, relay and IO state, ADC, humidity and DS18B20 readings, followed by three `0xaa` bytes.

## License

Project source code is provided as-is. RadioLib is copyright Jan Gromeš and contributors, used under the [MIT License](https://github.com/jgromes/RadioLib/blob/master/LICENSE).
