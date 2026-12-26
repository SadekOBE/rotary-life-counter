# Rotary Life Counter — Game Mods (`knobby/src/mods/`)

Each supported card or board game lives in its own isolated subfolder under `knobby/src/mods/<game>/`.

Why under `knobby/src/mods/`?
- `arduino-cli` automatically compiles `.c`/`.cpp` files recursively inside `knobby/src/`.
- `sim/Makefile` recursively discovers all `knobby/src/core/*.c` and `knobby/src/mods/*/*.c` sources, so adding a new game compiles automatically on ESP32-S3, Emscripten WASM, and the native desktop/headless simulator with zero Makefile edits.

## Adding a New Game Mod

1. **Create a subfolder:** `knobby/src/mods/<mygame>/`
2. **Assign a stable ID** in `knobby/src/core/game_registry.h` (`GAME_ID_<MYGAME>`).
3. **Implement `game_mod_t`** in `knobby/src/mods/<mygame>/<mygame>_mod.c/.h`:
   - `build_symbol(lv_obj_t *card_btn)` — draw the game's custom Home Screen emblem inside the `118x166` center card.
   - `init()` — lightweight state/storage init (prefer **lazy-creating** LVGL screens inside `enter()` so adding many games keeps boot fast and LVGL RAM flat).
   - `enter()` / `exit()` — load your game's entry screen and pause timers / clean up when returning to `open_welcome_game_screen()`.
   - `owns_screen()`, `is_gameplay_screen()`, `on_gameplay_wake()`, `on_knob()`, `on_swipe()`, `on_back()`, `suppress_touch_click_sfx()` — full input/navigation ownership without touching `knob.c` or any other game.
4. **Register one line** in `knobby/src/core/game_registry.c` inside `game_registry_register_all()`.

## Isolation & Invariant Checklist
- **Storage:** Store per-game data in its own SPIFFS file (e.g. `/mod_<mygame>.dat`) and NVS namespace (`"rlc_<mygame>"`). Never modify MTG's `/knobby_profiles.dat` (`sizeof(db)`).
- **Fonts:** Use only enabled LVGL Montserrat fonts (`12, 14, 16, 22, 32`) or custom font files in `knobby/src/fonts/`.
- **Hardware:** Always call shared core/hardware APIs (`hw.h`, `knobby_haptics.h`, `knobby_leds.h`, `knobby_audio.h`, `knobby_kb.h`) so both `JC3636K518` and `JC3636K718C_I` stay supported.
- **Timers:** Pause any LVGL timers when your game is not active so single-device ESP32-S3 light sleep remains unaffected.
