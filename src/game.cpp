#include "game.h"

#include <stdio.h>
#include <string.h>

namespace rules {
const char *const PHASE_NAMES[PHASES] = {"COMMAND", "MOVEMENT", "SHOOTING", "CHARGE", "FIGHT"};
}

static const uint8_t MAGIC[3] = {'A', 'X', '1'};

bool Snapshot::operator==(const Snapshot &o) const { return memcmp(this, &o, sizeof(Snapshot)) == 0; }

Game::Game() {
    start(0);
    started_ = false;
}

void Game::start(int first_player) {
    memset(&s_, 0, sizeof(s_));
    s_.first = s_.turn = (uint8_t)(first_player ? 1 : 0);
    s_.round = 1;
    s_.pending = 1;
    undo_n_ = 0;
    started_ = true;
}

void Game::push() {
    if (undo_n_ == UNDO_DEPTH) {
        memmove(undo_, undo_ + 1, sizeof(Snapshot) * (UNDO_DEPTH - 1));
        undo_n_--;
    }
    undo_[undo_n_++] = s_;
}

void Game::add(uint8_t *values, int p, int n) {
    int v = values[p] + n;
    if (v < 0) v = 0;
    if (v > rules::MAX_VALUE) v = rules::MAX_VALUE;
    if (v == values[p]) return;  // nothing changed: no undo entry
    push();
    values[p] = (uint8_t)v;
}

void Game::add_cp(int p, int n) { add(s_.cp, p, n); }
void Game::add_primary(int p, int n) { add(s_.prim, p, n); }
void Game::add_secondary(int p, int n) { add(s_.sec, p, n); }

void Game::command_gain(int g1, int g2) {
    push();
    s_.pending = 0;
    int g[2] = {g1, g2};
    for (int p = 0; p < 2; p++) {
        int v = s_.cp[p] + (g[p] > 0 ? g[p] : 0);
        s_.cp[p] = (uint8_t)(v > rules::MAX_VALUE ? rules::MAX_VALUE : v);
    }
}

bool Game::next_phase() {
    if (s_.phase == rules::PHASES - 1 && is_last_turn() && s_.round >= rules::ROUNDS) return false;
    push();
    if (s_.phase < rules::PHASES - 1) {
        s_.phase++;
        return true;
    }
    s_.phase = 0;
    s_.pending = 1;
    if (is_last_turn()) {
        s_.round++;
        s_.turn = s_.first;
    } else {
        s_.turn = (uint8_t)(1 - s_.first);
    }
    return true;
}

void Game::finish() {
    push();
    s_.over = 1;
}

bool Game::undo(char *msg, size_t len) {
    if (undo_n_ == 0) return false;
    const Snapshot after = s_;
    s_ = undo_[--undo_n_];
    const Snapshot &before = s_;
    struct Field { const uint8_t *b, *a; const char *name; };
    const Field fields[3] = {{before.cp, after.cp, "CP"}, {before.prim, after.prim, "PRI"}, {before.sec, after.sec, "SEC"}};
    int changed = 0, cf = 0, cp = 0;
    for (int f = 0; f < 3; f++)
        for (int p = 0; p < 2; p++)
            if (fields[f].b[p] != fields[f].a[p]) { changed++; cf = f; cp = p; }
    if (changed == 1)
        snprintf(msg, len, "UNDONE · P%d %s %d › %d", cp + 1, fields[cf].name, fields[cf].a[cp], fields[cf].b[cp]);
    else if (before.round != after.round || before.turn != after.turn)
        snprintf(msg, len, "UNDONE · TURN");
    else if (before.pending != after.pending)
        snprintf(msg, len, "UNDONE · CP GAIN");
    else
        snprintf(msg, len, "UNDONE · %s", after.over ? "END" : "PHASE");
    return true;
}

int Game::winner() const {
    int a = vp(0), b = vp(1);
    return a == b ? -1 : (a > b ? 0 : 1);
}

void Game::qr_payload(char *out, size_t len) const {
    snprintf(out, len, "40K;R%d;P1=%d:%d+%d;P2=%d:%d+%d", s_.round, vp(0), s_.prim[0], s_.sec[0], vp(1), s_.prim[1],
             s_.sec[1]);
}

void Game::dump(uint8_t *out) const {
    memcpy(out, MAGIC, 3);
    memcpy(out + 3, &s_, sizeof(Snapshot));
    uint8_t sum = 0;
    for (size_t i = 0; i < sizeof(Snapshot); i++) sum += out[3 + i];
    out[3 + sizeof(Snapshot)] = sum;
}

bool Game::load(const uint8_t *d, size_t len) {
    if (!d || len < SAVE_SIZE || memcmp(d, MAGIC, 3) != 0) return false;
    uint8_t sum = 0;
    for (size_t i = 0; i < sizeof(Snapshot); i++) sum += d[3 + i];
    if (sum != d[3 + sizeof(Snapshot)]) return false;
    Snapshot s;
    memcpy(&s, d + 3, sizeof(Snapshot));
    if (s.round < 1 || s.round > rules::ROUNDS || s.turn > 1 || s.first > 1 || s.phase >= rules::PHASES) return false;
    s_ = s;
    undo_n_ = 0;
    started_ = true;
    return true;
}
