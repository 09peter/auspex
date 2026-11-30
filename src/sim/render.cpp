// Host renderer: draws every Auspex screen with the real UI code and writes PPM images.
// Build: pio run -e render      Run: .pio/build/render/program <outdir>
#ifndef ARDUINO
#include <lvgl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "../ui.h"

static const int W = 466, H = 466;
static uint8_t rgb[W * H * 3];
static const char *outdir = ".";

static void flush_cb(lv_disp_drv_t *drv, const lv_area_t *a, lv_color_t *px) {
    for (int y = a->y1; y <= a->y2; y++)
        for (int x = a->x1; x <= a->x2; x++, px++) {
            uint32_t c = lv_color_to32(*px);
            uint8_t *o = rgb + (y * W + x) * 3;
            o[0] = (c >> 16) & 0xFF;
            o[1] = (c >> 8) & 0xFF;
            o[2] = c & 0xFF;
        }
    lv_disp_flush_ready(drv);
}

static void settle(int ms = 200) {
    for (int i = 0; i < ms / 10; i++) {
        lv_tick_inc(10);
        lv_timer_handler();
    }
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(nullptr);
}

static void shot_now(const char *name);
static void shot(const char *name) {
    settle();
    shot_now(name);
}

static void shot_now(const char *name) {
    lv_obj_invalidate(lv_scr_act());
    lv_obj_invalidate(lv_layer_top());
    lv_refr_now(nullptr);
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", outdir, name);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    fwrite(rgb, 1, sizeof rgb, f);
    fclose(f);
    printf("wrote %s\n", path);
}

static size_t saves = 0;
static void save(const uint8_t *, size_t) { saves++; }

int main(int argc, char **argv) {
    if (argc > 1) outdir = argv[1];
    mkdir(outdir, 0755);
    lv_init();
    static lv_color_t buf[W * 60];
    static lv_disp_draw_buf_t db;
    lv_disp_draw_buf_init(&db, buf, nullptr, W * 60);
    static lv_disp_drv_t dd;
    lv_disp_drv_init(&dd);
    dd.hor_res = W;
    dd.ver_res = H;
    dd.flush_cb = flush_cb;
    dd.draw_buf = &db;
    lv_disp_drv_register(&dd);

    ui_init(nullptr, 0, save);
    ui_set_battery(82, false);
    shot("01_setup");

    Game &g = ui_game();
    g.start(0);
    ui_debug_show(View::Start);
    shot("03_start_r1");                               // round 1: CP only, no primary
    g.add_cp(0, 1); g.add_cp(1, 1);
    g.start_turn();                                    // R1 P1
    g.add_secondary(0, 4);
    g.end_turn();
    g.add_cp(0, 1); g.add_cp(1, 1);
    g.start_turn();                                    // R1 P2
    g.add_secondary(1, 3);
    g.end_turn();
    g.add_cp(0, 1); g.add_cp(1, 1);
    g.add_primary(0, 10);
    ui_debug_show(View::Start);
    shot("04_start_r2");                               // round 2: CP both + primary for P1
    g.start_turn();
    g.add_secondary(0, 10);
    g.add_primary(1, 5); g.add_secondary(1, 10);
    g.add_cp(0, -1);
    ui_debug_show(View::Board);
    shot("02_board_p1");

    ui_debug_show(View::Player, 0);
    shot("05_player_p1");

    ui_debug_show(View::End);
    shot("06_end_of_turn");

    ui_debug_show(View::Board);
    ui_debug_banner("P1 –1 CP · 1 LEFT", false);
    shot("07_spend_cp");
    ui_debug_banner("P2 HAS NO CP", true);
    shot("08_no_cp");

    ui_debug_banner("", false);
    ui_set_battery(8, false);
    lv_tick_inc(5000);
    ui_tick(100000);
    ui_debug_show(View::Board);
    shot("09_low_battery");
    ui_set_battery(82, false);

    g.end_turn();
    g.start_turn();                                    // R2 P2 playing
    ui_debug_show(View::Board);
    shot("10_board_p2");

    ui_debug_show(View::Screensaver);
    shot("11_screensaver");

    {   // the two screens around a round change (used for the transition mock-up)
        Game keep = g;
        g.add_secondary(1, 4);
        ui_debug_show(View::End);
        shot("20_end_r2_p2");
        g.end_turn();
        ui_debug_show(View::Start);
        shot("21_start_r3");
        g = keep;
    }

    {   // new-round transition frames: before = P2's end of turn in round 2
        Game keep = g;
        g.add_secondary(1, 4);
        Game before = g;
        const uint32_t at[] = {120, 220, 300, 500, 760, 860, 960, 1100};
        for (uint32_t ms : at) {
            g = before;
            ui_debug_show(View::End);
            g.end_turn();
            ui_debug_wipe(3, ms);
            char name[32];
            snprintf(name, sizeof name, "11w_wipe_%04ums", (unsigned)ms);
            shot_now(name);
        }
        g = keep;
    }
    ui_debug_show(View::Confirm);
    shot("11f_confirm_early");

    while (true) {                                     // play to the last turn
        if (g.pending()) { g.add_cp(0, 1); g.add_cp(1, 1); g.start_turn(); }
        if (g.last_turn()) break;
        g.end_turn();
    }
    g.add_primary(0, 21); g.add_secondary(0, 22);
    g.add_primary(1, 25); g.add_secondary(1, 5);
    ui_debug_show(View::Board);
    shot("12_board_last_turn");
    ui_debug_show(View::End);
    shot("13_end_of_game_primary");                    // last turn: primary at the end
    ui_debug_show(View::Confirm);
    shot("14_confirm");

    g.add_playtime_ms(2 * 3600000u + 47 * 60000u);
    g.finish();
    ui_debug_show(View::Result);
    shot("15_result");

    // widest numbers
    g.start(1);
    g.add_primary(0, 100); g.add_secondary(0, 88); g.add_primary(1, 99); g.add_secondary(1, 100);
    g.add_cp(0, 12); g.add_cp(1, 10);
    g.start_turn();
    ui_debug_show(View::Board);
    shot("16_board_wide_numbers");
    printf("saves=%zu\n", saves);
    return 0;
}
#endif
