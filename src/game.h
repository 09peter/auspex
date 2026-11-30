// Auspex game state: rounds, turns, phases, CP, VP, undo, save format.
// Plain C++, no Arduino or LVGL: compiled on the board and in the host tests.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace rules {
constexpr int ROUNDS = 5;
constexpr int PHASES = 5;
constexpr int CP_GAIN = 1;     // default per-player gain offered in each command phase
constexpr int MAX_VALUE = 250; // CP / VP clamp (fits a byte in the save)
extern const char *const PHASE_NAMES[PHASES];
}  // namespace rules

struct Snapshot {
    uint8_t round, turn, first, phase, pending, over;
    uint8_t cp[2], prim[2], sec[2];
    bool operator==(const Snapshot &o) const;
};

class Game {
public:
    static constexpr int UNDO_DEPTH = 30;
    static constexpr size_t SAVE_SIZE = 3 + sizeof(Snapshot) + 1;  // magic, state, checksum

    Game();
    void start(int first_player);
    bool started() const { return started_; }

    // state ---------------------------------------------------------------
    int round() const { return s_.round; }
    int turn() const { return s_.turn; }      // player (0 or 1) whose turn it is
    int first() const { return s_.first; }
    int phase() const { return s_.phase; }    // 0..PHASES-1
    bool pending() const { return s_.pending; }  // command-phase CP prompt not answered yet
    bool over() const { return s_.over; }
    int cp(int p) const { return s_.cp[p]; }
    int primary(int p) const { return s_.prim[p]; }
    int secondary(int p) const { return s_.sec[p]; }
    int vp(int p) const { return s_.prim[p] + s_.sec[p]; }
    const Snapshot &snapshot() const { return s_; }
    size_t undo_depth() const { return undo_n_; }

    // actions -------------------------------------------------------------
    void add_cp(int p, int n);
    void add_primary(int p, int n);
    void add_secondary(int p, int n);
    void command_gain(int gain_p1, int gain_p2);   // answer the prompt; (0, 0) = skip
    bool next_phase();      // false (and no change) when the game is at its very end
    void finish();
    // Revert the last change. Writes a short description to `msg`, returns false if nothing to undo.
    bool undo(char *msg, size_t len);

    // results -------------------------------------------------------------
    int winner() const;     // 0 / 1, or -1 for a draw
    void qr_payload(char *out, size_t len) const;  // "40K;R5;P1=78:45+33;P2=64:40+24"

    // save format ---------------------------------------------------------
    void dump(uint8_t *out) const;                 // SAVE_SIZE bytes
    bool load(const uint8_t *data, size_t len);    // false (no change) if invalid

private:
    void push();
    void add(uint8_t *values, int p, int n);
    bool is_last_turn() const { return s_.turn != s_.first; }

    Snapshot s_;
    bool started_ = false;
    Snapshot undo_[UNDO_DEPTH];
    size_t undo_n_ = 0;
};
