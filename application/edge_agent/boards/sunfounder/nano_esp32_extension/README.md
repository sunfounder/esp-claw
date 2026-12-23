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
- The board enables the new `CONFIG_SYSTEM_UI_HOME_EYES` System UI home widget (`components/ui/system_ui/src/home_eyes.c`) instead of the lobster: animated eyes that follow ESP-Claw agent activity — idle with blinking, thinking while working, wide eyes while waiting, happy on success, sad on failure, sleepy while the agent is not ready. The option defaults to n; this board's `sdkconfig.defaults.board` sets it to y.

## Build

```sh
. $IDF_PATH/export.ps1
cd application/edge_agent
idf.py bmgr -c ./boards -b nano_esp32_extension
idf.py build
idf.py -p <PORT> flash
```