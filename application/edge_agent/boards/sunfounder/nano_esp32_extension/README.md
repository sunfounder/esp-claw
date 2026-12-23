# SunFounder Nano ESP32 Extension

ESP-Claw board support for the SunFounder Nano ESP32 Extension: Arduino Nano ESP32 (ESP32-S3, 16 MB flash, 8 MB octal PSRAM) with a 2.4-inch 240x320 ST7789 SPI display, a GC2145 DVP camera, and a microSD card in SDMMC 1-bit mode.

## Pin map (GPIO)

| Function | Pins |
| --- | --- |
| ST7789 | SCK=2 (A1), MOSI=46 (B0), CS=48 (D13), DC=1 (A0); no reset GPIO, backlight always on |
| GC2145 DVP | XCLK=10, PCLK=21, VSYNC=7, HREF=8, SIOD=5, SIOC=6; D0..D7=47,13,12,14,38,18,17,9; no PWDN/RST |
| microSD (SDMMC 1-bit) | CLK=4 (A3), CMD=11 (A4), D0=3 (A2) |

The pin map matches SunFounder_NanoESP32_Extension v1.1.1 (after the 2026-11 board revision). Qwiic D2/D3 shares the camera SCCB pins and cannot be used at the same time.

## Notes

- The display has no touch panel, so the System UI Launcher cannot be tapped. The default home shows the eyes; optional foreground Apps can still be started through the Lua API (for example `app.start("camera_preview")`, then `app.stop("camera_preview")`).
- Board-manager SD (`fs_sdcard`) is the writable DATA root when mounted. Do not use a non-FAT card; there is no automatic formatting.
- The camera fields use the GC2145 default RGB565-BE 640x480 format. OV2640/OV3660 sensor drivers are enabled as well so the alternative camera modules can be detected.
- Verified on 2026-12-22: display init + System UI, SD mount, GC2145 detection + capture, and a Lua camera preview App.
- Verified on 2026-12-23: Otto GIF home renders opaque white eyes (LVGL snapshot), automatic and Agent-requested expressions switch correctly.
- The board enables `CONFIG_SYSTEM_UI_HOME_EYES` System UI home widget (`components/ui/system_ui/src/home_eyes.c`) instead of the lobster. It plays the ready-made 240x240 Otto emoji GIFs from `txp666/otto-emoji-gif-component` v1.4.0 (MIT): idle → `neutral`, working/waiting → `thinking`, success → `happy` (4 s), failure → `sad` (4 s), not ready → `sleepy`. `CONFIG_LV_USE_GIF=y` is required.
- The GIFs are re-encoded as opaque full frames: the upstream transparent delta frames render as hollow rings in LVGL's `lv_gif` decoder. The five automatic-state GIFs are bundled in SYSTEM (`fatfs_image/system/otto_emoji`), while all 21 are read from DATA `/sdcard/otto_emoji/<name>.gif` first; copy the 21 files there for every expression.
- The `eyes` Lua module + bundled Agent skill (`components/lua_modules/lua_module_eyes`) is enabled by `CONFIG_APP_LUA_MODULE_EYES=y`. The Agent can call `eyes.set(name, hold_ms)` via `lua_exec` to override the face for 100..60000 ms (default 4000), then automatic state mapping resumes; `eyes.auto()` clears it. Verified on 2026-12-23: automatic `thinking → happy → neutral`, and an Agent chat request produced `eyes.set("winking", 5000)` → winking → thinking → happy → neutral.

- Photo preview: after `take_picture` saves a JPEG it calls `eyes.show_photo(path)`. System UI decodes the camera JPEG at 320x240 (halves its 614400-byte allocation to 153600 bytes so it fits the fragmented PSRAM), box-downscales it to 208x156 and shows it directly as a rounded-corner (radius 18) image at the top without any border or outer frame; the Otto GIF is scaled to 150x150 and moved below. The preview stays after the reply and clears automatically when the next Agent question enters working state after an idle gap; `eyes.clear_photo()` also clears it. Verified with a real take_picture call and LVGL snapshot.

## Build

```sh
. $IDF_PATH/export.ps1
cd application/edge_agent
idf.py bmgr -c ./boards -b nano_esp32_extension
idf.py build
idf.py -p <PORT> flash
```