# AGENTS.md

M5Stack Basic (ESP32, no PSRAM) usage monitor. Displays OpenCode API usage (rolling/weekly/monthly) with bar graphs. Sketch in `opencode_usage/`, config flashed to LittleFS via `scripts/flash-littlefs.ps1`.

## Commands (arduino-cli 1.5.1, installed at `~/bin`)

```bash
arduino-cli compile opencode_usage
arduino-cli upload -p COM13 opencode_usage
powershell -ExecutionPolicy Bypass -File scripts/flash-littlefs.ps1 -Port COM13   # reflash data/config.json to LittleFS
```

- Board: `COM13` (Silicon Labs CP210x). `arduino-cli board list` may show `Unknown` for M5Stack — that's normal; FQBN must be set manually.
- FQBN: `esp32:esp32:m5stack_core:PartitionScheme=no_ota` (in `opencode_usage/sketch.yaml`). Changing the partition scheme changes the spiffs offset — the flash script defaults (`0x210000`/`0x1E0000`) match `no_ota` only.
- Config lives on LittleFS, not in the sketch: edit `opencode_usage/data/config.json` (ssid/password/api_key/interval_s, default 300s) then run the flash script + reset. **config.json contains real secrets — never commit it.**

## Hard RAM/flash constraints (M5Stack Basic, 4MB flash / ~320KB SRAM)

- Largest contiguous heap block is only ~70KB after boot — a 16bpp 320x240 sprite (150KB) **cannot be allocated**. The sketch auto-falls back to 8bpp sprite (`[dbg] draw mode=1`); do not "fix" this by re-adding 16bpp.
- Firmware is at ~83% of the 2MB app partition. Do not add fonts: `efontJA_24` alone is ~744KB and breaks the build (only `efontJA_16` fits alongside the rest).
- All drawing goes through one 320x240 sprite (`drawUI` → `pushSprite`) to avoid flicker. Draw mode 2 (direct to `M5.Display`) is a degraded fallback.

## Library API quirks (verified against installed versions)

- M5GFX 0.2.26 has **no `drawString(x, y, textdatum_t)` overload** — the 4th arg is a font index (`top_right`==2 silently renders with Font2, clipped). Use `setTextDatum(textdatum_t::top_right)` → `drawString` → `setTextDatum(top_left)`. Reset `setTextSize(1)` after scaling.
- ESP32 core 3.3.11 HTTPClient has **no `setInsecure()`**; https with no CA cert is already insecure automatically.
- ArduinoJson 7: `JsonObject` has no `is<>()` — check `!o.isNull()`.
- Brownout detector is disabled via `REG_WRITE(RTC_CNTL_BROWN_OUT_REG, 0)` (USB-power false resets); don't remove without a power note.
- NTP time is UTC (`TZ=UTC0`) so `mktime()` on `resetsAt` works as epoch.

## Device serial debugging (Windows)

- Read boot logs with PowerShell `System.IO.Ports.SerialPort('COM13',115200)`. Boot log prints once per reset; open the port before resetting to catch it.
- To reset: assert `DtrEnable=$true; RtsEnable=$true`, wait ~300ms, then release **both simultaneously** (`DtrEnable=$false; RtsEnable=$false`). Releasing RTS alone (or leaving it low) puts the ESP32 into download mode — symptom: endless `ets Jun 8 2016...` output; recover with `esptool run` (esptool at `%LOCALAPPDATA%\Arduino15\packages\esp32\tools\esptool_py\5.3.1\esptool.exe`).

## Layout constants (320x240)

3 rows × 74px; per row: label+percent at y+2 (percent right-aligned, `setTextSize(1.5)`), bar y+36 h=10 (full width at 100% = x 8..312), countdown at y+52, status line at y=222. Bar/percent color: <70% green `0x07E0`, 70–89% yellow `0xFFE0`, ≥90% red `0xF800`.
