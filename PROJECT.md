# Rotary Life Counter — `PROJECT.md`

> Living engineering handoff & architecture reference for **Rotary Life Counter** (internal sketch/source folder: `knobby/`). Keep this file updated after every firmware release or Google Apps Script change so any agent or developer can resume work with full context.

---

## 1. Current Status & Production Endpoints

| Item | Current Value |
|---|---|
| **Public Product Name** | Rotary Life Counter |
| **Current Firmware** | **v0.66** (`KNOBBY_FW_VERSION_NUM 66`, `KNOBBY_FW_VERSION "v0.66"` in `knobby/knobby_ota.h`) |
| **Google Sheets Script** | `google_sheets_sync.gs` (latest: 60-bit random `M-XXXX-XXXX-XXXX` MatchIDs + two-way multi-device sync + legacy dedup + invalid-match filter + Turn Order stats + auto-rebuild on Sync) |
| **GitHub OTA Repo** | `SadekOBE/rotary-life-counter` |
| **OTA Manifest URL** | `https://raw.githubusercontent.com/SadekOBE/rotary-life-counter/refs/heads/main/manifest.json` |
| **OTA Release Binary** | `rotary-life-counter.bin` |
| **Google Sheet (`MTG Stats`)** | `https://docs.google.com/spreadsheets/d/1c1WV1cPoXaz8qBZWixyXpoX_12AYXG0BgbJVjjduado/edit` |
| **Target Toolchain** | Arduino CLI / ESP32 Core `3.3.12`, LVGL `8.3.11`, zero new external libraries |

---

## 2. Hardware & Dual-Board Architecture

A **single auto-detecting ESP32-S3 binary** runs on both supported hardware revisions. At boot, `board_detect()` (`knobby/board_detect.c`) probes the CST816S touch controller (`0x15`) on each candidate's I2C pins (`board_k518` first, then `board_k718`), falling back to `board_k518` if detection fails.

| Capability | Legacy: Waveshare `JC3636K518` | New: Guition `JC3636K718C_I` |
|---|---|---|
| **MCU / Flash / PSRAM** | ESP32-S3, 16 MB Flash, OPI PSRAM | ESP32-S3, 16 MB Flash, OPI PSRAM |
| **Display & Touch** | 360×360 round ST77916 + CST816S | 360×360 round ST77916 + CST816S |
| **Haptics (`DRV2605`)** | LRA motor (`is_erm = false`) | ERM motor (`is_erm = true`) |
| **RGB LED Ring** | None (`led_pin = -1`, safe no-op) | 13× WS2812B on `GPIO0` (native RMT driver) |
| **Speaker Audio** | None (`i2s` pins `-1`, safe no-op) | PCM5100A I2S DAC (`BCK=3, WS=45, DOUT=42, MUTE=46`) |

### Custom Partition Table (`knobby/partitions.csv`)
- `nvs`: `0x9000` (20 KB)
- `otadata`: `0xe000` (8 KB)
- `app0` (`ota_0`): `0x10000` (`0x640000` = 6.25 MB)
- `app1` (`ota_1`): `0x650000` (`0x640000` = 6.25 MB)
- `spiffs`: `0xc90000` (`0x360000` = 3.375 MB — stores profile/match DB and cached Scryfall commander art)
- `coredump`: `0xFF0000` (64 KB)

---

## 3. Repository & Codebase Map

| Path | Responsibility |
|---|---|
| `google_sheets_sync.gs` | Google Apps Script Web App (`doGet` / `doPost` + `Knobby Sync` Sheet menu) for two-way sync of `Matches`, `Overall`, and `Decks`. |
| `manifest.json` | GitHub OTA manifest schema (`version`, `label`, `notes`, `bin_url`). |
| `knobby/knobby.ino` | Arduino entry point, setup/loop, dynamic 80/240 MHz CPU scaling, idle/activity loop. |
| `knobby/board_detect.c/.h`, `board_pins.c` | Runtime dual-board I2C probe (`K518` vs `K718`) and pin tables. |
| `knobby/knobby_ota.h/.cpp`, `ota_config.h` | Firmware version macros, GitHub manifest checker, HTTPS pull-OTA, local HTTP push-OTA. |
| `knobby/knobby_net.h/.cpp`, `src/core/net_sync.h` | ESP-NOW table multiplayer transport, state/commander/art packets, TX power & beacon tuning. |
| `knobby/knobby_scryfall.h/.cpp`, `sheets_config.h` | Wi-Fi HTTP/HTTPS worker, Scryfall card search + art JPEG/PNG download (`stb_image.h`), PSRAM pre-cache queue (`MAX_PRECACHE_QUEUE = 128`), Google Sheets POST client. |
| `knobby/knobby_audio.h/.cpp`, `knobby_sfx_data.h` | Native ESP32-S3 I2S PCM WAV SFX player (PCM5100A on K718, 22.05 kHz mono upsampled 2× to 44.1 kHz stereo, priority-aware preemption, safe no-op on K518). |
| `knobby/knobby_haptics.h/.cpp` | Native TI DRV2605 driver (LRA on K518, ERM on K718). |
| `knobby/knobby_leds.h/.cpp` | Native RMT WS2812B 13-LED ring driver (K718 only). |
| `knobby/knob.c/.h` | Top-level LVGL UI bootstrap, global rotary/swipe/touch routing, and generic dispatch to `game_registry`. |
| `knobby/src/core/` | Shared platform core: `game_registry.c/.h` (`game_mod_t` plugin registry), `welcome.c/.h` (dial-scrollable Home Screen game carousel, battery pill, boot sync pill), `settings.c/.h`, `hw.c/.h`, `storage.c/.h`, `knobby_kb.c/.h`, `intro.c/.h`, `types.h`, `ff6_theme.h`, `ff6_sprites.h`, `bolas_boot_img.h`, `net_sync.h`. |
| `knobby/src/mods/mtg/` | Isolated **Magic: The Gathering** game mod: `mtg_mod.c/.h` (`game_mod_t` descriptor & Home emblem), `game.c/.h`, `profiles.c/.h`, `ui_mp.c/.h`, `ui_1p.c/.h`, `ui_player_menu.c/.h`, `game_mode.c/.h`, `timer.c/.h`, `mana.c/.h`, `dice.c/.h`, `damage_log.c/.h`, `rename.c/.h`. |
| `knobby/src/mods/root/` | Isolated **Root** board game mod: `root_mod.c/.h` (`GAME_ID_ROOT = 2` descriptor & woodland Home emblem), `root_art.c/.h` (all 13 factions locally embedded offline as `160×108` 8-bit paletted RGB565), `root_game.c/.h` (saved player roster & `/mod_root.dat` SPIFFS persistence, ADSET Steps A–D, turn/win/turn-order tracking), `root_ui.c/.h` (Hub, Players, ADSET wizard, Draft cards, Gameplay screen with faction art background, Menu, Winner, Stats). |
| `knobby/src/mods/README.md` | Developer guide & checklist for adding new isolated game mods under `knobby/src/mods/<game>/`. |
| `knobby/lv_conf.h`, `src/fonts/` | LVGL 8.3.11 config and shared enabled fonts. |
| `sim/` (`sim_main.c`, `sim_sdl2.c`, `sim_web.c`, `sim_stubs.c/.h`, `Makefile`) | Dual-board (`--board k518` / `--board k718`) headless, SDL2 desktop, and Emscripten WASM simulator sharing the real C firmware UI; `Makefile` auto-discovers `knobby/src/core/*.c` and `knobby/src/mods/*/*.c`. |

---

## 4. Core Subsystems & Invariants (Do Not Break)

### 4.1 ESP-NOW Multiplayer & Battery Optimization
- **250-Byte Packet Ceiling**: `knobby_net_packet_t` is guarded by `static_assert(sizeof(knobby_net_packet_t) <= 250)` in `knobby/knobby_net.cpp`. Never exceed 250 bytes on any ESP-NOW struct (`net_sync_commanders_t` is 189 bytes and carries `borrowed_mask` for 2-way deck ownership).
- **Host-Only Start Match**: `NET_SYNC_MATCH_STARTED_BIT = 0x80u` is packed into `day_night`. Joiners see a non-clickable `Wait for Host` / `Wait Host` indicator and auto-transition into `screen_multiplayer` when the Host starts.
- **Host Setup Flow (`host_setup_pending`)**: Clicking **Host** opens player count & timer configuration first; ESP-NOW room opens with clean seats only after the Host confirms and taps **Open Room** (prevents joiners from seeing stale seats from a previous game).
- **ESP-IDF Radio Teardown Order (`knobby_net_radio_down()`)**: Always tear down in strict order: `esp_now_unregister_recv_cb()` → `esp_now_deinit()` → `knobby_wifi_set_enabled_esp(false, NULL, NULL)`.
- **Art Queue Cleanup (`art_clear_all_queues()`)**: Must call `art_tx_reset(); art_rx_reset();` (do **not** recurse into itself—that caused the v43 crash on New Game / Back).
- **Battery Optimizations (v41+)**:
  - Dynamic CPU scaling (`80 MHz` idle / `240 MHz` active) in `knobby/knobby.ino`.
  - TX power set to `WIFI_POWER_11dBm` during ESP-NOW table play, restored to `WIFI_POWER_19_5dBm` for router Wi-Fi (`knobby_net.cpp`).
  - `NET_SYNC_IDLE_MAX_MS = 45U` and `KNOBBY_NET_BEACON_MS = 12000UL` (12 s background beacon).
  - `activity_kick()` fires automatically on local turn start in `net_sync_apply_state()` (`src/game.c`) so the active player's screen wakes immediately.

### 4.2 Turn-Order Tracking (`1st`–`4th`)
- `match_initial_first_player` (`src/game.c`) tracks which seat went 1st in the match and is used by `game_get_seat_turn_order()` and `game_get_finish_turn_orders()`.
- **Must be set** via `game_set_initial_first_player()` on:
  - Roulette spin, landing, and match start (`player_select_anim_cb`, `start_player_selection_animation`, `start_synced_player_selection_animation`).
  - `net_sync_apply_state()` **only** when `epoch_newer > 0 || in->turn_number <= 1` (never overwrite on Turn 2+ when the initial first player is eliminated and `turn_starting_player` advances to the next alive seat).
- `reset_game_state()` and `epoch_newer > 0` must both reset `match_initial_first_player = 0` and `elim_order_count = 0`.
- On the device, `profiles.c` stores all-time `T|pos|games|wins` totals from Sheets in static RAM (`synced_to_games[4]`, `synced_to_wins[4]`, `has_synced_to`) to avoid changing `sizeof(db)` / SPIFFS binary layout, falling back cleanly to `db.match_place_turn_order` before a Sync.

### 4.3 Google Sheets Two-Way Sync (`google_sheets_sync.gs`)
- **Tabs**:
  - `Matches`: 22 columns (`MatchID`..`Place4TurnOrder`).
  - `Overall`: Auto-rebuilt on every `doPost()` via `rebuildOverallSheet_(ss, allMatches)`. Contains summary metrics, **Top 3 Commanders (3+G, Bayesian 25% prior)**, **Win Rate by Turn Order (`1st`–`4th`)**, **Player Leaderboard**, and **Commander Leaderboard**.
  - `Decks`: Authoritative `Player | Commander` ownership table (auto-seeded once from majority-owner history if empty).
- **Compact Pipe Response (`buildCompactResponse_()`)**:
  - `OK|<total_matches>`
  - `M|<dur>|<turns>|<winner_idx>|<pc>|<winner>|<wcmdr>|<p1>|<c1>...|<to1>|<to2>|<to3>|<to4>` (newest 40 matches)
  - `P|<name>|<games>|<wins>` (top 32 players)
  - `C|<name>|<games>|<wins>` (top 32 commanders)
  - `T|<pos>|<games>|<wins>` (all-time turn-order stats, `pos` = 1..4)
  - `D|<player>|<commander>` (up to 120 owned decks)
- **Data Integrity Guards**:
  - `isValidMatch_(m)`: Rejects matches where `Winner` is not in `P1..P6`, or where `WinnerCommander` is recorded alongside seat commanders but doesn't appear in the game or conflicts with the winner's own seat commander.
  - `makeMatchFingerprint_(m)` + `cleanMatchesSheet_(sh)`: Seat-order-independent fingerprint (`duration + winner + sorted player:commander` pairs; adds `turns + date` if `duration === 0`). Removes invalid and duplicate rows bottom-up, keeping the most complete row (preferring populated `WinnerTurnOrder`). Runs on both `rebuildAllMenu()` and `doPost()`.
  - **Number Formatting**: `rebuildOverallSheet_()` explicitly applies `"0"` to all `Total Matches`, `Games`, and `Wins` ranges, `"0.0"` to `Avg Turns`, and `"0%"` / `"0.0%"` to rate columns so `Wins` can never inherit `%` formatting.
- **Clean-Sync Deck Ownership Gate (`db.defaults_v3_applied` in `profiles.c`)**:
  - `< 4`: legacy knob → pull-only (does not upload potentially polluted local decks).
  - `4`: synced clean with authoritative `Decks` tab.
  - `5`: dirty after locally adding a genuinely new owned commander → uploads owned decks on next Sync, then resets to `4`.

### 4.4 Scryfall Art Pre-Cache & LVGL Constraints
- `MAX_PRECACHE_QUEUE = 128` allocated in PSRAM (`knobby_scryfall.cpp`). `precache_art_t` and `precache_q` **must** remain declared above `knobby_scryfall_init()`.
- **Enabled LVGL Montserrat Fonts (`knobby/lv_conf.h`)**: ONLY `12`, `14`, `16`, `22`, `32` (plus custom files in `knobby/src/fonts/`: bold `36/44/56/116`, regular `48`, mana icons `16`). Using any other `lv_font_montserrat_*` size (e.g., `10`, `18`, `20`, `24`) will fail to compile. Note: custom `lv_font_montserrat_bold_56` is a numeric subset (`space, +, -, 0-9, =`) and does **not** contain `%`; use `lv_font_montserrat_32` (or `12/14/16/22`) whenever rendering `%` or text.
- **External Libraries**: None beyond ESP32 Core `3.3.12` built-ins, already-installed libraries (`lvgl 8.3.11`, `ESP32_IO_Expander`, `ESP32_Display_Panel`, `esp-lib-utils`, `TJpg_Decoder`), and single-header `stb_image.h` (`https://raw.githubusercontent.com/nothings/stb/master/stb_image.h`).

### 4.5 Working with the Modular Structure (`src/core/` & `src/mods/`)

The firmware is intentionally split into **three isolated layers** so adding or updating one game never breaks another game:

```text
knobby/
├── knobby.ino, knob.c/.h, knobby_*.cpp/.h   # Hardware drivers (display, encoder, Wi-Fi/SPIFFS, ESP-NOW, LEDs, audio, haptics, OTA)
└── src/
    ├── fonts/                               # Shared LVGL custom fonts
    ├── core/                                # Shared platform UI & services (game-agnostic)
    │   ├── game_registry.h/.c               # Plugin vtable (game_mod_t) & Home carousel roster
    │   ├── welcome.c/.h                     # Dial-scrollable Home Screen carousel, battery pill, sync pill
    │   ├── settings.c/.h, hw.c/.h           # Brightness, Volume, Battery, Auto-Dim, Sleep Charge, OTA
    │   ├── storage.c/.h, knobby_kb.c/.h     # Shared NVS settings & full-screen QWERTY keyboard widget
    │   ├── types.h, net_sync.h, intro.c/.h  # Shared types, ESP-NOW structs, boot intro, FF6 theme
    └── mods/                                # Isolated game plugins (one folder per game!)
        ├── README.md                        # Quick mod checklist
        ├── mtg/                             # Magic: The Gathering (GAME_ID_MTG = 1)
        └── root/                            # Root board game (GAME_ID_ROOT = 2)
```

#### Rules for Working in This Structure
1. **Strict Game Isolation:**
   - All screens, state, persistence, artwork, and rules for a game **must** stay inside `knobby/src/mods/<game>/`.
   - Never import one mod's headers from another mod (e.g., `root/` must never `#include` from `mtg/`).
   - If two games need a new shared capability (e.g., generic SPIFFS file I/O, LED ring solid color, clock tick SFX, keyboard widget), add a clean, game-agnostic helper in `knobby/src/core/` or the top-level hardware drivers (`knobby_leds`, `knobby_audio`, `knobby_scryfall`) and stub it in `sim/sim_stubs.c`.
2. **Zero-Config Build Discovery:**
   - `arduino-cli` automatically compiles every `.c`/`.cpp` file recursively under `knobby/src/`.
   - `sim/Makefile` recursively auto-discovers `knobby/src/core/*.c` and `knobby/src/mods/*/*.c` for native headless (`knobby_sim`), desktop (`knobby_sdl2`), and Emscripten WASM (`web` / `embed`).
   - Always use **relative includes** inside a mod (`"mygame_game.h"`, `"../../core/hw.h"`, `"../../../knobby_audio.h"`) so both `arduino-cli` and `sim/Makefile` resolve them identically with zero extra `-I` flags.
3. **How to Add a New Game Mod (4-Step Recipe):**
   1. **Create** `knobby/src/mods/<game>/` (typically `<game>_mod.h/.c`, `<game>_game.h/.c`, `<game>_ui.h/.c`, and optional `<game>_art.h/.c`).
   2. **Assign the next stable enum ID** in `knobby/src/core/game_registry.h` (`GAME_ID_<GAME>`).
   3. **Implement `game_mod_t`** in `<game>_mod.c`:
      - `build_symbol(lv_obj_t *card_btn)` — draw the game's Home Screen emblem inside the `118×166` card.
      - `init()` — lightweight boot init (load SPIFFS DB only; **lazy-build** LVGL screens on first `enter()` so boot stays fast and LVGL PSRAM stays low as more games are added).
      - `enter()` / `exit()` — open the game's hub screen, and **pause all LVGL timers + call `knobby_leds_off()`** when exiting back to `open_welcome_game_screen()`.
      - `owns_screen()`, `is_gameplay_screen()`, `on_gameplay_wake()`, `on_knob()`, `on_swipe()`, `on_back()`, `suppress_touch_click_sfx()`, `on_reset()`.
   4. **Register one line** inside `game_registry_register_all()` in `knobby/src/core/game_registry.c`. The Home Screen carousel (`welcome.c`) automatically adds the card, pagination dot, accent glow, and dial scrolling.
4. **Storage, Art, Timers & Simulator Conventions for Mods:**
   - **Offline Persistence:** Store per-game save data in its own SPIFFS file (`/mod_<game>.dat`) via `knobby_spiffs_save_file()` / `knobby_spiffs_load_file()` (atomic `.tmp` rename + PSRAM-safe chunked bounce buffer; stubbed in-memory in `sim/sim_stubs.c`). Never touch MTG's `/profiles_db.bin`.
   - **Local Offline Artwork:** Encode static game art as 8-bit paletted RGB565 C arrays (e.g., `scripts/gen_root_art.py`) and decode on-demand into a reusable `lv_mem_alloc()` (`LV_IMG_CF_TRUE_COLOR`) PSRAM buffer while applying `#if LV_COLOR_16_SWAP` byte-swapping so images render identically on ESP32-S3 (`SWAP=1`) and Simulator (`SWAP=0`).
   - **Battery / Light-Sleep Safety:** Pause every mod `lv_timer_t` on `LV_EVENT_SCREEN_UNLOADED` and `exit()` so single-device ESP32-S3 light sleep is never kept awake when the game is inactive.
   - **Dual-Board Hardware Safety:** Always use `knobby_haptics_play()`, `knobby_audio_play()`, and `knobby_leds_*()` (which safely no-op on K518 boards without LEDs/speaker).
   - **Simulator Testing:** Add preview entry points under `#ifdef SIMULATOR` in `<game>_ui.c` and hook them into `sim/sim_main.c` (plus optional quick-jump in `sim/sim_web.c` & `sim/index.html`) to visually verify every screen before compiling ESP32-S3 firmware.

---

## 5. Build, Windows Workflow & OTA Release Pipeline

### Local Windows Paths & Config Preservation
- **Sketch Directory**: `$env:USERPROFILE\Documents\Arduino\rotary_life_counter\knobby-mtg-life-counter-main\knobby`
- **Export Binary Path**: `C:\Users\sadek\My Drive\Rotary Life Counter\rotary-life-counter.bin` *(never export to Desktop)*
- **FQBN**:
  ```text
  esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,USBMode=hwcdc,CDCOnBoot=cdc,FlashMode=qio,PartitionScheme=custom
  ```
- **Always preserve** non-empty `sheets_config.h`, `ota_config.h`, and `stb_image.h` across zip extractions.

### Standard PowerShell Build & Export Script
```powershell
$ver       = "v0.48"
$zipPath   = "$env:USERPROFILE\Downloads\rotary_life_counter_${ver}.zip"
$destRoot  = "$env:USERPROFILE\Documents\Arduino\rotary_life_counter"
$sketchDir = "$destRoot\knobby-mtg-life-counter-main\knobby"
$buildDir  = "$destRoot\build_${ver}"
$outBin    = "C:\Users\sadek\My Drive\Rotary Life Counter\rotary-life-counter.bin"
$backupDir = "$destRoot\_cfg_backup"

New-Item -ItemType Directory -Force -Path $backupDir | Out-Null
foreach ($f in @("sheets_config.h", "ota_config.h", "stb_image.h")) {
    $p = Join-Path $sketchDir $f
    if ((Test-Path $p) -and ((Get-Item $p).Length -gt 0)) {
        Copy-Item $p (Join-Path $backupDir $f) -Force
    }
}

Expand-Archive -Path $zipPath -DestinationPath $destRoot -Force

foreach ($f in @("sheets_config.h", "ota_config.h", "stb_image.h")) {
    $b = Join-Path $backupDir $f
    if (Test-Path $b) { Copy-Item $b (Join-Path $sketchDir $f) -Force }
}

arduino-cli compile --fqbn "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,USBMode=hwcdc,CDCOnBoot=cdc,FlashMode=qio,PartitionScheme=custom" --output-dir $buildDir $sketchDir
if ($LASTEXITCODE -ne 0) { throw "Build failed!" }
Copy-Item "$buildDir\knobby.ino.bin" $outBin -Force
Write-Host "$ver exported to $outBin"
```

### Post-Change Build & Release Checklist
Whenever firmware changes are finished (release labels follow **`v0.<N>`** starting from `v0.48`, while `KNOBBY_FW_VERSION_NUM` and `manifest.json` `"version"` remain monotonic integers `<N>` for OTA comparison):
1. Bump **both** `KNOBBY_FW_VERSION_NUM` (`<N>`) and `KNOBBY_FW_VERSION` (`"v0.<N>"`) together in `knobby/knobby_ota.h`.
2. Compile the project with `arduino-cli` using the custom-partition FQBN:
   ```bash
   arduino-cli compile --fqbn "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,USBMode=hwcdc,CDCOnBoot=cdc,FlashMode=qio,PartitionScheme=custom" --output-dir <build_dir> knobby
   ```
3. Export the compiled `knobby.ino.bin` as **`rotary-life-counter.bin`** (in the repo root / export folder, and on Windows to `C:\Users\sadek\My Drive\Rotary Life Counter\rotary-life-counter.bin`; note `*.bin` is gitignored so binaries are attached to GitHub Releases rather than committed to git).
4. Update `manifest.json` to reflect the new release version (`version`: `<N>`, `label`: `"v0.<N>"`, `notes`, and `bin_url` pointing to `https://github.com/SadekOBE/rotary-life-counter/releases/download/v0.<N>/rotary-life-counter.bin`).
5. Tag & push `v0.<N>` (`git tag v0.<N> && git push origin v0.<N>`), which triggers `.github/workflows/release.yml` to compile `rotary-life-counter.bin` with pinned core/libraries and publish GitHub Release `v0.<N>` on `SadekOBE/rotary-life-counter` automatically (or upload manually if needed).
6. If `google_sheets_sync.gs` changed: paste into **Extensions → Apps Script** → Save → **Deploy → Manage deployments → Edit → New version → Deploy** (preserves `/exec` URL).

---

## 6. Recent Changelog

- **v0.66**:
  - **Fix Stats Match Detail Stuck Back Navigation (`knobby/src/mods/mtg/mtg_mod.c`):** Registered `screen_match_detail` in `mtg_owns_screen()` so `<` Back, swipe-back, and rotary scrolling work properly after fixing player names in Match Detail (previously `game_registry_find_owner(screen_match_detail)` returned `NULL`, trapping users on the screen).
  - **Fix Blitz Hourglass Clipping Across All 2P–6P Layouts (`knobby/src/mods/mtg/ui_mp.c`):** Co-located the Blitz hourglass pill cleanly on the safe below-name row (centered when inactive, or side-by-side with `Turn N` / `T#` when active, scaled `38×18` for 2P–4P and `34×16` for 5P–6P) and tuned upright (`angle == 0`) panel anchors for 2P (`by = ±12`) and 4P (`by = +12/-22`) so no hourglass ever clips past the `180×180` panel seam, center hub, or 360px circular bezel in single-device or ESP-NOW play.
  - **Keep Wi-Fi On Unless Single-Device MTG or Root Match (`knobby/src/mods/mtg/profiles.c`, `knobby/knobby_net.cpp`, `knobby/src/core/hw.h/.c`, `knobby/src/mods/root/root_ui.c`):** Removed automatic Wi-Fi shutoffs after boot OTA/sync (`boot_sync_power_off_wifi_if_idle`), sleep-charge entry, and ESP-NOW teardown when STA is connected (relying on Wi-Fi modem sleep when idle). Wi-Fi now only powers off automatically when starting a Single Device MTG match or entering an active Root match (`open_play_screen()`).
  - **Full 6-Player ESP-NOW Join & Seat Picker (`knobby/src/core/welcome.c`, `knobby/knobby_net.cpp`, `knobby/src/mods/mtg/game.c`):** Upgraded `screen_welcome_join` (`join_seat_box`) to switch automatically to a 2×3 grid (`116×48 px` seat cards) for 5P–6P tables so all 6 seats (`P1`–`P6`) are visible at once (previously P5 and P6 were clipped below the 160px box). Kept Host inviting continuously while in the Table Setup lobby (`!net_sync_host_match_started()`), extended pairing window to 90 s, added 1.5 s late-join invites and `KNOBBY_PKT_STATE` joiner discovery with immediate epoch-0 anti-entropy `STATE + NAMES + COMMANDERS` replies, and expanded `rx_queue` from 24 to 40 for 6 simultaneous devices.
- **v0.65**:
  - **Seat Editor `Load Profile` & `+ New Profile` Buttons (`knobby/src/mods/mtg/profiles.c`):** Replaced Row 1 of `screen_seat_editor` (`[Name: P1]` text box + small Load button) with two large, easy-to-tap `126×38 px` buttons side by side: **`Load Profile`** (blue) and **`+ New Profile`** (gold). Tapping `+ New Profile` opens the shared keyboard starting completely empty (`"New player name..."` placeholder, `"Save"` action button) and trims/validates the input before creating and assigning the profile; tapping `Save` on an empty or generic default name (`P1`–`P99`, `Player 1`–`Player 99`) is rejected (`Enter a real player name`) without modifying the seat. Guarded `save_current_seat_profile()` with `is_default_player_name()` so default seat placeholders can never be saved into `db.profiles[]` from any code path, and updated the top bar (`lbl_editor_title`) with clean ellipsis bounds so assigned player names render in cyan without overlapping `<` or `Done`.
- **v0.64**:
  - **60-Bit Randomized Unique MatchIDs & Multi-Device Two-Way Sync (`knobby/src/mods/mtg/profiles.h/.c`, `google_sheets_sync.gs`):** Replaced deterministic `T<turns>_D<dur>` match-code matching with hardware-TRNG (`esp_random()`) 60-bit Crockford Base32 MatchIDs (`M-XXXX-XXXX-XXXX`, `32^12 = 1.15 quintillion` variations). Added seamless SPIFFS `KNB9 → KNBA` migration preserving all existing profiles/matches/turn-orders with zero data loss, persisted `db.match_ids[]` in lockstep across record/undo/delete/clear, sent `"id"` on upload, and returned trailing `|MatchID` on every `M|` sync row (fully backwards-compatible with older devices). In `google_sheets_sync.gs`, `readAllMatches_()` auto-assigns unique `M-XXXX-XXXX-XXXX` IDs to blank manual rows, `doPost()` deduplicates by exact `MatchID` so multiple devices sync cleanly even after in-Sheet edits while never collapsing two distinct games that share the same turn count and duration, and legacy pre-v0.64 rows remain safely deduplicated via `knownLegacyFps`.
  - **Rotary Knob Cursor Movement (`knobby/src/core/knobby_kb.h/.c`, `knobby/knob.c`):** Added `knobby_kb_handle_knob(dir)` wired into `knob_gui_on_knob()` so rotating the dial left/right moves the typing cursor 1 character per detent (keeping the cursor immediately visible) in every active on-screen text box across all games and settings, while releasing normal dial scrolling as soon as the keyboard is hidden.
- **v0.63**:
  - **OTA-First Boot Sequence & Sync Gate (`knobby/src/mods/mtg/profiles.h/.c`, `knobby/src/core/welcome.c`, `sim/`):** Reordered boot startup so once a known Wi-Fi network connects, the device checks for firmware updates **first** (`BOOT_SYNC_OTA` at 35%) before syncing Google Sheets or precaching art. If no update is available, it proceeds to `Syncing stats...` → `Caching art` → `Synced!`; if a newer firmware is available, it skips syncing and enters `BOOT_SYNC_UPDATE_REQUIRED` (amber clickable `Update to sync!` pill + persistent top `Update v0.XX!` badge) and blocks manual Sheets sync (`Update firmware to sync`) until the device is updated to the latest firmware. Powers Wi-Fi off once idle to preserve light sleep.
- **v0.62**:
  - **On-Screen Keyboard Typing Cursor & Hold-Spacebar Trackpad (`knobby/src/core/knobby_kb.h/.c`, `knobby/src/mods/mtg/profiles.c`, `knobby/src/mods/mtg/rename.c`, `knobby/src/mods/root/root_ui.c`):** Upgraded the shared keyboard preview bar to a single-line `lv_textarea` with a visible blinking cyan typing cursor (auto-paused when hidden to preserve light sleep) and tap-to-place cursor support. Pressing and holding the **Space** bar (`220 ms`) engages `< Cursor >` slide mode (solid gold cursor + `HAPTIC_TICK` feedback every `12 px`, gesture bubble suppressed so sliding right never switches to `123` mode, and space-insert suppressed on release). Wired cursor-position insertion and backspace (`knobby_kb_insert_char` / `knobby_kb_backspace`) across all 5 text entry boxes (Rename, Custom Commander, Seat Editor, Wi-Fi Setup, and Root Add Player).
  - **Pre-Sync Unset Player Warning & In-Place Match Seat Fix (`knobby/src/mods/mtg/profiles.c`):** Expanded `is_default_player_name()` to catch blank/whitespace names, `P1`..`P99`, and `Player 1`..`Player 99`. Tapping **Sync** when any stored match has unset/generic player info now displays a pre-sync warning modal (`Unset Player`) listing the offending match & seats with **Fix Match Info** (jumps straight to clickable Match Detail with a saved-profile picker overlay to fix any seat in place), **Sync Valid Only**, and **Cancel**. Boot auto-sync and manual sync skip uploading incomplete matches while preserving them locally in History (flagged with an orange warning icon) until fixed or deleted.
  - **Google Sheets Match Code Deduplication (`google_sheets_sync.gs`):** Added `extractMatchCode_()` extracting the prefix before `_W` from `MatchID` (e.g. `T7_D4593` from `T7_D4593_Wwalid_Posama,reef,saleh,walid`, ignoring untimed `D0` manual entries). `doPost()` now ignores adding any incoming match whose match code already exists in the Sheet, and `cleanMatchesSheet_()` deduplicates existing rows by match code while preferring rows with real player names, commanders, and Turn Order via `scoreMatchCompleteness_()`.
- **v0.61**:
  - **Root Character-Specific Vagabond Offline Artwork (`scripts/gen_root_art.py`, `knobby/src/mods/root/root_art.h/.c`, `root_game.h/.c`, `root_ui.c`):** Extracted and locally embedded 7 additional Vagabond character portraits (`Arbiter`, `Ranger`, `Scoundrel`, `Tinker`, `Vagrant`, `Ronin`, `Harrier`, alongside `Thief` = 20 total `160×108` 8-bit paletted portraits on seamless `#E8DBB8` parchment; `Adventurer` uses the default Vagabond portrait). Added `root_faction_art_idx()` and updated `load_draft_art()`/`load_play_art()` to resolve and cache art per character so both ADSET Draft cards and the Active Gameplay background display the exact Vagabond character (including two distinct portraits in 2-Vagabond games).
- **v0.60**:
  - **Root ADSET Knaves/Vagabond Exclusion & 2-Vagabond Rules (`knobby/src/mods/root/root_game.h/.c`, `root_ui.c`):** Added 2nd Vagabond setup card (`ROOT_FACTION_VAGABOND_2 = 13`, reusing Vagabond offline art) with dynamic `5`/`2` Reach (`1st` drafted Vagabond = `5` Reach, `2nd` = `2` Reach) and guaranteed distinct Vagabond character cards (`vagabond_char_idx != vagabond2_char_idx`). Enforced mutual exclusion so Knaves of the Deepwood and Vagabond can never appear in the same ADSET draft pool, normalized lone Vagabonds to `5` Reach, and evaluated exact `5`/`2` Vagabond Reach inside `pool_min_valid_reach()` during fixed `17+` silent pool regeneration.
- **v0.59**:
  - **Root Fixed 17+ Minimum Reach Regeneration (`knobby/src/mods/root/root_game.h/.c`, `root_ui.c`):** Fixed Root ADSET minimum Reach to `17+` across all player counts (`2P`–`6P`). `root_adset_deal_factions()` now evaluates `pool_min_valid_reach()` (always assuming ≥1 Militant pick due to A.8.2 Rule II locking the last Insurgent), silently regenerating any pool below `17` so only valid drafts are ever displayed to players (removing mid-draft Reach locks).
  - **Modular Structure & Mods Guide (`PROJECT.md`):** Expanded Section 4.5 and Section 8 with full instructions on working with `knobby/src/core/` and `knobby/src/mods/<game>/` (isolation rules, 4-step mod creation recipe, SPIFFS/art/timer/simulator conventions).
- **v0.58**:
  - **Root Official Reach & ADSET A.8.2 Tournament Rules (`knobby/src/mods/root/root_game.h/.c`, `root_ui.c`):** Added official Reach values for all 13 factions (`Marquise 10, Hundreds 9, Keepers 8, Duchy 8, Lilypad 7, Eyrie 7, Vagabond 5, Riverfolk 5, Knaves 4, Twilight 4, Alliance 3, Corvid 3, Lizard 2`) and official Viable Reach Sums (`2P: 17+, 3P: 18+, 4P: 21+, 5P: 25+, 6P: 28+`) enforced during both pool randomization and live draft locking (with live `REACH X/Y+` header and per-card Reach display). Implemented official ADSET `A.8.2` Rules I–IV: 2P deals Militants only, preserves exact dealt order so **only the last dealt card** locks if Insurgent until a Militant is drafted (`LOCKED (LAST CARD)`), deals 1 random face-up **Vagabond Character** (9 official characters), and deals 4 distinct random **Knaves of the Deepwood Captain** cards (non-overlapping with Vagabond).
  - **Root 3-Minute Turn Overtime Alert (`knobby/src/mods/root/root_ui.c`, `knobby/knobby_leds.h/.cpp`, `knobby/knobby_audio.h/.cpp`, `sim/`):** Once a player's turn exceeds 3 minutes (`> 180 s`), displays a bold pulsing red perimeter ring (`11px`) + red HUD/timer (`OVERTIME MM:SS`), illuminates all 13 K718 bezel LEDs bright red via `knobby_leds_set_all_rgb()`, triggers an initial `HAPTIC_LOW_CLOCK` cue, and plays a synthesized crisp 30 ms mechanical clock tick (`SFX_CLOCK_TICK`) every second until Pass Turn is pressed.
- **v0.57**:
  - **Root Board Game Mod (`knobby/src/mods/root/`, `scripts/gen_root_art.py`, `knobby/src/core/game_registry.h/.c`, `knobby/knobby_scryfall.h/.cpp`, `sim/`):** Added **Root** (`GAME_ID_ROOT = 2`) as the first isolated game mod on the dial-scrollable Home Screen carousel (`MAGIC` ↔ `ROOT`), functioning **100% offline**:
    - **Local Offline Faction Artwork (`root_art.c/.h`):** Embedded all **13 Root factions** (6 Militant: Marquise de Cat, Eyrie Dynasties, Underground Duchy, Lord of the Hundreds, Keepers in Iron, Lilypad Diaspora; 7 Insurgent: Woodland Alliance, Vagabond, The Lizard Cult, Riverfolk Company, Corvid Conspiracy, Twilight Council, Knaves of the Deepwood) as `160×108` 8-bit paletted RGB565 C arrays decoded on-demand into PSRAM (`LV_COLOR_16_SWAP`-safe on both ESP32-S3 and simulator).
    - **Saved Players & Offline Stats (`/mod_root.dat` via `knobby_spiffs_save_file` / `knobby_spiffs_load_file`):** Isolated SPIFFS persistence for up to 24 saved player profiles (1-tap match load + shared on-screen keyboard to add new players), player win totals, turn-order (`1st`–`6th`) win rates, and 24-match history without touching MTG's `/profiles_db.bin`.
    - **Guided Advanced Setup (ADSET Steps A–D):** (A) Random Map (`Autumn`, `Winter`, `Lake`, `Mountain`, `Marsh`, `Gorge`), (B) Random Deck (`Base Deck`, `Exiles & Partisans`, `Squires & Disciples`), (C) Random Clockwise Seat & Turn Order, (D) Random `players + 1` Faction Draft guaranteeing ≥1 Militant, locking Insurgent factions until a Militant is drafted, displaying parchment character + Crimson/Navy alignment cards in reverse turn order (`Nth` → `1st`), followed by the **Start Game!** summary screen.
    - **Active Gameplay Screen (`root_scr_play`):** Full-screen seamless parchment canvas with the active player's faction artwork as the background, faction-colored perimeter ring & K718 LEDs, round/match/turn timers (auto-paused off-screen for light sleep), active player name + turn ordinal, **Pass Turn** button, and in-match **Menu / Declare Winner** flow.
  - **Modular `src/core/` + `src/mods/<game>/` Architecture & README Rewrite:** Separated shared platform core from `src/mods/mtg/`, added `game_mod_t` registry & dial-scrollable Home Screen carousel, and updated `README.md` for Rotary Life Counter.
- **v0.56**:
  - **Uncapped `vTaskDelay()` Freeze/Stall Fix (`knobby/knobby.ino`):** Fixed the single-device freeze / delayed sporadic knob input after boot sync (when Wi-Fi powered off and idle LVGL timers were paused/scaled up to 60 s). Whenever `loop()` took the non-light-sleep `else` branch (e.g., while click SFX audio played, while `iot_knob_is_active()`, or while plugged into USB), `time_till_next` (15–60 s or `LV_NO_TIMER_READY`) was passed uncapped to `vTaskDelay()`, which cannot be woken by GPIO interrupts and froze `loop()` for 15–60 s while knob turns buffered in the background. `vTaskDelay()` is now always capped (`4 ms` during active knob/touch/wake-hold, `12 ms` during audio/USB/Phone Bridge, `45 ms` fallback, minimum `1 ms`), and light-sleep timer wakeup is capped to `60 s`.
- **v0.55**:
  - **Light-Sleep GPIO ISR Storm & Crash Hotfix (`knobby/bidi_switch_knob.c/.h`, `knobby/knobby.ino`, `knobby/scr_st77916.h`, `knobby/knobby_audio.cpp`, `knobby/src/profiles.c`):** Fixed the `v0.54` crash triggered in single-device mode after boot sync finished when turning the rotary dial (e.g., adjusting player count on `screen_match_setup`). `gpio_wakeup_enable(..., GPIO_INTR_LOW_LEVEL/HIGH_LEVEL)` switched encoder/touch pins to level-triggered while CPU GPIO interrupts were still enabled, causing an infinite level-triggered `knob_gpio_isr()` interrupt storm (IWDT crash) on wake. Added `iot_knob_prepare_sleep()` (disables CPU GPIO interrupts on encoder A/B before arming level wakeups), mirrored the safe disable/wakeup/restore sequence for `TOUCH_PIN_NUM_INT` (removing permanent level wakeup from `setup()`), added `iot_knob_is_active()` & `scr_touch_is_active()` guards so light sleep never interrupts an active gesture/debounce, fixed `knobby_audio_is_active()` to include queued Core 0 I2S requests (`audio_playing || has_pending_request()`), bumped `knob_event_task` stack to 3 KB, and guarded auto Wi-Fi shutdown with `!knobby_ota_is_checking()`.
- **v0.54**:
  - **Wi-Fi Auto-Shutdown & Modem Sleep (`knobby/src/profiles.c/.h`, `knobby/knobby_net.cpp`, `knobby/knobby_scryfall.cpp`):** Automatically powers off the Wi-Fi radio once boot sync reaches `BOOT_SYNC_DONE` (unless on Wi-Fi/OTA/Phone-Join screens or an active transfer/bridge is running) and on ESP-NOW radio teardown so single-device `esp_light_sleep_start()` reliably engages instead of burning ~80–120 mA idle. Advances boot sync even if the user navigates off Game Select, and enables `WIFI_PS_MIN_MODEM` when STA is manually connected and idle.
  - **Event-Driven Touch IRQ & Zero-Waste LVGL Idle Timers (`knobby/scr_st77916.h`, `knobby/knobby.ino`, `knobby/src/hw.c/.h`, `knobby/src/timer.c/.h`, `knobby/src/ui_1p.c`, `knobby/src/game.c`, `knobby/src/welcome.c`, `knobby/src/settings.c`):** Pauses LVGL's `indev_touchpad->driver->read_timer` when untouched and wakes immediately via `scr_touch_poll_wake()` on `TOUCH_PIN_NUM_INT` (0 idle wakeups/sec, 0 ms touch-wake latency). Pauses `chess_tick_timer` when off/paused/1P, aligns `turn_timer` to minute rollovers (paused when disabled, dirty-checked `refresh_turn_ui()`), scales `battery_icon_timer` to 60 s normally and 500 ms only at ≤5% blink, dynamically schedules `auto_dim_timer` to exact remaining inactivity deadline (paused when `AUTO_DIM_OFF`/dimmed/sleep-charge), relaxes `welcome_ota_timer` to 2 s when boot sync is idle (with dirty-checked pills), relaxes `battery_screen_timer` (`2 s` on Battery, `10 s` on Sleep Charge), and guards `cache_art_poll_cb` off-screen.
  - **Zero 360×360 Z-Order Ping-Pong & Dirty-Checked Multiplayer UI (`knobby/src/ui_mp.c`):** Established fixed canonical overlay Z-order once in `rebuild_multiplayer_layout()` (eliminating the per-tick `mp_mako_ring_overlay` ↔ `mp_hub_btn` 360×360 flush ping-pong and unconditional `skull_overlays`/`monarch_btns`/`mp_day_night_btn` invalidations) and added zero-state LVGL dirty-check helpers (`mp_*_if_changed`, `mp_set_visible`) across `refresh_mp_panel()`, `refresh_counter_rows()`, and `refresh_multiplayer_ui()` so spinning the dial only redraws the changing player's life digits.
  - **Event-Driven Rotary Encoder, DRV2605 Haptics Standby, Universal 80/240 MHz CPU Scaling & Adaptive Phone Bridge (`knobby/bidi_switch_knob.c/.h`, `knobby/knobby_haptics.cpp/.h`, `knobby/knobby.ino`, `sim/index.html`, `sim/sim_stubs.c`):** Replaced the 250 Hz encoder `esp_timer` with a `GPIO_INTR_ANYEDGE` ISR waking `knob_event_task` (sleeps on `portMAX_DELAY` after 80 ms quiet, restored via `iot_knob_wake()` on light-sleep exit). Put DRV2605 into `<4 µA` `STANDBY` (`MODE=0x40`) on auto-dim, sleep-charge, and deep sleep (auto-waking on next play) and cached `drv_last_pattern` to cut repeated `HAPTIC_TICK` spins from 3 I2C writes to 1. Extended dynamic 80/240 MHz CPU scaling to all idle states, and added adaptive 250 ms / 500 ms Phone Bridge polling in `sim/index.html`.
  - **Rollback Backup Preserved:** Pre-optimization `v0.53` snapshot saved on branch `backup/v0.53-pre-opt`.
- **v0.53**:
  - **Instant Auto-Dim Wake-Through Input (`knobby/knob.c/.h`, `knobby/scr_st77916.h`, `knobby/knobby.ino`):** Removed the `UNDIM_GRACE_MS` wake input swallow on active gameplay screens (`screen_1p`, `screen_multiplayer`) so the very first tap selects a player and the very first dial turn adjusts life while under auto-dim—while keeping the accidental-click wake guard on Settings/Menus. Added an active-low `TOUCH_PIN_NUM_INT` check in `touchpad_read()` and an 80 ms post-GPIO-wake light-sleep hold in `knobby.ino` so single-device light sleep always captures the first rotary detent debounce (`4 ms` timer) and touch coordinate with zero battery penalty, and immediately restores K718 LEDs on undim.
  - **FF7 Mako Energy Active-Turn Border Ring (`knobby/src/ui_mp.c`, `knobby/src/ff6_theme.h`, `knobby/knobby_leds.cpp`, `sim/sim_stubs.c`):** During ESP-NOW seated gameplay, a 3-layer luminous Mako energy ring (`#10B896` aura / `#24F0BE` Mako emerald-cyan / `#A8FFEC` core) smoothly sweeps open from 6 o'clock around the full 360×360 perimeter over 550 ms when it becomes your turn (settling static with zero idle CPU/battery cost), paired with matching Mako-colored K718 bezel LEDs.
- **v0.52**:
  - **Host Phone Join Bridge (`knobby/knobby_web_bridge.h/.cpp`, `knobby/knobby_web_assets.h`, `sim/pack_web_assets.py`):** Phoneless players can now join an active ESP-NOW multiplayer match from their phone browser with the **exact embedded WASM round knob interface** (~245 KB gzipped in Flash, zero external Arduino libraries). Opt-in via `+ Phones` on the Host lobby (`screen_table_setup`) or mid-match from `Settings → Table Sync` (`screen_table_sync`), keeping normal knob-only matches at full battery efficiency.
  - **Auto Router LAN / Offline Hotspot Mode + Scannable QR Code (`knobby/src/profiles.c`, `knobby/knobby_web_bridge.cpp`):** Automatically serves over your Wi-Fi router LAN IP (`http://<local-ip>/`) if the Host is already connected, or opens an offline temporary `Knobby-XXXX` SoftAP hotspot on channel 1 with DNS captive portal (`http://192.168.4.1/`). Renders a crisp 1-bit QR code directly on `screen_phone_join` via LVGL's built-in `qrcodegen` (with a 1-tap `Wi-Fi QR` / `Game URL QR` toggle in Hotspot mode).
  - **Live Phone Mode + Offline SPIFFS Art Relay (`sim/sim_stubs.c`, `sim/sim_web.c`, `sim/index.html`):** When opened from a Host knob, the WASM interface auto-detects `/api/info`, hides the developer sidebar, joins the live session (`screen_welcome_join` seat picker → automatic match start transition), syncs binary `net_sync_state_t`/`names`/`commanders` snapshots with all physical ESP-NOW knobs in real time, and serves cached commander JPEGs straight from the Host knob's SPIFFS via `/api/art` (even completely offline).
  - **Offline ESP-NOW Joiner Channel Scan (`knobby/knobby_net.cpp`):** Joiner knobs not connected to Wi-Fi now automatically scan 2.4 GHz channels (`1, 6, 11, 2..13`) while pairing, locking onto the Host's exact channel whether the Host is on a Wi-Fi router or offline channel 1. Updated `.github/workflows/release.yml` to rebuild & pack embedded WASM assets automatically on every release tag.
- **v0.51**:
  - **Boot Auto-Connect to Known Saved Wi-Fi (`knobby/knobby_scryfall.h/.cpp`):** On startup (`knob_gui()` → `profiles_start_boot_sync()`), a non-blocking Core 0 task (`boot_wifi_task`) scans nearby 2.4 GHz access points, matches them against all SPIFFS-saved networks (`MAX_SAVED_WIFIS = 8`), ranks matches by strongest RSSI (with hidden-SSID fallback to the last-used network), tries up to 3 candidates, and cleanly powers the Wi-Fi radio back off if no known network is reachable or if canceled by Host/Join ESP-NOW.
  - **Automatic Serialized Boot Sync (`knobby/src/profiles.h/.c`, `knobby/knobby_ota.cpp`):** Immediately upon Wi-Fi connect, runs Google Sheets stats & decks sync → Scryfall commander art precaching (`profiles_precache_all_art()`, up to 128 images in PSRAM) → GitHub OTA manifest check (`knobby_ota_maybe_auto_check()`, guarded by `knobby_scryfall_busy()` so mbedTLS tasks never overlap on internal SRAM).
  - **Game Select Sync Progress Pill (`knobby/src/welcome.c`):** Added `welcome_sync_pill` (`184×24` pill with animated progress bar and semantic stage colors at `y = 274..298`, zero overlap with MTG card, battery pill, OTA badge, or Settings) displaying live sync stages (`Finding Wi-Fi...` → `Connecting...` → `Syncing stats...` → `Caching art X/Y` → `Checking updates...` → `Synced!`) so players know to wait before starting a game; auto-hides after 4 s once complete. Added `--boot-sync` CLI flag and `Boot Sync Pill Preview` dropdown in `sim/`.
- **v0.50**:
  - **ESP-NOW Rectangular Commander Table Perspective (`knobby/src/ui_mp.c`):** Switched ESP-NOW multiplayer from radial wedges to a true tabletop perspective where **every life total, name, and badge stays upright (`0°`, `ORIENTATION_MODE_ABSOLUTE`)** facing the player holding the knob, and the table rotates `0°` or `180°` so your side is always on the bottom with left/right/across/diagonal opponents matching real seats (4P 2×2 quadrants: `P1=BL`/`P4=BR` at `0°`, `P3=BL`/`P2=BR` flipped `180°`; 6P 3-on-3: bottom 3 at `0°`, top 3 flipped `180°`; 2P/3P/5P: local seat at bottom). Added `(YOU)` label on the local player's seat (`YOU` on 5P/6P) while keeping the 64×64 center Pass Turn / Menu hub and single-device layouts unchanged.
- **v0.49**:
  - **ESP-NOW Seat-Aligned Multiplayer Layout (`knobby/src/ui_mp.c`, `knobby/src/profiles.c`):** Rearranged ESP-NOW multiplayer tables (`mp_is_espnow_seated()`) so every player's own life total and play area sits centered upright at 6 o'clock (`0°`) facing them, with each opponent arranged clockwise and angled radially toward their physical seat position (`ORIENTATION_MODE_CENTRIC` enforced automatically across 2P–6P; single-device mode unchanged). Added a dedicated 4-player compass-wedge layout (`panels_4p_espnow`: 4 equal 90° wedges at 6 / 9 / 12 / 3 o'clock → `0° / 90° / 180° / 270°`), kept the 64×64 center Pass Turn / Menu hub unchanged, kept personal-knob menus and quick-combat popups upright (`0°`), tracked `built_local_seat` in `mp_state` for automatic layout rebuild on seat/session changes, and fixed Host startup order in `launch_configured_match()` so Host claims seat 0 before `rebuild_multiplayer_layout()`.
  - Added ESP-NOW seat testing controls (`--espnow-seat <0..5>` in `sim/sim_main.c`, `ESP-NOW Multiplayer Seat` selector + `3P`/`5P` jumpers in `sim/sim_web.c` & `sim/index.html`).
- **v0.48**:
  - Standardized release labeling to `v0.<N>` starting from **`v0.48`** (`KNOBBY_FW_VERSION_NUM 48`, `KNOBBY_FW_VERSION "v0.48"`), preserving monotonic integer OTA version comparison (`48 > 47`) in `manifest.json` and `knobby_ota.cpp`.
  - Updated `sim/` (`sim/Makefile`, `sim/sim_stubs.c/.h`, `sim/sim_main.c`, `sim/sim_sdl2.c`, `sim/sim_web.c`, `sim/index.html`) for full **dual-board K518 & K718 simulation** across headless CLI, SDL2 desktop, and a mobile-friendly zero-SDL **Emscripten WebAssembly browser simulator** (`make -C sim web` → `knobby_web.js` + `knobby_web.wasm`, live K518/K718 board switcher, 13-LED WS2812B bezel glow, outer-bezel circular drag rotation, Web Audio SFX scaled by NVS volume, LRA/ERM haptic pulse feedback, battery/USB/OTA controls, and quick screen jumpers). Added `.github/workflows/sim-pages.yml` to automatically rebuild and publish the latest simulator to GitHub Pages (`https://sadekobe.github.io/rotary-life-counter/`) on every push to `main`. K718 renders the 13× WS2812B LED ring, simulates PCM5100A I2S speaker volume/SFX + ERM haptics, and displays `JC3636K718` on the OTA screen; K518 simulates plain bezel, LRA haptics, no-LED/no-speaker safe no-ops, and `JC3636K518`. Unified hardware header includes across `knobby/src/*.c` and `knobby/knob.c` so simulator builds never drift from firmware version or hardware APIs, and refreshed `ota_meta_lbl` inside `ota_refresh_ui()`.
  - Fixed `screen_volume` percentage label (`label_volume_value` in `knobby/src/settings.c`) to use `&lv_font_montserrat_32` instead of `&lv_font_montserrat_bold_56` (which is a numeric subset lacking `%`), caught visually via the updated simulator.
  - Compiled and exported `rotary-life-counter.bin` from synced `main` (includes Game Select live battery pill, 20% default speaker volume + NVS persistence, and Settings rotary Volume dial).
- **v47**:
  - Added a live battery status pill to the Game Select screen (`screen_welcome_game` in `knobby/src/welcome.c`), positioned cleanly below `"SELECT GAME"` and above the MTG card (`y = 64..86`, `lv_font_montserrat_12`, no overlap with the top OTA/low-battery badges). Displays battery icon + percentage (or charging/full status) with semantic colors, piggybacks on `welcome_ota_timer_cb` (zero extra timers/ADC reads beyond the 60 s throttle), and opens `screen_battery` on tap.
  - Added `battery_return_screen` tracking in `knobby/src/settings.c` so Back from `screen_battery` (as well as Settings/OTA) returns cleanly to `screen_welcome_game` via `open_welcome_game_screen()` with timers and battery refreshed.
  - Added speaker volume control with a **20% default** (`DEFAULT_VOLUME_PERCENT = 20` in `knobby/src/types.h`), NVS persistence under key `"volume"` (`knobby/src/storage.c/.h`), real-time integer PCM scaling + 0% mute skip in `knobby/knobby_audio.cpp/.h` (`knobby_audio_set_volume` / `knobby_audio_get_volume`, safe no-op on K518), and boot-time load/apply in `knobby/src/hw.c/.h` (`volume_percent`, `volume_apply`, `change_volume`).
  - Added a rotary **Volume** control dial screen (`screen_volume` in `knobby/src/settings.c/.h`, wired in `knobby/knob.c`) with circular progress arc, `±5%` knob steps with live `SFX_MENU_NAV` preview, quick Mute/Unmute toggle button, live percentage/muted tile in Settings, and automatic NVS save on exit.
- **v46**:
  - Replaced the placeholder sine ping in `knobby_audio.cpp` with embedded 22.05 kHz 16-bit mono PCM WAV assets (`knobby/knobby_sfx_data.h`, ~300 KB Flash, upsampled 2× to 44.1 kHz stereo on PCM5100A) with priority-aware, pop-free preemption (`SFX_PLAYER_DEATH` > gameplay SFX > `SFX_MENU_NAV`, 45 ms menu debounce, `GPIO46` mute-latch preserved).
  - Wired all 5 SFX across both single-device and ESP-NOW matches: `15Bolt3` on damage (`apply_life_delta`, `apply_combat_damage`, `damage_apply`, and remote `net_sync_apply_state`), `5ASaveTing` on turn pass (`advance_game_turn` and remote `net_sync_apply_state`), `1BItemMenuItng` on menu dial navigation (`knob.c`) and menu item presses (`scr_st77916.h` `feedback_cb` → `knob_on_touch_click()`, plus `open_quad_menu()` / `open_player_menu()`), `02WhiteMagic` on life gain during the player's active turn, and `CDKefkaLaugh` on player death (`check_player_elimination`, `manual_eliminate_player`, 1P lethal life drop, and remote `net_sync_apply_state`).
- **Google Sheets Sync (post-v45)**: Added `isValidMatch_()` and `cleanMatchesSheet_()` to `google_sheets_sync.gs` to remove and reject matches where `Winner` or `WinnerCommander` isn't actually in the game, preventing old devices from re-uploading one-off corrupted matches.
- **v45**:
  - Fixed turn-order tracking in `src/game.c` (`game_set_initial_first_player()` now called on roulette settle, Turn 1 ESP-NOW sync, and new-game resets; `elim_order_count` reset on new game/epoch).
  - Added `T|pos|games|wins` all-time turn-order sync to `google_sheets_sync.gs` and `src/profiles.c` (plus fixed `stats_undo_current_match_win` turn-order shift).
  - Added canonical match deduplication (`makeMatchFingerprint_()`), **Win Rate by Turn Order** table, explicit integer/percentage number formatting (fixing `%` bleed on `Wins`), and automatic `rebuildOverallSheet_()` inside `doPost()`.
- **v44**: Fixed instant reboot crash caused by self-recursion in `art_clear_all_queues()` (`knobby_net.cpp`); moved `precache_art_t`/`precache_q` declarations above `knobby_scryfall_init()` (`knobby_scryfall.cpp`).
- **v43**: Expanded `MAX_PRECACHE_QUEUE` from `32` to `128` in PSRAM so new devices cache all commander art in one pass; fixed Host flow (`host_setup_pending`) so Host configures players & timer before opening the room.
- **v42**: Fixed `knobby_net_radio_down()` ESP-IDF teardown order; added `db.defaults_v3_applied` clean-sync gate (`<4` pull-only, `4` clean, `5` dirty) to stop legacy knobs from polluting `Decks` with borrowed commanders.
- **v41**: Added ESP-NOW battery optimizations (dynamic 80/240 MHz CPU scaling, `11 dBm` ESP-NOW TX power, `45 ms` idle cap, `12 s` beacon interval, auto-wake on local turn start).
- **v40**: Restricted **Start Match** to Host only via `NET_SYNC_MATCH_STARTED_BIT`.
- **v39**: Added seamless 2-way deck ownership sync (`borrowed_mask` in `net_sync_commanders_t` + `Decks` tab merge).

---

## 7. Known Limitations & Notes

- **Match Date Stamp**: The ESP32-S3 has no battery-backed RTC and plays offline over ESP-NOW, so `Matches.Date` is stamped by Google Apps Script with the sync date (`yyyy-MM-dd`). Editing `Date` manually in the Sheet is safe and does not affect `MatchID`, deduplication, or stats.
- **Historical Turn Order**: Matches recorded before `v45` did not capture true starting turn order; only `v45+` matches (or manually backfilled `WinnerTurnOrder` cells) populate accurate `1st`–`4th` stats.
- **New Device First-Time Setup**: Connect to Wi-Fi → tap **Sync Sheet** (pulls profiles, matches, and `Decks`, and queues up to 128 commander art downloads automatically while Wi-Fi stays up).

---

## 8. Agent Handoff Rules

Before shipping any firmware or script change, verify:
1. `KNOBBY_FW_VERSION_NUM` and `KNOBBY_FW_VERSION` match in `knobby/knobby_ota.h`.
2. Only enabled LVGL Montserrat fonts (`12, 14, 16, 22, 32`) are referenced.
3. No ESP-NOW packet struct exceeds `250` bytes.
4. `sizeof(db)` / SPIFFS binary layout in `profiles.c` is not broken without an explicit migration path.
5. `google_sheets_sync.gs` has balanced braces/parentheses and preserves the existing `/exec` deployment contract.
6. Keep game mods isolated under `knobby/src/mods/<game>/` (no cross-mod includes, separate `/mod_<game>.dat` SPIFFS storage, lazy-built UI in `enter()`, timers paused off-screen, relative `#include` paths).
7. When firmware changes are finished:
   - Compile the project with `arduino-cli` using the custom-partition FQBN.
   - Export the compiled binary (`knobby.ino.bin`) under the name `rotary-life-counter.bin`.
   - Update `manifest.json` (`version`, `label`, `notes`, `bin_url`) to reflect the new release version.
8. Update **Section 1** and **Section 6** of this `PROJECT.md` after every release.
