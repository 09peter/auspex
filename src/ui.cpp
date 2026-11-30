// Auspex UI: round 466x466 layout ("fresh take": read-only scoreboard + per-player edit panel).
// All coordinates are panel pixels; the circle is centred at (233, 233).
#include "ui.h"

#include <lvgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

LV_FONT_DECLARE(barlow_16)
LV_FONT_DECLARE(barlow_22)
LV_FONT_DECLARE(barlow_30)
LV_FONT_DECLARE(barlow_38)
LV_FONT_DECLARE(barlow_52)
LV_FONT_DECLARE(barlow_72)
LV_FONT_DECLARE(barlow_120)

// ---- tuning knobs ----------------------------------------------------------
static const uint32_t BANNER_MS = 2500;
static const uint32_t DRIFT_MS = 60000;   // screensaver moves this often (AMOLED burn-in)
static const int DRIFT_PX = 14;
static const int LOW_BATTERY = 15;        // percent

// ---- colours -----------------------------------------------------------------
#define C_BG 0x000000
#define C_BTN 0x1E232B
#define C_BTN_DOWN 0x343B47
#define C_WHITE 0xF2F4F7
#define C_WHITE_DOWN 0xB9BEC6
#define C_MUTED 0x9AA3AF
#define C_LINE 0x1E232B
#define C_RED 0xFF6B6B
static const uint32_t PCOL[2] = {0x4DA3FF, 0xFF9A3D};
static const uint32_t PDIM[2] = {0x1C3550, 0x4A3018};
static const uint32_t PSAVER[2] = {0x2A5888, 0x8A5420};

static const int CX = 233, CY = 233;

// ---- actions -------------------------------------------------------------------
enum Act : intptr_t {
    A_PICK1, A_PICK2, A_START, A_RESUME,
    A_NEXT, A_UNDO, A_OPEN1, A_OPEN2, A_SETUP,
    A_CP_M, A_CP_P, A_PRI_M, A_PRI_P, A_SEC_M, A_SEC_P, A_DONE,
    A_G1_P, A_G1_M, A_G2_P, A_G2_M, A_SKIP, A_CONFIRM,
    A_FINISH, A_BACK, A_NEWGAME,
};

// ---- state --------------------------------------------------------------------------
static Game g;
static SaveFn save_fn = nullptr;
static uint8_t last_save[Game::SAVE_SIZE];
static View view = View::Setup;
static View before_saver = View::Setup;
static int first_pick = 0;
static int gain[2] = {rules::CP_GAIN, rules::CP_GAIN};
static int edit_p = 0;
static bool can_resume = false;
static char banner[48] = "";
static bool banner_alert = false;
static uint32_t banner_until = 0;
static uint32_t now = 0;
static int battery = -1;
static bool charging = false;
static uint32_t drift_at = 0;
static int drift_i = 0;

// ---- small builders ---------------------------------------------------------------------
static lv_obj_t *screen() {
    lv_obj_t *s = lv_obj_create(nullptr);
    lv_obj_remove_style_all(s);
    lv_obj_set_size(s, 466, 466);
    lv_obj_set_style_bg_color(s, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    return s;
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, int radius, uint32_t color) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

// text label: x/y = top-left, w = width (text centred inside), w = 0: size to content
static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *t, int x, int y, int w = 466) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, t);
    if (w > 0) {
        lv_obj_set_width(l, w);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_set_pos(l, x, y);
    return l;
}

static void on_event(lv_event_t *e);

static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, int radius, uint32_t bg, uint32_t bg_down, Act a) {
    lv_obj_t *b = box(parent, x, y, w, h, radius, bg);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg_down), LV_STATE_PRESSED);
    if (bg == C_BG) lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(b, on_event, LV_EVENT_ALL, (void *)a);
    return b;
}

static lv_obj_t *centred(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *t) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, t);
    lv_obj_center(l);
    return l;
}

// arc centred on the panel. Angles in degrees, 0 = 12 o'clock, clockwise.
static lv_obj_t *ring_arc(lv_obj_t *parent, float a0, float a1, uint32_t color, int width, int radius = 224) {
    lv_obj_t *a = lv_arc_create(parent);
    lv_obj_remove_style_all(a);
    int box_r = radius + width / 2;
    lv_obj_set_size(a, box_r * 2, box_r * 2);
    lv_obj_set_pos(a, CX - box_r, CY - box_r);
    lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(color), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(a, LV_OPA_COVER, LV_PART_MAIN);
    lv_arc_set_bg_angles(a, (uint16_t)fmodf(a0 + 270.0f, 360.0f), (uint16_t)fmodf(a1 + 270.0f, 360.0f));
    lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
    return a;
}

static void set_arc_angles(lv_obj_t *a, float a0, float a1) {
    lv_arc_set_bg_angles(a, (uint16_t)fmodf(a0 + 270.0f, 360.0f), (uint16_t)fmodf(a1 + 270.0f, 360.0f));
}

static void set_color(lv_obj_t *o, uint32_t c) { lv_obj_set_style_bg_color(o, lv_color_hex(c), 0); }
static void set_arc_color(lv_obj_t *o, uint32_t c) { lv_obj_set_style_arc_color(o, lv_color_hex(c), LV_PART_MAIN); }
static void set_text_color(lv_obj_t *o, uint32_t c) { lv_obj_set_style_text_color(o, lv_color_hex(c), 0); }
static void show(lv_obj_t *o, bool on) {
    if (on) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void divider(lv_obj_t *parent) { box(parent, 232, 146, 2, 140, 0, C_LINE); }

// ---- shared widgets -------------------------------------------------------------------------
struct TurnRing { lv_obj_t *half[2]; lv_obj_t *pip[5]; };

static void turn_ring_make(lv_obj_t *s, TurnRing &r) {
    r.half[0] = ring_arc(s, 184, 356, PCOL[0], 8);   // P1: left half
    r.half[1] = ring_arc(s, 4, 176, PCOL[1], 8);     // P2: right half
    for (int i = 0; i < 5; i++) {
        float a = (-24 + i * 12) * (float)M_PI / 180.0f;
        int x = CX + (int)lroundf(196 * sinf(a)), y = CY - (int)lroundf(196 * cosf(a));
        r.pip[i] = box(s, x - 7, y - 7, 14, 14, LV_RADIUS_CIRCLE, C_WHITE);
    }
}

static void turn_ring_update(TurnRing &r, int active, int round) {
    for (int p = 0; p < 2; p++) set_arc_color(r.half[p], p == active ? PCOL[p] : PDIM[p]);
    for (int i = 0; i < 5; i++) {
        lv_obj_t *o = r.pip[i];
        int n = i + 1;
        int size = n < round ? 10 : (n == round ? 14 : 9);
        lv_obj_set_size(o, size, size);
        float a = (-24 + i * 12) * (float)M_PI / 180.0f;
        lv_obj_set_pos(o, CX + (int)lroundf(196 * sinf(a)) - size / 2, CY - (int)lroundf(196 * cosf(a)) - size / 2);
        if (n < round) {
            set_color(o, C_WHITE);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(o, 0, 0);
        } else if (n == round) {
            set_color(o, PCOL[active]);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(o, 0, 0);
        } else {
            lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(o, 2, 0);
            lv_obj_set_style_border_color(o, lv_color_hex(0x3A4049), 0);
        }
    }
}

struct Side { lv_obj_t *btn, *name, *vp, *cp; };

static void side_make(lv_obj_t *s, Side &d, int p, int x, Act a) {
    d.btn = button(s, x, 122, 196, 180, 24, C_BG, C_BTN, a);
    lv_obj_set_flex_flow(d.btn, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(d.btn, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(d.btn, 4, 0);
    lv_obj_set_style_pad_top(d.btn, 4, 0);
    char t[4];
    snprintf(t, sizeof t, "P%d", p + 1);
    d.name = lv_label_create(d.btn);
    lv_obj_set_style_text_font(d.name, &barlow_22, 0);
    lv_obj_set_style_text_color(d.name, lv_color_hex(PCOL[p]), 0);
    lv_obj_set_style_text_letter_space(d.name, 2, 0);
    lv_label_set_text(d.name, t);
    d.vp = lv_label_create(d.btn);
    lv_obj_set_style_text_font(d.vp, &barlow_120, 0);
    lv_obj_set_style_text_color(d.vp, lv_color_hex(C_WHITE), 0);
    lv_label_set_text(d.vp, "0");
    lv_obj_t *row = lv_obj_create(d.btn);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(row, 5, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
    d.cp = lv_label_create(row);
    lv_obj_set_style_text_font(d.cp, &barlow_30, 0);
    lv_obj_set_style_text_color(d.cp, lv_color_hex(C_WHITE), 0);
    lv_label_set_text(d.cp, "0");
    lv_obj_t *cpl = lv_label_create(row);
    lv_obj_set_style_text_font(cpl, &barlow_16, 0);
    lv_obj_set_style_text_color(cpl, lv_color_hex(C_MUTED), 0);
    lv_obj_set_style_text_letter_space(cpl, 2, 0);
    lv_obj_set_style_pad_bottom(cpl, 4, 0);
    lv_label_set_text(cpl, "CP");
}

static void side_update(Side &d, int p) {
    lv_label_set_text_fmt(d.vp, "%d", g.vp(p));
    lv_label_set_text_fmt(d.cp, "%d", g.cp(p));
}

struct Pill { lv_obj_t *btn, *small, *big; };

static void pill_make(lv_obj_t *s, Pill &pl, Act a, const char *small, const char *big) {
    pl.btn = button(s, 113, 314, 240, 58, 29, C_WHITE, C_WHITE_DOWN, a);
    pl.small = text(pl.btn, &barlow_16, 0x000000, small, 26, 8, 0);
    lv_obj_set_style_text_letter_space(pl.small, 2, 0);
    pl.big = text(pl.btn, &barlow_30, 0x000000, big, 26, 22, 0);
    lv_obj_set_style_text_letter_space(pl.big, 1, 0);
    lv_obj_t *chev = text(pl.btn, &barlow_30, 0x000000, "›", 0, 0, 0);
    lv_obj_align(chev, LV_ALIGN_RIGHT_MID, -20, -2);
}

// ---- screens ------------------------------------------------------------------------------------
static struct {
    lv_obj_t *s, *batt, *pick[2], *pick_l[2], *resume;
    lv_obj_t *half[2];
} su;
static struct {
    lv_obj_t *s, *head, *phase, *bar[5], *toast, *toast_l;
    TurnRing ring; Side side[2]; Pill pill;
} bd;
static struct {
    lv_obj_t *s, *ring, *name, *total, *val[3];
} pl;
static struct {
    lv_obj_t *s, *title, *name[2], *gain[2], *info[2];
    TurnRing ring;
} cm;
static struct {
    lv_obj_t *s; TurnRing ring; Side side[2];
} cf;
static struct {
    lv_obj_t *s, *arc[2], *title, *score[2], *qr;
} rs;
static struct {
    lv_obj_t *s, *wrap, *v[2], *info;
} sv;

static void build_setup() {
    lv_obj_t *s = su.s = screen();
    su.half[0] = ring_arc(s, 184, 356, PCOL[0], 8);
    su.half[1] = ring_arc(s, 4, 176, PDIM[1], 8);
    su.batt = text(s, &barlow_16, C_MUTED, "", 0, 34);
    lv_obj_t *t = text(s, &barlow_38, C_WHITE, "AUSPEX", 0, 62);
    lv_obj_set_style_text_letter_space(t, 7, 0);
    lv_obj_t *q = text(s, &barlow_16, C_MUTED, "WHO GOES FIRST?", 0, 108);
    lv_obj_set_style_text_letter_space(q, 2, 0);
    for (int p = 0; p < 2; p++) {
        su.pick[p] = button(s, p ? 252 : 64, 150, 150, 150, LV_RADIUS_CIRCLE, PCOL[p], PCOL[p], p ? A_PICK2 : A_PICK1);
        su.pick_l[p] = centred(su.pick[p], &barlow_52, 0x000000, "");
        lv_label_set_text(su.pick_l[p], p ? "P2" : "P1");
    }
    Pill pill;
    pill_make(s, pill, A_START, "NEW GAME", "START");
    su.resume = button(s, 173, 384, 120, 46, 23, C_BTN, C_BTN_DOWN, A_RESUME);
    lv_obj_t *r = centred(su.resume, &barlow_16, C_WHITE, "RESUME");
    lv_obj_set_style_text_letter_space(r, 2, 0);
}

static void update_setup() {
    for (int p = 0; p < 2; p++) {
        bool on = p == first_pick;
        set_arc_color(su.half[p], on ? PCOL[p] : PDIM[p]);
        lv_obj_set_style_bg_opa(su.pick[p], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(su.pick[p], on ? 0 : 3, 0);
        lv_obj_set_style_border_color(su.pick[p], lv_color_hex(PDIM[p]), 0);
        set_text_color(su.pick_l[p], on ? 0x000000 : PCOL[p]);
    }
    show(su.resume, can_resume);
    if (battery >= 0) lv_label_set_text_fmt(su.batt, charging ? "%d%% · CHARGING" : "%d%%", battery);
    else lv_label_set_text(su.batt, "");
}

static void build_board() {
    lv_obj_t *s = bd.s = screen();
    turn_ring_make(s, bd.ring);
    bd.head = lv_obj_create(s);
    lv_obj_remove_style_all(bd.head);
    lv_obj_set_pos(bd.head, 103, 52);
    lv_obj_set_size(bd.head, 260, 64);
    lv_obj_add_flag(bd.head, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(bd.head, on_event, LV_EVENT_ALL, (void *)A_SETUP);
    bd.phase = text(bd.head, &barlow_38, C_WHITE, "", 0, 6, 260);
    lv_obj_set_style_text_letter_space(bd.phase, 2, 0);
    for (int i = 0; i < 5; i++) bd.bar[i] = box(bd.head, 65 + i * 27, 52, 22, 4, 2, C_WHITE);
    bd.toast = box(s, 103, 58, 260, 50, 25, C_BTN);
    bd.toast_l = centred(bd.toast, &barlow_22, C_WHITE, "");
    lv_obj_set_style_text_letter_space(bd.toast_l, 1, 0);
    side_make(s, bd.side[0], 0, 34, A_OPEN1);
    side_make(s, bd.side[1], 1, 236, A_OPEN2);
    divider(s);
    pill_make(s, bd.pill, A_NEXT, "NEXT", "");
    lv_obj_t *u = button(s, 199, 384, 68, 52, 26, C_BTN, C_BTN_DOWN, A_UNDO);
    lv_obj_t *ul = centred(u, &barlow_16, C_WHITE, "UNDO");
    lv_obj_set_style_text_letter_space(ul, 2, 0);
}

static void update_board() {
    int active = g.turn();
    turn_ring_update(bd.ring, active, g.round());
    lv_label_set_text(bd.phase, rules::PHASE_NAMES[g.phase()]);
    for (int i = 0; i < 5; i++) set_color(bd.bar[i], i <= g.phase() ? C_WHITE : 0x2A3038);
    bool low = battery >= 0 && battery < LOW_BATTERY && !charging;
    bool has_banner = banner[0] && now < banner_until;
    if (has_banner) {
        lv_label_set_text(bd.toast_l, banner);
        set_color(bd.toast, banner_alert ? C_RED : C_BTN);
        set_text_color(bd.toast_l, banner_alert ? 0x000000 : C_WHITE);
    } else if (low) {
        lv_label_set_text_fmt(bd.toast_l, "BATTERY %d%% · SAVED", battery);
        set_color(bd.toast, C_RED);
        set_text_color(bd.toast_l, 0x000000);
    }
    show(bd.toast, has_banner || low);
    show(bd.head, !(has_banner || low));
    for (int p = 0; p < 2; p++) side_update(bd.side[p], p);
    bool very_end = g.phase() == rules::PHASES - 1 && g.turn() != g.first() && g.round() >= rules::ROUNDS;
    const char *next = very_end ? "END GAME"
                       : g.phase() < rules::PHASES - 1 ? rules::PHASE_NAMES[g.phase() + 1]
                                                       : "END TURN";
    lv_label_set_text(bd.pill.big, next);
}

static void build_player() {
    lv_obj_t *s = pl.s = screen();
    pl.ring = ring_arc(s, 1, 359, PCOL[0], 8);
    pl.name = text(s, &barlow_22, PCOL[0], "P1", 0, 0, 0);
    pl.total = text(s, &barlow_22, C_WHITE, "", 0, 0, 0);
    static const char *const caps[3] = {"CP", "PRIMARY", "SECONDARY"};
    static const Act acts[3][2] = {{A_CP_M, A_CP_P}, {A_PRI_M, A_PRI_P}, {A_SEC_M, A_SEC_P}};
    static const int ys[3] = {100, 196, 282};
    for (int r = 0; r < 3; r++) {
        int y = ys[r];
        lv_obj_t *m = button(s, 82, y, 88, 74, 22, C_BTN, C_BTN_DOWN, acts[r][0]);
        centred(m, &barlow_38, C_WHITE, "–");
        lv_obj_t *p = button(s, 296, y, 88, 74, 22, C_BTN, C_BTN_DOWN, acts[r][1]);
        centred(p, &barlow_38, C_WHITE, "+");
        pl.val[r] = text(s, &barlow_52, C_WHITE, "0", 170, y + 10, 126);
        lv_obj_t *c = text(s, &barlow_16, C_MUTED, caps[r], 170, y + 50, 126);
        lv_obj_set_style_text_letter_space(c, 2, 0);
    }
    box(s, 120, 186, 226, 1, 0, C_LINE);
    lv_obj_t *d = button(s, 158, 372, 150, 52, 26, C_WHITE, C_WHITE_DOWN, A_DONE);
    lv_obj_t *dl = centred(d, &barlow_22, 0x000000, "DONE");
    lv_obj_set_style_text_letter_space(dl, 2, 0);
}

static void update_player() {
    int p = edit_p;
    set_arc_color(pl.ring, PCOL[p]);
    lv_label_set_text_fmt(pl.name, "P%d", p + 1);
    set_text_color(pl.name, PCOL[p]);
    lv_label_set_text_fmt(pl.total, "%d VP", g.vp(p));
    lv_obj_update_layout(pl.s);
    int wn = lv_obj_get_width(pl.name), wt = lv_obj_get_width(pl.total), gap = 10;
    int x0 = CX - (wn + gap + wt) / 2;
    lv_obj_set_pos(pl.name, x0, 58);
    lv_obj_set_pos(pl.total, x0 + wn + gap, 58);
    lv_label_set_text_fmt(pl.val[0], "%d", g.cp(p));
    lv_label_set_text_fmt(pl.val[1], "%d", g.primary(p));
    lv_label_set_text_fmt(pl.val[2], "%d", g.secondary(p));
}

static void build_command() {
    lv_obj_t *s = cm.s = screen();
    turn_ring_make(s, cm.ring);
    cm.title = text(s, &barlow_30, C_WHITE, "COMMAND PHASE", 0, 62);
    lv_obj_set_style_text_letter_space(cm.title, 2, 0);
    for (int p = 0; p < 2; p++) {
        int xc = p ? 331 : 135;
        cm.name[p] = text(s, &barlow_22, PCOL[p], p ? "P2" : "P1", xc - 70, 104, 140);
        lv_obj_set_style_text_letter_space(cm.name[p], 2, 0);
        lv_obj_t *plus = button(s, xc - 48, 136, 96, 56, 20, C_BTN, C_BTN_DOWN, p ? A_G2_P : A_G1_P);
        centred(plus, &barlow_38, C_WHITE, "+");
        cm.gain[p] = text(s, &barlow_52, PCOL[p], "+1", xc - 70, 204, 140);
        cm.info[p] = text(s, &barlow_16, C_MUTED, "", xc - 70, 248, 140);
        lv_obj_t *minus = button(s, xc - 48, 276, 96, 56, 20, C_BTN, C_BTN_DOWN, p ? A_G2_M : A_G1_M);
        centred(minus, &barlow_38, C_WHITE, "–");
    }
    divider(s);
    lv_obj_t *sk = button(s, 103, 348, 84, 52, 26, C_BTN, C_BTN_DOWN, A_SKIP);
    lv_obj_t *skl = centred(sk, &barlow_16, C_WHITE, "SKIP");
    lv_obj_set_style_text_letter_space(skl, 2, 0);
    lv_obj_t *ok = button(s, 195, 348, 168, 52, 26, C_WHITE, C_WHITE_DOWN, A_CONFIRM);
    lv_obj_t *okl = centred(ok, &barlow_22, 0x000000, "CONFIRM");
    lv_obj_set_style_text_letter_space(okl, 2, 0);
}

static void update_command() {
    turn_ring_update(cm.ring, g.turn(), g.round());
    for (int p = 0; p < 2; p++) {
        lv_label_set_text_fmt(cm.gain[p], "+%d", gain[p]);
        lv_label_set_text_fmt(cm.info[p], "CP %d › %d", g.cp(p), g.cp(p) + gain[p]);
    }
}

static void build_confirm() {
    lv_obj_t *s = cf.s = screen();
    turn_ring_make(s, cf.ring);
    lv_obj_t *t = text(s, &barlow_38, C_WHITE, "END GAME?", 0, 62);
    lv_obj_set_style_text_letter_space(t, 2, 0);
    side_make(s, cf.side[0], 0, 34, A_BACK);
    side_make(s, cf.side[1], 1, 236, A_BACK);
    for (int p = 0; p < 2; p++) lv_obj_clear_flag(cf.side[p].btn, LV_OBJ_FLAG_CLICKABLE);
    divider(s);
    Pill pill;
    pill_make(s, pill, A_FINISH, "FINAL SCORE", "FINISH");
    lv_obj_t *b = button(s, 193, 384, 80, 46, 23, C_BTN, C_BTN_DOWN, A_BACK);
    lv_obj_t *bl = centred(b, &barlow_16, C_WHITE, "BACK");
    lv_obj_set_style_text_letter_space(bl, 2, 0);
}

static void update_confirm() {
    turn_ring_update(cf.ring, g.turn(), g.round());
    for (int p = 0; p < 2; p++) side_update(cf.side[p], p);
}

static void build_result() {
    lv_obj_t *s = rs.s = screen();
    rs.arc[0] = ring_arc(s, 3, 180, PCOL[0], 12);
    rs.arc[1] = ring_arc(s, 183, 357, PCOL[1], 12);
    rs.title = text(s, &barlow_30, PCOL[0], "", 0, 62);
    lv_obj_set_style_text_letter_space(rs.title, 3, 0);
    lv_obj_t *qbox = box(s, 140, 116, 186, 186, 12, 0xFFFFFF);
    rs.qr = lv_qrcode_create(qbox, 162, lv_color_hex(0x000000), lv_color_hex(0xFFFFFF));
    lv_obj_center(rs.qr);
    for (int p = 0; p < 2; p++) {
        int x = p ? 332 : 38;
        lv_obj_t *n = text(s, &barlow_16, PCOL[p], p ? "P2" : "P1", x, 166, 96);
        lv_obj_set_style_text_letter_space(n, 2, 0);
        rs.score[p] = text(s, &barlow_52, C_WHITE, "0", x, 190, 96);
    }
    Pill pill;
    pill_make(s, pill, A_NEWGAME, "DONE", "NEW GAME");
}

static void update_result() {
    int w = g.winner();
    if (w < 0) {
        lv_label_set_text(rs.title, "DRAW");
        set_text_color(rs.title, C_WHITE);
    } else {
        lv_label_set_text_fmt(rs.title, "P%d WINS", w + 1);
        set_text_color(rs.title, PCOL[w]);
    }
    int a = g.vp(0), b = g.vp(1);
    float split = (a + b) ? 360.0f * a / (a + b) : 180.0f;
    if (split < 8) split = 8;
    if (split > 352) split = 352;
    // P1's share on the left (counter-clockwise from the top), P2's on the right
    set_arc_angles(rs.arc[0], 360 - split + 3, 357);
    set_arc_angles(rs.arc[1], 3, 360 - split - 3);
    for (int p = 0; p < 2; p++) lv_label_set_text_fmt(rs.score[p], "%d", g.vp(p));
    char q[48];
    g.qr_payload(q, sizeof q);
    lv_qrcode_update(rs.qr, q, strlen(q));
}

static void build_saver() {
    lv_obj_t *s = sv.s = screen();
    sv.wrap = lv_obj_create(s);
    lv_obj_remove_style_all(sv.wrap);
    lv_obj_set_size(sv.wrap, 300, 120);
    lv_obj_set_pos(sv.wrap, CX - 150, CY - 60);
    lv_obj_clear_flag(sv.wrap, LV_OBJ_FLAG_SCROLLABLE);
    sv.v[0] = text(sv.wrap, &barlow_72, PSAVER[0], "0", 0, 8, 130);
    box(sv.wrap, 149, 18, 2, 50, 0, 0x24282E);
    sv.v[1] = text(sv.wrap, &barlow_72, PSAVER[1], "0", 170, 8, 130);
    sv.info = text(sv.wrap, &barlow_16, 0x3A3F46, "", 0, 84, 300);
    lv_obj_set_style_text_letter_space(sv.info, 2, 0);
}

static void update_saver() {
    for (int p = 0; p < 2; p++) lv_label_set_text_fmt(sv.v[p], "%d", g.vp(p));
    lv_label_set_text_fmt(sv.info, "R%d · %s", g.round(), rules::PHASE_NAMES[g.phase()]);
    static const int8_t path[8][2] = {{0, 0}, {1, -1}, {2, 0}, {1, 1}, {0, 2}, {-1, 1}, {-2, 0}, {-1, -1}};
    int dx = path[drift_i % 8][0] * DRIFT_PX / 2, dy = path[drift_i % 8][1] * DRIFT_PX / 2;
    lv_obj_set_pos(sv.wrap, CX - 150 + dx, CY - 60 + dy);
}

// ---- controller ---------------------------------------------------------------------------------------
static lv_obj_t *screen_of(View v) {
    switch (v) {
        case View::Setup: return su.s;
        case View::Board: return bd.s;
        case View::Player: return pl.s;
        case View::Command: return cm.s;
        case View::Confirm: return cf.s;
        case View::Result: return rs.s;
        case View::Screensaver: return sv.s;
    }
    return bd.s;
}

static void refresh() {
    switch (view) {
        case View::Setup: update_setup(); break;
        case View::Board: update_board(); break;
        case View::Player: update_player(); break;
        case View::Command: update_command(); break;
        case View::Confirm: update_confirm(); break;
        case View::Result: update_result(); break;
        case View::Screensaver: update_saver(); break;
    }
}

static void go(View v) {
    view = v;
    refresh();
    if (lv_scr_act() != screen_of(v)) lv_scr_load(screen_of(v));
}

static void route() {
    if (g.over()) go(View::Result);
    else if (g.pending()) {
        gain[0] = gain[1] = rules::CP_GAIN;
        go(View::Command);
    } else go(View::Board);
}

static void save() {
    if (!save_fn || !g.started()) return;
    uint8_t d[Game::SAVE_SIZE];
    g.dump(d);
    if (memcmp(d, last_save, sizeof d) == 0) return;
    memcpy(last_save, d, sizeof d);
    save_fn(d, sizeof d);
}

static void set_banner(const char *t, bool alert) {
    snprintf(banner, sizeof banner, "%s", t);
    banner_alert = alert;
    banner_until = now + BANNER_MS;
}

static void act(Act a, lv_event_code_t code) {
    bool tap = code == LV_EVENT_SHORT_CLICKED;
    bool hold = code == LV_EVENT_LONG_PRESSED || code == LV_EVENT_LONG_PRESSED_REPEAT;
    int vp_step = tap ? 1 : (hold ? 5 : 0);
    int cp_step = (tap || code == LV_EVENT_LONG_PRESSED_REPEAT) ? 1 : 0;
    switch (a) {
        case A_PICK1: case A_PICK2: if (tap) { first_pick = a == A_PICK2; update_setup(); } return;
        case A_START: if (tap) { g.start(first_pick); can_resume = true; route(); } break;
        case A_RESUME: if (tap && can_resume) route(); return;
        case A_SETUP:
            if (code == LV_EVENT_LONG_PRESSED) { can_resume = true; go(View::Setup); }
            return;
        case A_NEXT:
            if (!tap) return;
            if (g.next_phase()) route();
            else go(View::Confirm);
            break;
        case A_UNDO: {
            if (!tap) return;
            char m[48];
            if (g.undo(m, sizeof m)) { set_banner(m, false); route(); }
            break;
        }
        case A_OPEN1: case A_OPEN2: if (tap) { edit_p = a == A_OPEN2; go(View::Player); } return;
        case A_CP_M: if (!cp_step) return; g.add_cp(edit_p, -cp_step); break;
        case A_CP_P: if (!cp_step) return; g.add_cp(edit_p, cp_step); break;
        case A_PRI_M: if (!vp_step) return; g.add_primary(edit_p, -vp_step); break;
        case A_PRI_P: if (!vp_step) return; g.add_primary(edit_p, vp_step); break;
        case A_SEC_M: if (!vp_step) return; g.add_secondary(edit_p, -vp_step); break;
        case A_SEC_P: if (!vp_step) return; g.add_secondary(edit_p, vp_step); break;
        case A_DONE: if (tap) go(View::Board); return;
        case A_G1_P: case A_G1_M: case A_G2_P: case A_G2_M: {
            if (!cp_step) return;
            int p = (a == A_G2_P || a == A_G2_M), d = (a == A_G1_P || a == A_G2_P) ? 1 : -1;
            gain[p] += d;
            if (gain[p] < 0) gain[p] = 0;
            if (gain[p] > 9) gain[p] = 9;
            update_command();
            return;
        }
        case A_SKIP: if (tap) { g.command_gain(0, 0); route(); } break;
        case A_CONFIRM: if (tap) { g.command_gain(gain[0], gain[1]); route(); } break;
        case A_FINISH: if (tap) { g.finish(); route(); } break;
        case A_BACK: if (tap) go(View::Board); return;
        case A_NEWGAME: if (tap) { can_resume = false; go(View::Setup); } return;
    }
    refresh();
    save();
}

static void on_event(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    if (c != LV_EVENT_SHORT_CLICKED && c != LV_EVENT_LONG_PRESSED && c != LV_EVENT_LONG_PRESSED_REPEAT) return;
    act((Act)(intptr_t)lv_event_get_user_data(e), c);
}

// ---- public -----------------------------------------------------------------------------------------------
void ui_init(const uint8_t *saved, size_t saved_len, SaveFn fn) {
    save_fn = fn;
    lv_indev_t *in = lv_indev_get_next(nullptr);
    if (in) {
        in->driver->long_press_time = 600;
        in->driver->long_press_repeat_time = 450;
    }
    build_setup();
    build_board();
    build_player();
    build_command();
    build_confirm();
    build_result();
    build_saver();
    if (g.load(saved, saved_len)) {
        g.dump(last_save);
        can_resume = !g.over();
        if (!g.over()) { route(); return; }
    }
    go(View::Setup);
}

void ui_tick(uint32_t t) {
    now = t;
    if (banner[0] && now >= banner_until) {
        banner[0] = 0;
        if (view == View::Board) update_board();
    }
    if (view == View::Screensaver && now - drift_at >= DRIFT_MS) {
        drift_at = now;
        drift_i++;
        update_saver();
    }
}

void ui_set_battery(int percent, bool chg) {
    if (percent == battery && chg == charging) return;
    battery = percent;
    charging = chg;
    if (view == View::Board || view == View::Setup) refresh();
}

void ui_screensaver(bool on) {
    if (on && view != View::Screensaver) {
        before_saver = view;
        drift_at = now;
        drift_i++;
        go(View::Screensaver);
    } else if (!on && view == View::Screensaver) {
        go(before_saver);
    }
}

bool ui_in_game() { return g.started() && !g.over(); }

Game &ui_game() { return g; }

void ui_debug_show(View v, int player) {
    edit_p = player;
    if (v == View::Command) gain[0] = 2, gain[1] = 1;
    go(v);
}

void ui_debug_banner(const char *t, bool alert) {
    set_banner(t, alert);
    refresh();
}

void ui_debug_drift(int dx, int dy) {
    (void)dx;
    (void)dy;
    drift_i = 1;
    if (view == View::Screensaver) update_saver();
}
