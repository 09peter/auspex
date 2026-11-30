// Auspex game state: rounds, turns, CP, VP, undo, save format.
// A turn is: start (CP totals, primary) -> play (spend CP) -> end (secondaries) -> next player's turn.
// Plain C++, no Arduino or LVGL: compiled on the board and in the host tests.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace rules {
constexpr int ROUNDS = 5;
constexpr int PRIMARY_FROM_ROUND = 2;  // primary is scored at the start of a turn from this round on
constexpr int MAX_VALUE = 250; // CP / VP clamp (fits a byte in the save)
constexpr int BATTLE_READY_VP = 10;  // painted army bonus, scored at the end
}  // namespace rules

struct Snapshot {
    uint8_t round, turn, first, pending, over;
    uint8_t cp[2], prim[2], sec[2];
    uint8_t ready[2];   // battle ready VP: 0 or BATTLE_READY_VP
    bool operator==(const Snapshot &o) const;
};

class Game {
public:
    static constexpr int UNDO_DEPTH = 30;
    static constexpr size_t SAVE_SIZE = 3 + sizeof(Snapshot) + 4 + 1;  // magic, state, playtime, checksum

    Game();
    void start(int first_player);
    bool started() const { return started_; }

    // state ---------------------------------------------------------------
    int round() const { return s_.round; }
    int turn() const { return s_.turn; }      // player (0 or 1) whose turn it is
    bool pending() const { return s_.pending; }  // start-of-turn screen not confirmed yet
    bool over() const { return s_.over; }
    int cp(int p) const { return s_.cp[p]; }
    int primary(int p) const { return s_.prim[p]; }
    int secondary(int p) const { return s_.sec[p]; }
    bool ready(int p) const { return s_.ready[p] != 0; }
    int vp(int p) const { return s_.prim[p] + s_.sec[p] + s_.ready[p]; }
    const Snapshot &snapshot() const { return s_; }
    size_t undo_depth() const { return undo_n_; }

    // actions -------------------------------------------------------------
    void add_cp(int p, int n);
    void add_primary(int p, int n);
    void add_secondary(int p, int n);
    void set_ready(int p, bool on);   // battle ready bonus (undoable)
    void start_turn();      // confirm the start-of-turn screen
    bool end_turn();        // false (and no change) after the very last turn
    bool last_turn() const;  // the final turn of the game
    // Primary for the active player: at the start of the turn, except on the very last turn,
    // where the player going last scores it at the end.
    bool primary_at_start() const { return round() >= rules::PRIMARY_FROM_ROUND && !last_turn(); }
    bool primary_at_end() const { return last_turn(); }
    void finish();
    // Revert the last change. Writes a short description to `msg`, returns false if nothing to undo.
    bool undo(char *msg, size_t len);

    // playtime: counted while the device runs and the game is unfinished; not part of undo
    void add_playtime_ms(uint32_t ms);
    uint32_t playtime_s() const { return play_ms_ / 1000; }
    void playtime_text(char *out, size_t len) const;   // "h:mm"

    // results -------------------------------------------------------------
    int winner() const;     // 0 / 1, or -1 for a draw
    void qr_payload(char *out, size_t len) const;  // "40K;R5;P1=88:45+33+10;P2=64:40+24+0;T=2:47"

    // save format ---------------------------------------------------------
    void dump(uint8_t *out) const;                 // SAVE_SIZE bytes
    bool load(const uint8_t *data, size_t len);    // false (no change) if invalid

private:
    void push();
    void add(uint8_t *values, int p, int n);
    bool is_last_turn() const { return s_.turn != s_.first; }

    Snapshot s_;
    bool started_ = false;
    uint32_t play_ms_ = 0;
    Snapshot undo_[UNDO_DEPTH];
    size_t undo_n_ = 0;
};
