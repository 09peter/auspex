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

static void shot(const char *name) {
    settle();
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
    g.command_gain(3, 1);                              // R1 P1
    g.add_primary(0, 5);
    g.end_turn();
    g.command_gain(1, 1);                              // R1 P2
    g.add_primary(1, 5); g.add_secondary(1, 3);
    g.end_turn();
    ui_debug_show(View::Command);
    shot("04_command");
    g.command_gain(1, 1);                              // R2 P1 playing
    g.add_primary(0, 10); g.add_secondary(0, 9);
    g.add_primary(1, 5); g.add_secondary(1, 5);
    g.add_cp(0, -2);
    ui_debug_show(View::Board);
    shot("02_board_p1");

    ui_debug_show(View::Player, 0);
    shot("03_player_p1");

    ui_debug_show(View::Score, 0);
    shot("05_score_end_of_turn");

    ui_debug_show(View::Board);
    ui_debug_banner("UNDONE · P1 CP 4 › 3", false);
    shot("06_undo");

    ui_debug_banner("", false);
    ui_set_battery(8, false);
    lv_tick_inc(5000);
    ui_tick(100000);
    ui_debug_show(View::Board);
    shot("07_low_battery");
    ui_set_battery(82, false);

    g.end_turn();
    g.command_gain(0, 0);                              // R2 P2 playing
    ui_debug_show(View::Board);
    shot("08_board_p2");

    ui_debug_show(View::Screensaver);
    shot("09_screensaver");

    while (true) {                                     // play to the last turn
        if (g.pending()) g.command_gain(1, 1);
        if (g.last_turn()) break;
        g.end_turn();
    }
    g.add_primary(0, 21); g.add_secondary(0, 24);
    g.add_primary(1, 25); g.add_secondary(1, 8);
    ui_debug_show(View::Board);
    shot("10_board_last_turn");
    ui_debug_show(View::Confirm);
    shot("11_confirm");

    g.finish();
    ui_debug_show(View::Result);
    shot("12_result");

    // widest numbers
    g.start(1);
    g.add_primary(0, 100); g.add_secondary(0, 88); g.add_primary(1, 99); g.add_secondary(1, 100);
    g.add_cp(0, 12); g.add_cp(1, 10);
    g.command_gain(0, 0);
    ui_debug_show(View::Board);
    shot("13_board_wide_numbers");
    ui_debug_show(View::Screensaver);
    shot("14_screensaver_wide");
    printf("saves=%zu\n", saves);
    return 0;
}
#endif
