// Host renderer: draws every Auspex screen with the real UI code and writes PPM images.
// Build: pio run -e render      Run: .pio/build/render/program <outdir>
#ifndef ARDUINO
#include <lvgl.h>
#include <stdio.h>
#include <stdlib.h>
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

static void dump(const char *name);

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
    dump(name);
}

static void dump(const char *name) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", outdir, name);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    fwrite(rgb, 1, sizeof rgb, f);
    fclose(f);
    printf("wrote %s\n", path);
}

// platform hooks for the transition: blit into the frame, a fake 25 fps clock that dumps each frame
static bool anim_dump = false;
static int anim_frame = 0;
static const char *anim_prefix = "anim";
static uint32_t anim_t = 0;
static void host_blit(int x, int y, int w, int h, const uint16_t *px) {
    for (int r = 0; r < h; r++)
        for (int c = 0; c < w; c++) {
            uint16_t v = px[r * w + c];
            uint8_t *o = rgb + ((y + r) * W + (x + c)) * 3;
            o[0] = (uint8_t)(((v >> 11) & 0x1F) * 255 / 31);
            o[1] = (uint8_t)(((v >> 5) & 0x3F) * 255 / 63);
            o[2] = (uint8_t)((v & 0x1F) * 255 / 31);
        }
}
static void dump(const char *name);
static uint32_t host_clock() {
    if (anim_dump) {
        char n[32];
        snprintf(n, sizeof n, "%s_%03d", anim_prefix, anim_frame++);
        dump(n);
    }
    anim_t += 40;
    return anim_t;
}
static void *host_alloc(size_t n) { return malloc(n); }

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

    UiPlatform plat = {host_blit, host_alloc, host_clock, nullptr, nullptr};
    ui_set_platform(plat);
    ui_init(nullptr, 0, save, UI_SETTINGS_DEFAULT, nullptr);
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

    {   // new-round transition, frame by frame at 25 fps, through the same code path as the board
        Game keep = g;
        g.add_secondary(1, 4);
        ui_debug_show(View::End);
        settle();
        g.end_turn();
        anim_dump = true;
        ui_debug_wipe(3);
        anim_dump = false;
        printf("transition: %d frames dumped\n", anim_frame);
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
    g.set_ready(0, true);
    ui_debug_show(View::Confirm);
    shot("14b_confirm_battle_ready");

    g.add_playtime_ms(2 * 3600000u + 47 * 60000u);
    g.finish();
    {   // end-of-game transition: winner card, then the result
        anim_dump = true;
        anim_prefix = "finish";
        anim_frame = 0;
        ui_debug_wipe(0);
        anim_dump = false;
    }
    ui_debug_show(View::Result);
    shot("15_result");

    // widest numbers
    g.start(1);
    g.add_primary(0, 100); g.add_secondary(0, 88); g.add_primary(1, 99); g.add_secondary(1, 100);
    g.add_cp(0, 12); g.add_cp(1, 10);
    g.start_turn();
    ui_debug_show(View::Board);
    shot("16_board_wide_numbers");
    ui_set_battery(64, true);
    ui_debug_show(View::Board);
    shot("17_board_charging");
    ui_debug_show(View::Menu);
    shot("18_menu_charging");
    ui_set_battery(64, false);
    ui_debug_show(View::Menu);
    shot("18b_menu");
    ui_debug_settings({1, {3, 4}});   // mid brightness, green vs purple
    ui_debug_show(View::Board);
    shot("19_board_colours");
    ui_debug_show(View::Menu);
    shot("19b_menu_colours");
    printf("saves=%zu\n", saves);
    return 0;
}
#endif
