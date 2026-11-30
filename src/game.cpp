#include "game.h"

#include <stdio.h>
#include <string.h>

static const uint8_t MAGIC[3] = {'A', 'X', '4'};
// AX3 (v0.5) is AX4 without the battle-ready bytes at the end of the snapshot; still loaded. AX1/AX2 are not.
static const size_t AX3_SNAPSHOT = sizeof(Snapshot) - 2;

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
    play_ms_ = 0;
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

void Game::set_ready(int p, bool on) {
    uint8_t v = on ? rules::BATTLE_READY_VP : 0;
    if (s_.ready[p] == v) return;
    push();
    s_.ready[p] = v;
}

void Game::start_turn() {
    push();
    s_.pending = 0;
}

bool Game::last_turn() const { return is_last_turn() && s_.round >= rules::ROUNDS; }

bool Game::end_turn() {
    if (last_turn()) return false;
    push();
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
    const Field fields[4] = {{before.cp, after.cp, "CP"}, {before.prim, after.prim, "PRI"},
                             {before.sec, after.sec, "SEC"}, {before.ready, after.ready, "READY"}};
    int changed = 0, cf = 0, cp = 0;
    for (int f = 0; f < 4; f++)
        for (int p = 0; p < 2; p++)
            if (fields[f].b[p] != fields[f].a[p]) { changed++; cf = f; cp = p; }
    if (changed == 1)
        snprintf(msg, len, "UNDONE · P%d %s %d › %d", cp + 1, fields[cf].name, fields[cf].a[cp], fields[cf].b[cp]);
    else if (before.round != after.round || before.turn != after.turn)
        snprintf(msg, len, "UNDONE · TURN");
    else if (before.pending != after.pending)
        snprintf(msg, len, "UNDONE · START OF TURN");
    else
        snprintf(msg, len, "UNDONE · %s", after.over ? "END" : "CHANGE");
    return true;
}

int Game::winner() const {
    int a = vp(0), b = vp(1);
    return a == b ? -1 : (a > b ? 0 : 1);
}

void Game::add_playtime_ms(uint32_t ms) {
    if (!started_ || s_.over) return;
    if (play_ms_ + ms < play_ms_) play_ms_ = UINT32_MAX;  // ~49 days: saturate
    else play_ms_ += ms;
}

void Game::playtime_text(char *out, size_t len) const {
    uint32_t m = playtime_s() / 60;
    snprintf(out, len, "%u:%02u", (unsigned)(m / 60), (unsigned)(m % 60));
}

void Game::qr_payload(char *out, size_t len) const {
    char t[16];
    playtime_text(t, sizeof t);
    snprintf(out, len, "40K;R%d;P1=%d:%d+%d+%d;P2=%d:%d+%d+%d;T=%s", s_.round, vp(0), s_.prim[0], s_.sec[0],
             s_.ready[0], vp(1), s_.prim[1], s_.sec[1], s_.ready[1], t);
}

void Game::dump(uint8_t *out) const {
    memcpy(out, MAGIC, 3);
    memcpy(out + 3, &s_, sizeof(Snapshot));
    uint8_t *t = out + 3 + sizeof(Snapshot);
    for (int i = 0; i < 4; i++) t[i] = (uint8_t)(play_ms_ >> (8 * i));
    uint8_t sum = 0;
    for (size_t i = 0; i < sizeof(Snapshot) + 4; i++) sum += out[3 + i];
    out[SAVE_SIZE - 1] = sum;
}

bool Game::load(const uint8_t *d, size_t len) {
    if (!d || len < 3 || d[0] != 'A' || d[1] != 'X' || (d[2] != '3' && d[2] != '4')) return false;
    const size_t snap = d[2] == '4' ? sizeof(Snapshot) : AX3_SNAPSHOT, body = snap + 4;
    if (len < 3 + body + 1) return false;
    uint8_t sum = 0;
    for (size_t i = 0; i < body; i++) sum += d[3 + i];
    if (sum != d[3 + body]) return false;
    Snapshot s;
    memset(&s, 0, sizeof s);
    memcpy(&s, d + 3, snap);
    if (s.round < 1 || s.round > rules::ROUNDS || s.turn > 1 || s.first > 1 || s.pending > 1 || s.over > 1) return false;
    for (int p = 0; p < 2; p++)
        if (s.ready[p] && s.ready[p] != rules::BATTLE_READY_VP) return false;
    s_ = s;
    const uint8_t *t = d + 3 + snap;
    play_ms_ = (uint32_t)t[0] | ((uint32_t)t[1] << 8) | ((uint32_t)t[2] << 16) | ((uint32_t)t[3] << 24);
    undo_n_ = 0;
    started_ = true;
    return true;
}
