// Auspex screens and controller (LVGL 8). Hardware-free: runs on the board and in the host renderer.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "game.h"

enum class View { Setup, Board, Player, Start, End, Confirm, Result, Screensaver };

using SaveFn = void (*)(const uint8_t *data, size_t len);

// saved: bytes from the last save (or nullptr). A game in progress resumes straight onto its screen.
void ui_init(const uint8_t *saved, size_t saved_len, SaveFn save);
void ui_tick(uint32_t now_ms);                        // banners, screensaver drift
void ui_set_battery(int percent, bool charging);      // percent < 0: unknown
void ui_screensaver(bool on);                         // dim glance screen, or back to the game
bool ui_in_game();                                    // a started, unfinished game (used by power logic)

// For the host renderer: poke state and jump to a view.
Game &ui_game();
void ui_debug_show(View v, int player = 0);
void ui_debug_banner(const char *text, bool alert);
void ui_debug_drift(int dx, int dy);
void ui_debug_wipe(int round, uint32_t at_ms);   // start the new-round wipe and run it for at_ms
