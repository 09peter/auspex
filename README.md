# Auspex

A round score puck for Warhammer 40,000 on the **Waveshare ESP32-S3-Touch-AMOLED-1.75**:
rounds, turns, CP and VP (primary/secondary) for two players, undo, a saved game that
survives power-off, and the final result as a QR code.

Flash it from the browser: **https://09peter.github.io/auspex/** (Chrome or Edge on a computer).

## Publishing

Every push to `main` runs the tests, builds the firmware and updates the installer page
(`.github/workflows/build.yml`, Pages source: GitHub Actions).

Releases: push a tag and the full image is attached to a GitHub Release.

```bash
# bump src/version.h first, then
git tag v0.1.0 && git push --tags
```

## Build locally

```bash
pip install platformio esptool
make -C test                         # game-logic tests (g++)
pio run -e amoled175                 # firmware
pio run -e amoled175 -t upload       # flash over USB
pio run -e render && .pio/build/render/program shots   # every screen as a .ppm image, no board needed
tools/package.sh                     # installer site into site/ (open site/index.html via a local https server to test)
```

## Files

| Path | What |
|---|---|
| `src/game.*` | Rules and state: rounds, turns, CP/VP, undo, save format. No hardware. |
| `src/ui.*` | All screens (LVGL 8). No hardware: the same code runs in the PC renderer. |
| `src/main.cpp` | Board glue: panel, touch, PMIC, save, power states. **Power knobs at the top.** |
| `src/board.h` | Pin map. |
| `src/fonts/` | Barlow Condensed converted for LVGL (SIL Open Font License). |
| `src/sim/render.cpp` | PC renderer for the screens. |
| `test/` | Host tests for the game logic. |
| `web/` | Installer page + manifest (ESP Web Tools). |
| `tools/package.sh` | Collects the build into `site/`. |

## Behaviour

- **Boot:** a game in progress resumes on its screen; otherwise pick who goes first and START.
- **Start of turn:** both players' CP totals (±, no automatic gain) and, from round 2, the active
  player's primary. START TURN.
- **During the turn:** tap a player's CP chip to spend 1 (banner + UNDO); tap their VP to open the
  edit panel. The outer ring is the VP split (P1 left, P2 right, active player in full colour);
  pips at the top show the round.
- **End of turn:** SCORE opens both players' secondaries (hold ± = steps of 5); END TURN hands over.
  On the very last turn the player going last also scores primary here, then it asks to finish.
  **UNDO** reverts the last change (30 deep).
- A new round plays a ~1 s transition: a white card with "ROUND n" wipes in from the left behind a
  30° edge (eased), holds, then wipes off to the right revealing the start-of-turn screen.
  It bypasses LVGL for speed (pre-rendered into PSRAM, only the swept strip is sent each frame,
  CPU at 240 MHz for that second). The serial log prints `[wipe] N frames in M ms (F fps)`.
- The waiting player's numbers are dimmed; a number that changes flashes its player's colour and
  drops into place (~0.2 s). While charging, a bolt and the battery % sit next to UNDO.
- **Menu:** long-press anywhere that isn't a ± button (also on the start screen). Battery % with an
  estimate of the time left (from the drain rate since the last charge; it shows after the first ~2 %),
  brightness LOW / MID / HIGH, player colours (tap P1 / P2 to cycle through six), END GAME, BACK.
  Settings are stored separately from the game. Untouched for 15 s it closes by itself.
- **End of game:** "END GAME?" (after the last turn, or END GAME in the menu to concede) has a
  BATTLE READY toggle per player (+10 VP). FINISH plays the same wipe as a new round, with the winner
  card in the winner's colour, then the result. A new game starts from the result.
- **Playtime:** counted while the game is unfinished and the puck is on (screensaver and screen-off
  included, full power-off not). Saved once a minute. Shown as "PLAYTIME h:mm" on the result and
  added to the QR as `;T=h:mm`. QR: `40K;R5;P1=VP:primary+secondary+ready;P2=…;T=h:mm`.
- **Power:** 30 s untouched → dim screen with a large score (moves a few px every minute against burn-in);
  3 min → panel off, CPU light-sleeps, a tap wakes it; 60 min → save and full power-off
  (press PWR). The tap that wakes the screen never presses a button.
  Short PWR press: screen off. Hold PWR 4 s: hard off (handled by the PMIC).
  On USB power it never hard-offs and doesn't light-sleep (keeps the serial port up).
- **Save:** every change is written to flash (NVS). The web installer flashes the firmware in
  parts, so updates keep the saved game; only "Erase device" wipes it.

## Rules knobs

`src/game.h`: `ROUNDS`, `PRIMARY_FROM_ROUND`. Not checked against the
current edition's rules: change them if they differ.

## Not yet verified on hardware

Everything here compiles and the screens render on a PC, but nothing has run on a board yet.
Things most likely to need a tweak on first power-up:

- Panel colour order or offset (`LCD_COL_OFFSET` in `board.h`; swap to
  `draw16bitBeRGBBitmap` in `flush_cb` if colours look wrong).
- Touch mirroring (`TP_MIRROR_X/Y` in `board.h`).
- Tap-to-wake from light sleep (TP_INT as wake source) and the PWR short-press read.
- Brightness levels and timeouts (top of `main.cpp`).

The serial log (115200 baud) prints `[auspex] v… ready` at boot.

## Credits

Pin map and panel/touch/PMIC init cross-checked against
[Capsule Radar](https://github.com/socquique/capsule-radar) (MIT) and
[TamaPoke](https://github.com/socquique/TamaPoke); flashing the installer in parts to
keep the save is TamaPoke's lesson. Flashing by [ESP Web Tools](https://esphome.github.io/esp-web-tools/).
Font: [Barlow](https://github.com/jpt/barlow) by Jeremy Tribby, SIL OFL 1.1.
