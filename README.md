# 🟢 Rotary Life Counter

A full-featured, open-source **Magic: The Gathering (Commander)** and tabletop game life counter running on round **ESP32-S3** rotary-dial touchscreen hardware — supporting single-device tabletop play, wireless **ESP-NOW multi-device sync**, and an embedded **phone web app** for players without a device.

This is a non-commercial hobby project. Contributors are not associated with any company.

> [!Note]
> Full disclosure: this project was developed with the help of generative AI.

---

## ✨ Features

### ⚔️ Magic: The Gathering & Commander Gameplay
- **1 to 6 Players** — single-device tabletop layouts (radial / centric / tabletop orientations) or synced multi-device matches.
- **Rotary Life Tracking (`-999` to `999`)** — tactile dial adjustment with live +/- delta preview, multi-player simultaneous selection, quick undo, and automatic elimination (skull overlay + victory confetti celebration).
- **Commander Damage & Combat Tools** — per-opponent commander damage tracking, drag-to-attack vector overlay, and damage-to-all shortcuts.
- **Commander Mechanics & Counters** — Monarch (with draggable crown token & end-of-turn draw reminder), Initiative, Day/Night toggle, Poison, Storm, Commander Tax, Partner Tax, Experience, and a 6-color Mana Pool.
- **Table Utilities** — D20 dice roller, random first-player roulette animation, and full match event/damage log.

### 📡 Wireless Device Sync (ESP-NOW Multiplayer)
- **Fully functional peer-to-peer multi-device sync** — no router or internet required at the table.
- **True Tabletop Perspective** — every synced device displays all life totals upright facing the player holding it, automatically rotating the table so your seat (`YOU`) is at the bottom and opponents match their physical positions around the table.
- **Active-Turn Mako Energy Ring** — a luminous perimeter border ring sweeps around the screen (with matching bezel LEDs on K718 hardware) whenever it is your turn.
- **Real-Time Table State** — synchronizes life totals, commander damage, turn passing, timers, player names, commanders, deck ownership, and cached commander artwork across all connected devices, with automatic channel scanning and host-controlled match start.

### 📱 Phone Web App (Join Without a Device)
- **Play From Any Phone Browser** — players who don't have a physical Rotary Life Counter can join a live ESP-NOW match straight from their phone with the **exact same round rotary UI** (embedded WebAssembly served directly from the Host device).
- **QR Code Join (LAN or Offline Hotspot)** — opt in via **`+ Phones`** on the Host lobby or mid-match from `Settings → Table Sync`. Automatically serves over your local Wi-Fi router or creates a temporary offline hotspot with captive portal and scannable on-screen QR code, including offline commander art relay from the Host's flash storage.

### 🖼️ Player Profiles & Automatic Commander Art Caching
- **Saved Player Profiles & Decks** — store player names, owned commanders, and borrowed-deck assignments directly on the device.
- **Scryfall Integration & Local Art Cache** — search commanders via Scryfall and automatically download and cache commander art crops locally to SPIFFS (up to 128 images pre-cached via PSRAM) to render behind each player's panel — even completely offline.

### ⏱️ Timers & Clocks
- **Per-Player Chess Clock** (`30m` / `40m`) — automatic turn-based countdown with final-minute haptic warnings.
- **Blitz Mode** — fast per-turn countdown paired with breakable `+30s` hourglass tokens.
- **Stopwatch & 1P Turn Timer** — elapsed turn/game tracking (`H:MM`) for both multiplayer and solo tracking.

### 📊 Match Data Tracking & Two-Way Google Sheets Sync
- **Automatic Match History** — records match duration, turn count, starting turn order (`1st`–`4th`), elimination order, player win rates, and commander win rates locally on the device.
- **Two-Way Google Sheets Sync (`google_sheets_sync.gs`)** — syncs `Matches`, `Overall` (including Bayesian Top 3 Commanders and Win Rate by Turn Order), and authoritative `Decks` ownership tables, with duplicate/invalid match cleanup.
- **Zero-Touch Boot Sync** — automatically connects to previously saved Wi-Fi networks at boot, syncs stats, pre-caches any new commander art, checks for firmware updates (with a live progress pill on the Home Screen), and powers Wi-Fi back off once complete to maximize battery life.

### 🔊 Hardware, Battery & Over-the-Air Updates
- **Dual-Board Auto-Detecting Firmware** — a single binary automatically detects hardware at boot:
  - **Waveshare `JC3636K518`** — LRA haptics (`DRV2605`).
  - **Guition `JC3636K718C_I`** — ERM haptics (`DRV2605`), 13× WS2812B RGB bezel LED ring, and PCM5100A I2S speaker with embedded sound effects and rotary volume control.
- **1-Tap Over-the-Air (OTA) Updates** — automatic GitHub release checks with an on-screen update badge and 1-tap HTTPS pull-OTA installer, plus local HTTP push-OTA fallback.
- **Battery & Responsiveness Optimizations** — instant auto-dim wake-through input (the very first tap selects a player and the very first dial turn adjusts life while dimmed), Home Screen live battery pill, dedicated Sleep Charge mode, event-driven touch/encoder wakeups, dynamic 80/240 MHz CPU scaling, DRV2605 haptics standby, and ESP32-S3 light sleep.

---

## 🌐 Live Browser Simulator

Try the **actual C firmware** compiled to WebAssembly directly in your browser (desktop or mobile) with dual-board `K518` / `K718` switching, LED ring glow, audio SFX, and haptic feedback:

👉 **https://sadekobe.github.io/rotary-life-counter/**

---

## 🛠️ Installation & Updates

### Prebuilt Releases (OTA or Flash)
Download the latest `rotary-life-counter.bin` from **[GitHub Releases](https://github.com/SadekOBE/rotary-life-counter/releases/latest)**. Once flashed, future updates can be installed directly on the device via **OTA Update** whenever connected to Wi-Fi.

> [!Warning]
> Installation is at your own risk; contributors take no responsibility for failed installations or damaged devices.

---

## ⚙️ Supported Hardware

A single firmware binary auto-detects and supports both 1.8" round rotary ESP32-S3 boards:

| Feature | Waveshare `JC3636K518` | Guition `JC3636K718C_I` |
|---|---|---|
| **MCU / Memory** | ESP32-S3 (240 MHz), 16 MB Flash, OPI PSRAM | ESP32-S3 (240 MHz), 16 MB Flash, OPI PSRAM |
| **Display & Touch** | 1.8" 360×360 round ST77916 + CST816S | 1.8" 360×360 round ST77916 + CST816S |
| **Haptics** | TI DRV2605 (LRA motor) | TI DRV2605 (ERM motor) |
| **RGB LED Ring** | — | 13× WS2812B addressable bezel ring |
| **Speaker Audio** | — | PCM5100A I2S DAC + embedded WAV SFX |

- Waveshare wiki reference: https://www.waveshare.com/wiki/ESP32-S3-Knob-Touch-LCD-1.8

---

## 🔧 Building & Flashing

### Using `arduino-cli`
Install [arduino-cli](https://docs.arduino.cc/arduino-cli/installation/) and the pinned ESP32 core and libraries:

```bash
arduino-cli core update-index --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core install esp32:esp32@3.3.12 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli lib install lvgl@8.3.11
arduino-cli lib install ESP32_Display_Panel@1.0.0
arduino-cli lib install ESP32_IO_Expander@1.0.1
arduino-cli lib install esp-lib-utils@0.1.2
arduino-cli lib install TJpg_Decoder@1.1.0
```

**Compile** (using the custom OTA + SPIFFS partition table in `knobby/partitions.csv`):
```bash
arduino-cli compile \
  --fqbn "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,USBMode=hwcdc,CDCOnBoot=cdc,FlashMode=qio,PartitionScheme=custom" \
  knobby
```

**Flash** (replace `{port}` with your device's serial port from `arduino-cli board list`):
```bash
arduino-cli upload \
  --fqbn "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,USBMode=hwcdc,CDCOnBoot=cdc,FlashMode=qio,PartitionScheme=custom" \
  -p {port} \
  knobby
```

---

## 🕹️ Local Simulators & Screenshots

You can test and inspect the Rotary Life Counter UI on your PC without hardware using the simulators in `sim/`.

### Web Simulator (WASM) 🌐
Runs the **actual C firmware** compiled to WebAssembly in your browser:
- **Build & pack embedded phone-join assets:** `make -C sim embed` (requires [Emscripten](https://emscripten.org/))
- **Run local server:** `make sim-web-run` (or `./sim-web.sh`), then open `http://localhost:8000/sim/index.html`

### Native PC Simulator 💻
- **Run interactive SDL2 simulator:** `make sim` (or `./sim.sh`)
- **Controls:** Left Click (Touch), Mouse Wheel / Left & Right Arrows (Rotary Dial), Up/Down Arrows or `L`/`R` (Swipes)

### Headless Screenshot Generator 📸
Renders circular-masked PNG screenshots matching `K518` or `K718` hardware:
```bash
make -C sim knobby_sim
./sim/knobby_sim --board k718 --screen 4p --espnow-seat 0 --life 40,34,28,19
./sim/knobby_sim --help
```

---

## 🧑‍🤝‍🧑 Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) and [PROJECT.md](PROJECT.md) for engineering invariants, hardware pinouts, and release workflow details.

---

## 🙏 Credits & Acknowledgements

Rotary Life Counter was originally forked from and inspired by the open-source **[Knobby MTG Life Counter](https://github.com/knobby-mtg/knobby-mtg-life-counter)** project. Huge thanks to the original Knobby creators and contributors for laying the hardware, LVGL, and simulator foundation that made this project possible.
