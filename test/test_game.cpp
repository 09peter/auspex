// Host test for the game logic. Run: make -C test
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src/game.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

static int walk_to_end(Game &g, int turns[][2], int *n) {
    *n = 0;
    for (;;) {
        if (g.pending()) {
            turns[*n][0] = g.round();
            turns[*n][1] = g.turn();
            (*n)++;
            g.add_cp(0, 1);
            g.add_cp(1, 1);
            g.start_turn();
        }
        if (!g.end_turn()) return 0;
    }
}

int main() {
    char msg[64];
    Game g;
    CHECK(!g.started());
    g.start(0);
    CHECK(g.started() && g.pending() && g.round() == 1 && g.turn() == 0);

    CHECK(!g.primary_at_start() && !g.primary_at_end());   // round 1: no primary
    g.add_cp(0, 2);
    g.add_cp(1, 1);
    g.start_turn();
    CHECK(g.cp(0) == 2 && g.cp(1) == 1 && !g.pending());
    g.add_cp(0, -1);
    g.add_cp(0, -5);  // clamps at 0
    CHECK(g.cp(0) == 0);
    CHECK(g.undo(msg, sizeof msg) && strcmp(msg, "UNDONE · P1 CP 0 › 1") == 0);
    CHECK(g.cp(0) == 1);
    g.add_cp(1, -9);
    size_t depth = g.undo_depth();
    g.add_cp(1, -1);  // already 0: no change, no undo entry
    CHECK(g.undo_depth() == depth);
    CHECK(g.undo(msg, sizeof msg) && strcmp(msg, "UNDONE · P2 CP 0 › 1") == 0);

    // full game: 5 rounds x 2 turns
    g.start(0);
    g.add_primary(0, 5);
    g.add_secondary(0, 4);
    CHECK(g.vp(0) == 9);
    int turns[32][2], n;
    walk_to_end(g, turns, &n);
    CHECK(n == 10);
    for (int i = 0; i < 10; i++) CHECK(turns[i][0] == i / 2 + 1 && turns[i][1] == i % 2);
    CHECK(g.round() == 5 && g.turn() == 1 && g.last_turn());
    CHECK(!g.primary_at_start() && g.primary_at_end());    // player going last: primary at the end
    CHECK(g.cp(0) == 10 && g.cp(1) == 10);
    Snapshot before = g.snapshot();
    CHECK(!g.end_turn() && g.snapshot() == before);

    // save / load round trip; corruption and erased flash rejected
    uint8_t d[Game::SAVE_SIZE];
    g.dump(d);
    Game h;
    CHECK(h.load(d, sizeof d) && h.snapshot() == g.snapshot() && h.started());
    d[5] ^= 1;
    CHECK(!Game().load(d, sizeof d));
    uint8_t erased[Game::SAVE_SIZE];
    memset(erased, 0xFF, sizeof erased);
    CHECK(!Game().load(erased, sizeof erased));
    CHECK(!Game().load(nullptr, 0));

    // a v0.5 save (AX3: no battle-ready bytes) still loads
    {
        uint8_t v3[Game::SAVE_SIZE] = {'A', 'X', '3'};
        const size_t snap = sizeof(Snapshot) - 2;
        memcpy(v3 + 3, &g.snapshot(), snap);
        uint8_t sum = 0;
        for (size_t i = 0; i < snap + 4; i++) sum += v3[3 + i];
        v3[3 + snap + 4] = sum;
        Game r;
        CHECK(r.load(v3, 3 + snap + 5) && r.snapshot() == g.snapshot() && !r.ready(0));
    }

    // battle ready: +10 VP, undoable, in the QR
    g.set_ready(1, true);
    CHECK(g.ready(1) && g.vp(1) == 10 && g.winner() == 1);
    g.set_ready(1, true);   // no change: no undo entry
    CHECK(g.undo(msg, sizeof msg) && strcmp(msg, "UNDONE · P2 READY 10 › 0") == 0 && g.vp(1) == 0);
    g.set_ready(0, true);

    g.finish();
    CHECK(g.over() && g.winner() == 0);
    g.qr_payload(msg, sizeof msg);
    CHECK(strcmp(msg, "40K;R5;P1=19:5+4+10;P2=0:0+0+0;T=0:00") == 0);
    CHECK(g.undo(msg, sizeof msg) && strcmp(msg, "UNDONE · END") == 0 && !g.over());

    // old save format (with phases) is rejected
    {
        uint8_t old[Game::SAVE_SIZE + 1] = {'A', 'X', '1'};
        CHECK(!Game().load(old, sizeof old));
    }

    // second player first
    g.start(1);
    g.start_turn();
    CHECK(!g.last_turn());
    g.end_turn();
    CHECK(g.turn() == 0 && g.round() == 1 && g.pending());
    CHECK(g.undo(msg, sizeof msg) && strcmp(msg, "UNDONE · TURN") == 0 && g.turn() == 1 && !g.pending());
    CHECK(g.undo(msg, sizeof msg) && strcmp(msg, "UNDONE · START OF TURN") == 0 && g.pending());
    // round 2 onwards: primary at the start
    g.start_turn(); g.end_turn(); g.start_turn(); g.end_turn();
    CHECK(g.round() == 2 && g.primary_at_start() && !g.primary_at_end());

    // undo depth bounded, oldest entries dropped
    for (int i = 0; i < Game::UNDO_DEPTH + 10; i++) g.add_cp(0, 1);
    CHECK(g.undo_depth() == (size_t)Game::UNDO_DEPTH);

    // playtime: counts while unfinished, stops at the end, survives save/load, not undone
    g.start(0);
    g.add_playtime_ms(2 * 3600000u + 35 * 60000u + 59000u);
    g.add_cp(0, 1);
    g.undo(msg, sizeof msg);
    g.playtime_text(msg, sizeof msg);
    CHECK(strcmp(msg, "2:35") == 0);
    {
        uint8_t d3[Game::SAVE_SIZE];
        g.dump(d3);
        Game r;
        CHECK(r.load(d3, sizeof d3) && r.playtime_s() == g.playtime_s());
    }
    g.finish();
    g.add_playtime_ms(600000);
    CHECK(g.playtime_s() == 2 * 3600 + 35 * 60 + 59);

    // longest QR payload (playtime included) fits a version-4 code (62 bytes at level M)
    g.start(0);
    g.add_primary(0, 250); g.add_secondary(0, 250); g.add_primary(1, 250); g.add_secondary(1, 250);
    g.set_ready(0, true); g.set_ready(1, true);
    g.qr_payload(msg, sizeof msg);
    g.add_playtime_ms(99u * 3600000u);
    g.qr_payload(msg, sizeof msg);
    CHECK(strlen(msg) <= 62);

    printf("game tests OK\n");
    return 0;
}
