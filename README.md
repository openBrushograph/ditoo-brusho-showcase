# Brushograph × Ditoo Showcase

> 📖 **Visual Guide & Interactive Simulator:** Open [`docs/index.html`](docs/index.html) in any browser for an illustrated walkthrough with live 16×16 pixel screenshots, menu controls, sonification scales, and all 20 TTS voices.

Standalone controller project combining an **openBrushograph** (ESP32 running stock FluidNC) with a **Divoom Ditoo** 16×16 LED matrix for an unattended exhibition showcase.

## Architecture Goal
- **Brushograph Controller (ESP32 #1):** Runs stock FluidNC with G-code stored on its SD card (`$SD/Run`), polled via USB-OTG or UART (`?` status polling, cooldown pauses between loops).
- **Show Controller (ESP32-S3 #2):** Power-cut safe supervisor that loops the Brushograph showcase unattended and drives the Ditoo's 16×16 pixel display over **Bluetooth Low Energy (BLE GATT)** (no sound needed for this showcase).

## Project Layout
- `tools/ble_ditoo_test.py` — Standalone Python BLE GATT probe & test sender for `Ditoo-light` (`11:75:58:24:6E:39`).
- `tools/ble_ditoo_probe2.py` — Targeted `FE EF AA 55` + `0x18` unlock probe verified on `DitooPro-Light` (`B1:21:81:5F:34:53`).
- `firmware/` — Standalone PlatformIO ESP32-S3 firmware driving `DitooPro` (`B1:21:81:5F:34:53`) over BLE GATT (`49535343-*`).
- `firmware_esp32_classic/` — Saved Option 1 standalone PlatformIO ESP32 Dev (`esp32dev`, `/dev/ttyUSB0`) firmware driving **Classic Ditoo (`11:75:58:24:6E:39`)** over Classic BT SPP + A2DP Arcade UI SFX + AVRCP buttons.
- `firmware_esp32_classic_sonify/` — Active Option 1 + 2 standalone PlatformIO ESP32 Dev (`esp32dev`, `/dev/ttyUSB0`) firmware adding **Live Brushograph Sonification** (water-wash bubbles, pot scales, XY glide, Z pressure/velocity) + 6-slot arcade menu (`SONIFY ♫` slot) + `sonify demo` simulator.

## ESP32 Classic Showcase Firmware (`firmware_esp32_classic/`)
Independent PlatformIO project for original ESP32 dev boards (`ESP32-D0WDQ6`, 4 MB flash with `huge_app.csv`) controlling the **Classic Ditoo (`11:75:58:24:6E:39`)** alongside Mikro Wi-Fi (`WiFi.setSleep(true)`):
```bash
pio run -d firmware_esp32_classic -t upload
pio device monitor -d firmware_esp32_classic
```
- **Classic BT RFCOMM SPP Ch.1 + A2DP Source + AVRCP Target (`firmware_esp32_classic/src/`):** Connects directly to `11:75:58:24:6E:39` via `BluetoothSerial` (`SerialBT.connect(addr, 1, ESP_SPP_SEC_NONE, ...)` with SDP fallback) plus `esp_avrc_tg` / `esp_a2d_source` (`a2d=1 avrc=1`), streaming `0x01..0x02` `0x44` frames at `80 ms` (~12.5 FPS) / `40 ms` bursts (~25 FPS) with verified ~99.5%+ ACK lockstep (`373` frames / `371` ACKs).
- **Arcade Multi-Button Controls (AVRCP + SPP):**
  - **5-Slot `MENU` (`#1 RandenTree ↔ #2 Ebuka ↔ #3 Flower ↔ HOME ↔ LOOP`):**
    - **`◀` / `▶` (AVRCP Backward/Forward):** Browse the 5-slot carousel (page dots along bottom row `y=15`).
    - **`Lever` (AVRCP Play/Pause / SPP `0xBD`):** Launch selected painting (`1.2 s` green `►` splash → `HOMING` → `PAINTING`), run 12-step `HOME`, or toggle exhibition `AUTO-LOOP` ON/OFF.
    - **`☼` (Sun, SPP `0x46`):** Toggle between pixel-art icon and real **HTTP G-code blueprint preview** on slots `#1..#3`.
    - **`+` / `−` (`0x09` / AVRCP Vol):** Step Ditoo LED brightness (`25% / 50% / 75% / 100%`) with a 900 ms meter overlay.
  - **During `PAINTING` / `PAUSED`:**
    - **`Lever`:** **Pause (`!`) / Resume (`~`)** (amber `║` `PAUSED` screen preserves painted trail).
    - **`☼`:** **2-press (5 s) Stop & Home** to return cleanly to `MENU`.
    - **`◀` / `▶`:** Safe 1.5 s info peek showing active painting icon + number.
    - **`+` / `−`:** Brightness `25%–100%`.
- **Serial CLI (`/dev/ttyUSB0`, 115200 baud):** Same commands as `firmware/` plus `prev`, `next`, `lever`/`go`, `pause`, `bri <25..100>`, `dry on|off`, `bt`, `a2d [start|stop]`, `audio on|off`, `audio gain <10..100>`, and `sfx <name>`.

## ESP32 Classic Sonification Firmware (`firmware_esp32_classic_sonify/`)
Separate version built on top of `firmware_esp32_classic/` adding real-time **Brushograph Sonification** alongside Arcade UI SFX:
```bash
pio run -d firmware_esp32_classic_sonify -t upload
pio device monitor -d firmware_esp32_classic_sonify
```
- **10-Slot `MENU` (7 Paintings + 3 Controls):**
  - **Slots 1–7:** `/RandenTree_mikro.gcode`, `/ebuka.gcode`, `/flower.gcode`, `/nam.gcode`, `/dusjagr_quad_processed.gcode`, `/tesla_sig_bl.gcode`, `/generative_ribbon.gcode` (custom 16×16 pixel icons + HTTP cyan blueprint toggle on `☼`).
  - **Slot 8 (`HOME`):** 12-step calibration sequence.
  - **Slot 9 (`AUTO-LOOP`):** 25 s exhibition cooldown toggle.
  - **Slot 10 (`SONIFY ♫`):** Cycle `PENTATONIC` (cyan `♫`, green dot) → `RAW_XYZ` (magenta `♫`, yellow dot) → `OFF` (grey `♫`, red dot) even when Mikro is offline.
- **Pot-Aware Musical Mapping (`audio_synth.h`):**
  - `POT_WATER` (`X=0`, `Y<15.5`, `Z<=4`): soft filtered water-rinse noise + periodic upward bubble droplets (`550→1150 Hz`).
  - `POT_C1` Red (`D-minor pentatonic`), `POT_C2` Green (`G-major pentatonic`), `POT_C3` Blue (`C-Lydian` + subtle vibrato), `POT_C4` Magenta (`A-minor high`), plus a 2-note pot-dip chime on entry, subtle XY bristle friction, and silent fade-out on brush lift (`Z > 2.5 mm`).
  - `SONIFY_RAW_XYZ`: continuous `220..880 Hz` pitch tracking `X`, harmonic interval tracking `Y`, amplitude from `Z` pressure + XY speed.
  - `ST_HOMING`: rising triangle homing pulse (`260..520 Hz`) on each step `1..12`.
- **Safe CLI Additions:** `sonify on|off`, `sonify mode <0|1|2>`, `sonify gain <10..100>`, `sonify demo` (12-second virtual Brushograph audio walkthrough with zero CNC motion), `sonify stop`, `say [list|random|0..19]`, and `voice on|off|gain <10..100>`.
- **Embedded Multilingual TTS Statements (`voice_clips.h`):** 20 pre-synthesized Piper neural-TTS + `espeak-ng` + `ffmpeg` FX voice statements (Žižek Slovenian-English with nasal sniff, German, Finnish, Indonesian, French, Spanish, Latin, compressed as 11,025 Hz 4-bit IMA-ADPCM, ~457 KB in flash) triggered on Boot, Launch, Home, Water/Color Dips (28 s cooldown), Pause, Stop, Done, and on-demand by pressing `☼` while on menu slots 4–6 (`HOME` / `AUTO-LOOP` / `SONIFY`).

## ESP32-S3 Showcase Firmware (`firmware/`)
Build and flash via PlatformIO:
```bash
pio run -d firmware -t upload
pio device monitor -d firmware --rts 0 --dtr 1
```
*(If flashing over the native ESP32-S3 USB-JTAG port `/dev/ttyACM0`, tap the board's physical `RST` button once after upload if `esptool`'s software reset does not kick it out of download mode.)*

### Showcase States & 16×16 Visuals (`firmware/src/visuals.h`)
No random auto-switching visuals — the DitooPro display exclusively tracks the Brushograph showcase state machine (`firmware/src/main.cpp`):
1. **`BOOT` (4 s startup animation):** Animated Brushograph **`B`** monogram sweep with a yellow brush tip, 4-color Brusho watercolor stripe, and live bottom connection bar (`BLE` blue, `Wi-Fi` amber→green, `CNC` amber→green).
2. **`CONNECT` (Connection Dashboard):** Shown whenever Mikro Wi-Fi or FluidNC Telnet `:23` is connecting/offline — animated Wi-Fi arcs above 3-stage `BLE | Wi-Fi | CNC` status blocks.
3. **`READY` (Standby):** Calm Brushograph **`B`** logo + pulsing gold `☼` Sun icon, 5-pot color strip, `BLE | Wi-Fi | CNC` green status bar, and top-left queued file dots (`1..3`).
4. **`SELECT` (5 s `☼` File-Selector & Countdown):** Displays the selected painting's 16×16 pixel-art preview icon (`1` RandenTree, `2` Ebuka, or `3` Flower), top-left painting digit (`1..3`), top-right live countdown (`5..1`), and a shrinking bottom progress bar. Pressing `☼` again switches to the next painting and resets the 5 s timer; leaving it on the same painting for 5 s starts Homing & Painting!
5. **`HOMING` (12-step Mikro sequence):** Navy screen with centered `H`, animated converging arrows toward `(X0, Y0)`, live white gantry position dot, and a yellow step progress bar (`1..12`).
6. **`PAINTING` (Live Brushograph tracker, 5-Pot Colors & Dark-Grey G-Code Preview):**
   - Maps Mikro's physical `64 × 105 mm` workspace (`X: 0..64 mm` → `x=1..14`, `Y: 15..105 mm` → `y=13..1`, and bottom pot strip `Y < 15 mm` → `y=14`).
   - **Dark-Grey G-Code Preview:** When FluidNC is `IDLE`, the ESP32-S3 fetches the 3 playlist G-code files via HTTP (`192.168.0.1:80`) and pre-rasterizes planned strokes in dark grey behind the live painting.
   - **5-Pot Color Detection & Bottom Palette Tray (`y=14`):** Detects dips into Mikro's bottom row (`Water` `X=0` light blue, `C1` `X=17` magenta-red, `C2` `X=33` electric blue, `C3` `X=49` emerald green, `C4` `X=63` orange when `Y < 15.5 mm` and `Z <= 4.0 mm`), paints subsequent strokes in that pot's color, and highlights the loaded pot (`2 px` wide vs `1 px`) in row `y=14`.
   - **Live Brush Head & Progress:** Bright yellow pixel when painting/dipping (`Z <= 2.5 mm`), crisp white pixel when lifted, top-right painting dots (`1..3`), and bottom green SD progress bar (`SD:pct`).
   - **Stop-Confirm Overlay (1st `☼` tap during `PAINTING`):** Displays a red/amber Stop square (`■`) with a `5..1` countdown while continuing to track brush strokes underneath.
7. **`STOPPING` (2nd `☼` tap within 5 s):** Sends Feed Hold (`!`) + Soft Reset (`0x18`) to stop the SD card run cleanly, then triggers the 12-step `HOMING` sequence and returns to **`READY`**.
8. **`DONE` (~3.5 s completion pause):** Green/white checkmark over the finished painting icon before advancing the queue to the next painting (`1 -> 2 -> 3 -> 1`).
9. **`ALARM`:** Flashing red `!` on FluidNC `ALARM`.

## Stage 2: FluidNC Wi-Fi Bridge & Mikro Showcase Workflow (`firmware/src/fluidnc_client.h`)
- **Wi-Fi + BLE Coexistence:** Connects STA to AP `"mikro"` (password `"12345678"`) with `WiFi.setSleep(true)` alongside NimBLE (`DitooPro-Light`).
- **Empirical Mikro Connection Findings:**
  - Mikro FluidNC AP gateway is `192.168.0.1` (ESP32-S3 receives `192.168.0.2`).
  - **Telnet port `23`** connects directly (WebSocket `:81` kept as automatic fallback), polling `?` every 250 ms during `RUN`/`HOMING` (500 ms otherwise) and listing SD card G-code files via `$SD/List` (zero-byte `SIZE:0` files filtered out).
  - **HTTP Preview Port `80`:** Fetches G-code previews strictly while FluidNC is `IDLE` (auto-pauses if a painting or homing starts).
- **Curated 3-Painting Playlist (`PLAYLIST` in `firmware/src/main.cpp`):**
  1. `/RandenTree_mikro.gcode` (`RandenTree`)
  2. `/ebuka.gcode` (`Ebuka`)
  3. `/flower.gcode` (`Flower`)
- **Mikro Homing Sequence (runs automatically before each painting on `☼` press):**
  `$X` → `G10 P0 L20 X0 Y0 Z0` → `G90` → `G1 Z10 F800` → `G1 X74 Y115 Z17 F800` → `G1 X0 Y0 Z15 F800` → `G10 P0 L20 X0 Y0 Z10` → `G1 Z8 F600` → `G1 Z10 F600` → `G1 X-4 Y-4 F1000` → `G1 X-2 Y-2 F1000` → `G10 P0 L20 X0 Y0 Z10`, waiting cleanly for FluidNC `ok` + `IDLE` before sending `$SD/Run=...`.
- **Safe-by-Default Boot:** `AUTO_LOOP_ON_BOOT` is `false` so motors never move until you press `☼` (or enable `loop on` over serial).
- **USB Serial CLI (`/dev/ttyACM0`, 115200 baud):**
  - `sun` / `next` — Trigger the same Info → Home → Run flow as pressing `☼`
  - `select <1|2|3>` — Cue painting #1, #2, or #3 as next up
  - `home` — Run the 12-step Mikro homing sequence only
  - `stop` — Emergency stop & soft reset (`!` + `0x18` + `$X`)
  - `preview` / `preview reload` — Print cached 16×16 ASCII previews or trigger reload while `IDLE`
  - `list` — Refresh `$SD/List`
  - `status` — Print Wi-Fi, showcase state, FluidNC state/position, queued painting, and indexed SD files
  - `run <idx|path>` — Run any indexed SD file directly via `$SD/Run=...`
  - `loop on` / `loop off` — Enable/disable unattended 25 s cooldown looping between the 3 paintings
  - `hold` (`!`) / `resume` (`~`) / `unlock` (`$X`)

### DitooPro Physical Button Controls (BLE GATT Empirical Findings)
Sniffed across all physical keys on `DitooPro-Light` (`49535343-1e4d-4bd9-ba61-23c647249616` TX & `49535343-aca3-481c-91ec-d85e28a60318` CTRL):
- **`☼` (Sun, `0x04 0x46 0x55`) — works reliably over BLE GATT:**
  - **When `READY`:** Opens the **5 s `SELECT` selector** showing the queued painting (`#1`/`#2`/`#3`) + countdown `5..1`.
  - **During `SELECT`:** Pressing `☼` cycles to the next painting (`1 → 2 → 3 → 1`) and resets the 5 s countdown; staying on one painting for 5 s starts `HOMING` → `PAINTING` (brightness `0x74` restore is deferred `1.8 s` so rapid taps never collide with the `1.0 s` `0x46` echo guard).
  - **During `PAINTING`:** Pressing `☼` once arms a **5 s Stop & Home confirmation** (red `■` + `5..1` countdown). Pressing `☼` a **2nd time within 5 s** stops the SD card run (`!` + `0x18`), runs the 12-step Mikro homing sequence, and returns to **`READY`**; if 5 s elapse without a 2nd press, painting continues uninterrupted.
  - **During `ALARM`:** Sends `$X` unlock to FluidNC.
- **BLE Refresh & Override Burst (`main.cpp`):** Sends `20`-byte / `2 ms` GATT chunks at `100 ms` steady-state (~10 FPS, verified `0x33` ACK lockstep) and `55 ms` bursts for `1.2 s` after BLE unlock, `☼` presses, or `0x74` brightness writes to overwrite built-in DitooPro OSD bars immediately (note: `64`-byte chunks overflow ISSC BLE RX and yield `0` ACKs). Visual animation steps stay decoupled at `180 ms`.
- **`+` / `−` / `◀` / `▶` / `Lever` / `M`:** Do **not** emit BLE GATT notifications when disconnected from Classic BT (those keys use Classic SPP/AVRCP).

## Empirical BLE GATT Bench-Test Findings

### 1. Classic `Ditoo-light` (`11:75:58:24:6E:39`)
- **LE Discovery (`AddressType=public`):** Advertised as `Ditoo-light` / `Ditoo-audio` (`RSSI: -56..-64`, `UUIDs: []` during fresh LE scan).
- **Linux BlueZ / `gatttool` behavior:** Even after `bluetoothctl remove 11:75:58:24:6E:39`, BlueZ `Device1.Connect()` fell back to Classic BR/EDR (`< ACL`) with **0** GATT characteristics exposed, and `gatttool -t public -b 11:75:58:24:6E:39` timed out attempting an LE connection (`-t random` also timed out). Classic Ditoo appears to use BLE only as a non-connectable beacon (or refuses raw Linux BLE GATT), requiring Classic RFCOMM SPP Ch.1.

### 2. `DitooPro-Light` (`B1:21:81:5F:34:53`)
- **Connection (`hcitool con`):** Connected cleanly over pure BLE (`< LE B1:21:81:5F:34:53 state 1 lm CENTRAL`, `ServicesResolved=True`, **MTU = 517**).
- **Primary GATT Service:** `49535343-fe7d-4ae5-8fa9-9fafd205e455` (ISSC Transparent UART)
  - `49535343-aca3-481c-91ec-d85e28a60318` (`char0007`) — `write`, `notify`
  - `49535343-6daa-4d02-abf6-19569aca69fe` (`char000a`) — `read`
  - `49535343-8841-43f4-a8d4-ecbe34729bb3` (`char000c`) — `write-without-response`, `write` *(target used for writes)*
  - `49535343-1e4d-4bd9-ba61-23c647249616` (`char000e`) — `write-without-response`, `notify`
- **Solved BLE GATT Protocol (`tools/ble_ditoo_probe2.py`):**
  - Classic `0x01..0x02` framing over `char000c` (`49535343-8841-43f4-a8d4-ecbe34729bb3`) was ignored (`0` ACKs), even with `StartNotify` enabled.
  - **Working Framing (`FE EF AA 55`):**
    ```text
    FE EF AA 55  <len:u16_le>  <seq:u16_be>  00 00 00  <payload...>  <crc:u16_le>
    ```
    - `len = len(payload) + 7` (covers `seq(2) + pad(3) + payload(N) + crc(2)`)
    - `crc = sum(len_bytes + seq_bytes + 00_00_00 + payload) & 0xFFFF`
    - **Session Unlock Requirement:** Subscribe to notifications (`StartNotify`) on `char000e` (`49535343-1e4d-4bd9-ba61-23c647249616`), send `0x18` (`cmd_set_datetime`) with `seq = 0x0001`, then send subsequent commands with `seq_hi = 0x01` (`0x0102`, `0x0103`, `0x0104`, …) written to `char000c` (`type=command`, chunked cleanly at 20 bytes / 20 ms).
  - **Verified Live ACKs on `char000e`:**
    - `get_alarms(0x42)` (`seq=0x0102`): returned `01 09 00 04 33 55 02 00 00 00 97 00 02` + full 108-byte `04 42 55` 10-slot alarm dump.
    - `brightness(100)` (`seq=0x0102`): returned `01 09 00 04 33 55 02 00 00 00 97 00 02`.
    - `lamp_green(0,255,0)` (`seq=0x0103`): returned `01 09 00 04 33 55 03 00 00 00 98 00 02` + `01 06 00 04 31 55 64 f4 00 02`.
    - `crosshair(0x44)` (`seq=0x0104`, 98 bytes): returned `01 09 00 04 33 55 04 00 00 00 99 00 02`.
    - *(Note: `04 33 55 <seq_lo> 00 00 00` acknowledges each BLE sequence counter.)*
