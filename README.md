# Bitcoin Terminal

Open-source ESP32-P4 desktop Bitcoin ticker and status terminal with a 4.3" capacitive touchscreen, 3D-printable stand/enclosure, and built-in **German & English** language support.

![Bitcoin Terminal Stand](cad/renders/stand_block_cable.png)

## Features

- **9 Touch Views** — Swipe across the entire display to switch between:
  1. **Price** — Live BTC price in EUR, USD, or CHF, Sats per unit (Moscow Time), clock & split-currency mode
  2. **Chart** — `Live`, `24H`, `3D`, `5D`, `1W`, `1M`, `1Y` with PSRAM multi-resolution cache & touch scrubbing
  3. **Mempool** — 3D mempool block queue, confirmed blocks & fee estimates (plus classic block height view)
  4. **Mining** — Difficulty adjustment, halving countdown, hashrate history & pool distribution
  5. **Market** — Fear & Greed Index, market cap & circulating supply
  6. **Bitaxe** — Monitor up to 3 local Bitaxe miners (hashrate, temps, RPM, power)
  7. **Calculator** — Instant conversion between BTC, Sats, EUR & USD
  8. **Clock** — Desk clock, 4-city world clock & 24-city world map
  9. **Menu & Slideshow** — Hide/reorder pages, brightness, Wi-Fi setup & SD-card photo/video slideshow
- **Bilingual (EN / DE)** — Switch between English and German in the settings / local web UI
- **Own Node Support** — Use `mempool.space` or your own Umbrel / Start9 / Bitcoin Core node
- **On-Device Setup** — Wi-Fi keyboard & optional camera QR scanner, plus local browser settings page
- **Dual-OTA A/B Flash Layout** — Updates preserve your saved NVS settings (Wi-Fi, node, Bitaxe, display & slideshow config)

## Flash / Update in Browser

Use the Web Flasher directly in Chrome, Edge, or Opera (WebSerial):

- **Web Flasher:** https://bitcoin-terminal.org/flash
- **Releases:** https://github.com/Schnuartz/bitcoin-terminal/releases

Choose between:
- **Update (keep settings)** — Writes only the app partition (`0x20000`) and selects `ota_0` (`0x19000`); NVS (`0x9000`) stays untouched.
- **Fresh install (reset)** — Writes the full merged binary starting at `0x0`.

### Release Binaries

| File | Target Hardware |
| --- | --- |
| `bitcoin-terminal-rev3-merged.bin` | Waveshare ESP32-P4-WIFI6-Touch-LCD-4.3 (**Rev3.x**, 250 MHz PSRAM) |
| `bitcoin-terminal-rev1_3-merged.bin` | Waveshare ESP32-P4-WIFI6-Touch-LCD-4.3 (**Rev1.3**, 200 MHz PSRAM) |

## Repository Structure

```
firmware/               ESP-IDF firmware (C, LVGL 9.5, host unit tests)
cad/                    FreeCAD sources, STEP/STL/3MF exports, scripts & renders
docs/FIRMWARE.md        Firmware architecture & build guide
.github/workflows/      Automated tests & ESP32-P4 build pipeline
```

## Hardware

- **Board:** Waveshare ESP32-P4-WIFI6-Touch-LCD-4.3 (800 × 480 IPS touch, Wi-Fi 6, ES8311 audio)
- **Power:** 5 V USB-C (hidden cable channel in the block stand)
- **Optional:** LiPo battery (602030 / 2000 mAh), OV5647 MIPI-CSI camera module, microSD card

## Building from Source

### Firmware (ESP-IDF v6.1.1)

```bash
cd firmware
idf.py set-target esp32p4
idf.py build
```

See [docs/FIRMWARE.md](docs/FIRMWARE.md) for partition offsets, chip revision profiles, and host unit tests.

### 3D Case & Stand

Printable `.stl`, `.step`, and `.3mf` files plus FreeCAD sources live in [cad/](cad/README.md).

## License

MIT — see [LICENSE](LICENSE).
