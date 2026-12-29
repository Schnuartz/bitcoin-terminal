# Bitcoin Terminal — Firmware Architecture & Build Guide

Firmware for the **Waveshare ESP32-P4-WIFI6-Touch-LCD-4.3** (ESP32-P4NRW32, 32 MB GigaDevice Flash, 32 MB PSRAM, ESP32-C6 Wi-Fi 6 over SDIO, 4.3" ST7701 800×480 IPS MIPI-DSI touchscreen, GT911 5-point multitouch, ES8311 audio codec + GPIO53 speaker amplifier).

## Silicon Profiles

| Profile | Config Defaults | PSRAM Speed | Target Hardware |
|---|---|---|---|
| **Rev3.x (default)** | `firmware/sdkconfig.defaults` | 250 MHz | ESP32-P4 Rev3.0–3.2 (default board profile) |
| **Rev1.3 (compat)** | `firmware/sdkconfig.defaults;profiles/rev1_3.defaults` | 200 MHz | Older ESP32-P4 Rev1.3 silicon |

Both profiles enable:
- `CONFIG_ESPTOOLPY_FLASHSIZE_32MB=y` & `CONFIG_ESPTOOLPY_FLASHMODE_QIO=y`
- `CONFIG_SPI_FLASH_SUPPORT_GD_CHIP=y` (GigaDevice 32 MB NOR Flash `c8:4019`)
- Custom 32 MB Dual-OTA A/B partition table (`firmware/partitions.csv`)

## Hardware Pinout

| Peripheral | Interface | GPIOs |
|---|---|---|
| Display ST7701 (480×800 → 800×480) | 2-lane MIPI-DSI | Backlight `GPIO26` (LEDC PWM), Reset `GPIO27` |
| Touch GT911 (5-point capacitive) | I²C | SDA `GPIO7`, SCL `GPIO8` |
| Audio Codec ES8311 | I²S | SCLK `12`, MCLK `13`, LCLK `10`, DOUT `9`, DSIN `11` |
| Speaker Amplifier Enable | GPIO | `GPIO53` |
| microSD Card | SDMMC 4-bit | `GPIO39–44` |
| Wi-Fi 6 / BLE (ESP32-C6-MINI-1) | SDIO | Managed via `espressif/esp_hosted` + `esp_wifi_remote` |

## Component Architecture

- **`components/bt_core`**: Persistent NVS settings (`bt_settings_t`), thread-safe state store & event bus, Bitcoin Calendar (24 milestones), exact 64-bit satoshi calculator, price alert evaluator (hysteresis + cooldown), nightmode scheduler (midnight wrap-around), battery power-save state machine, sound event router, formatters.
- **`components/bt_audio`**: Pure PCM chime synthesizer (`NEW_BLOCK`, `PRICE_ALERT_UP/DOWN`, `BITAXE_WARN`, `TOUCH_CLICK`) + non-blocking FreeRTOS audio task driving ES8311 & GPIO53.
- **`components/bt_net`**: ESP32-C6 Wi-Fi 6 STA/SoftAP manager (`Bitcoin-Terminal-Setup`), self-healing watchdog, SNTP, unit-testable JSON parsers, resilient HTTPS/HTTP fetchers (CoinGecko + mempool.space fallback, custom node URL, Fear & Greed, up to 3 Bitaxe AxeOS miners, GitHub Release OTA semver check).
- **`components/bt_webui`**: Embedded `esp_http_server` + mDNS (`bitcoin-terminal.local`) dark-HUD config UI & JSON REST API (`/api/config`, `/api/status`, `/api/sound/test`, `/api/wifi/scan`, `/api/wifi/connect`, `/api/reboot`).
- **`components/bt_ui`**: LVGL 9.5 Dark Industrial HUD (`#000000`, `#13161B` L-bracketed cards, `#F7931A` Bitcoin amber) implementing all 9 screens + Split-Screen + Classic/Mempool Live + 2×2 World Clock + Zoomable Dot-Matrix World Map + 3×3 Tile Menu + Configuration/QR.
- **`main/`**: Board init (`bt_board.c`) using `waveshare/waveshare_boards ==0.3.9` + `esp_lvgl_adapter ~0.6.4`, supervisor/power/rotation/UI lifecycle (`app_main.c`).
- **`test_host/`**: Host-native CMake unit test suite + headless LVGL 9.5 800×480 framebuffer PNG renderer exporting all 14 views to `firmware/test_host/screenshots/`.

## Local Build (ESP-IDF v6.1.1)

```bash
source ~/esp/esp-idf-v6.1.1/export.sh
cd firmware

# Rev3.x (default)
idf.py -B build_rev3 -D SDKCONFIG=build_rev3/sdkconfig set-target esp32p4
idf.py -B build_rev3 -D SDKCONFIG=build_rev3/sdkconfig build

# Rev1.3 compatibility
idf.py -B build_rev1_3 -D SDKCONFIG=build_rev1_3/sdkconfig \
  -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;profiles/rev1_3.defaults" \
  set-target esp32p4
idf.py -B build_rev1_3 -D SDKCONFIG=build_rev1_3/sdkconfig build
```

## Flashing Merged Image

```bash
python -m esptool --chip esp32p4 -p COM7 -b 460800 write_flash 0x0 bitcoin-terminal-rev3-merged.bin
```

## Host Tests & Screenshot Verification

```bash
cmake -S firmware/test_host -B /tmp/bt-host -DLVGL_DIR=/path/to/lvgl-9.5.0
cmake --build /tmp/bt-host -j$(nproc)
/tmp/bt-host/test_unit
/tmp/bt-host/render_screens firmware/test_host/screenshots
```
