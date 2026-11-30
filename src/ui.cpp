// Auspex UI: round 466x466 layout. Scoreboard + start-of-turn (CP, primary) + end-of-turn (secondaries).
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
LV_FONT_DECLARE(barlow_120)
LV_FONT_DECLARE(barlow_150)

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
#define C_WAIT 0x5E6570        // the waiting player's numbers
#define C_CHARGE 0x4CD07D
// player colours (menu): blue, orange, red, green, purple, yellow. Shades derive from the pick.
static const uint32_t PALETTE[] = {0x4DA3FF, 0xFF9A3D, 0xFF5C5C, 0x4CD07D, 0xB48CFF, 0xF2D04B};
static const int PALETTE_N = sizeof PALETTE / sizeof PALETTE[0];
static uint32_t PCOL[2], PDIM[2], PMID[2], PSAVER[2];   // PMID: the other player's share of the VP ring

static uint32_t shade(uint32_t c, int pct) {
    uint32_t r = ((c >> 16) & 0xFF) * pct / 100, g = ((c >> 8) & 0xFF) * pct / 100, b = (c & 0xFF) * pct / 100;
    return (r << 16) | (g << 8) | b;
}

static const int CX = 233, CY = 233;
static const int PIP_R = 208;   // round pips radius (ring centre line is 224)

// ---- actions -------------------------------------------------------------------
enum Act : intptr_t {
    A_PICK1, A_PICK2, A_START, A_RESUME,
    A_SCORE, A_UNDO, A_OPEN1, A_OPEN2, A_SPEND1, A_SPEND2, A_MENU,
    A_DONE, A_CONFIRM, A_ENDTURN, A_FINISH, A_BACK, A_NEWGAME,
    A_READY1, A_READY2, A_COLOR1, A_COLOR2, A_ENDGAME, A_MENUBACK, A_BRIGHT,   // A_BRIGHT + level
    A_ROW = 100,   // stepper buttons: A_ROW + row * 2 + (plus ? 1 : 0); the row's player/field depend on the screen
};

// ---- state --------------------------------------------------------------------------
static Game g;
static SaveFn save_fn = nullptr;
static uint8_t last_save[Game::SAVE_SIZE];
static View view = View::Setup;
static View before_saver = View::Setup;
static int first_pick = 0;
static int edit_p = 0;
static View menu_from = View::Setup;   // where the menu returns to
static bool can_resume = false;
static char banner[48] = "";
static bool banner_alert = false;
static uint32_t banner_until = 0;
static uint32_t now = 0;
static uint32_t menu_until = 0;        // the menu closes itself after this
static bool menu_dirty = false;        // colours changed: rebuild the screens when the menu closes
static UiSettings settings = UI_SETTINGS_DEFAULT;
static SettingsFn settings_fn = nullptr;
static uint32_t play_last = 0;         // playtime bookkeeping
static uint32_t play_saved_at = 0;
static const uint32_t MENU_TIMEOUT_MS = 15000;
static const uint32_t POP_MS = 180;
static const uint32_t PLAYTIME_SAVE_MS = 60000;
static int battery = -1;
static bool charging = false;
static int est_pct = -1;               // battery estimate: reference reading (not charging)
static uint32_t est_ms = 0;
static int est_min = -1;               // minutes left, -1 = not known yet
static uint32_t drift_at = 0;
static int drift_i = 0;

// ---- small builders ---------------------------------------------------------------------
static void on_event(lv_event_t *e);

static lv_obj_t *screen(bool menu = false) {
    lv_obj_t *s = lv_obj_create(nullptr);
    if (menu) lv_obj_add_event_cb(s, on_event, LV_EVENT_ALL, (void *)A_MENU);  // long press on empty space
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
static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *t, int x, int y, int w = 466,
                       int spacing = 0) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_letter_space(l, spacing, 0);
    lv_label_set_text(l, t);
    if (w > 0) {
        lv_obj_set_width(l, w);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_set_pos(l, x, y);
    return l;
}


static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, int radius, uint32_t bg, uint32_t bg_down, Act a) {
    lv_obj_t *b = box(parent, x, y, w, h, radius, bg);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg_down), LV_STATE_PRESSED);
    if (bg == C_BG) lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(b, on_event, LV_EVENT_ALL, (void *)a);
    return b;
}

static lv_obj_t *centred(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *t, int spacing = 0) {
    lv_obj_t *l = text(parent, font, color, t, 0, 0, 0, spacing);
    lv_obj_center(l);
    return l;
}

// arc centred on the panel. Angles in degrees, 0 = 12 o'clock, clockwise.
static void set_arc_angles(lv_obj_t *a, float a0, float a1) {
    lv_arc_set_bg_angles(a, (uint16_t)fmodf(a0 + 270.0f, 360.0f), (uint16_t)fmodf(a1 + 270.0f, 360.0f));
}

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
    set_arc_angles(a, a0, a1);
    lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
    return a;
}

static void set_color(lv_obj_t *o, uint32_t c) { lv_obj_set_style_bg_color(o, lv_color_hex(c), 0); }
static void set_arc_color(lv_obj_t *o, uint32_t c) { lv_obj_set_style_arc_color(o, lv_color_hex(c), LV_PART_MAIN); }
static void set_text_color(lv_obj_t *o, uint32_t c) { lv_obj_set_style_text_color(o, lv_color_hex(c), 0); }
static void show(lv_obj_t *o, bool on) {
    if (on) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

// value pop: when a number changes it flashes the accent colour and drops 6 px into place
struct Pop { lv_obj_t *o; lv_color_t to, from; };
static Pop pops[24];   // one per number label (labels are rebuilt with the screens: slots get reused)

static Pop &pop_of(lv_obj_t *o) {
    static int next = 0;
    for (Pop &p : pops)
        if (p.o == o) return p;
    Pop &p = pops[next++ % 24];
    p.o = o;
    return p;
}

static void pop_exec(void *var, int32_t v) {
    lv_obj_t *o = (lv_obj_t *)var;
    Pop &p = pop_of(o);
    lv_obj_set_style_text_color(o, lv_color_mix(p.to, p.from, (uint8_t)v), 0);
    lv_obj_set_style_translate_y(o, -6 * (255 - v) / 255, 0);
}

static void set_num(lv_obj_t *l, int value, uint32_t color, uint32_t accent) {
    char t[8];
    snprintf(t, sizeof t, "%d", value);
    bool changed = strcmp(lv_label_get_text(l), t) != 0;
    lv_label_set_text(l, t);
    lv_anim_del(l, nullptr);
    lv_obj_set_style_translate_y(l, 0, 0);
    set_text_color(l, color);
    if (!changed) return;
    Pop &p = pop_of(l);
    p.to = lv_color_hex(color);
    p.from = lv_color_hex(accent);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, l);
    lv_anim_set_exec_cb(&a, pop_exec);
    lv_anim_set_values(&a, 0, 255);
    lv_anim_set_time(&a, POP_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
    pop_exec(l, 0);
}

static void divider(lv_obj_t *parent) { box(parent, 232, 146, 2, 140, 0, C_LINE); }

// ---- shared widgets -------------------------------------------------------------------------
// Outer ring = VP split: P1's share counter-clockwise from the top (left), P2's clockwise (right).
// The player whose turn it is gets full colour. Pips at the top = rounds.
struct VpRing { lv_obj_t *arc[2]; lv_obj_t *pip[5]; };

static void vp_split(float &p1_from, float &p2_to) {
    int a = g.vp(0), b = g.vp(1);
    float split = (a + b) ? 360.0f * a / (a + b) : 180.0f;   // P1's share in degrees
    if (split < 8) split = 8;
    if (split > 352) split = 352;
    p1_from = 360 - split;
    p2_to = 360 - split;
}

static void vp_ring_make(lv_obj_t *s, VpRing &r, int width = 8, bool pips = true) {
    r.arc[0] = ring_arc(s, 184, 356, PCOL[0], width);
    r.arc[1] = ring_arc(s, 4, 176, PCOL[1], width);
    for (int i = 0; i < 5; i++) r.pip[i] = pips ? box(s, 0, 0, 14, 14, LV_RADIUS_CIRCLE, C_WHITE) : nullptr;
}

static void vp_ring_update(VpRing &r, int active, int round) {
    float b, e;
    vp_split(b, e);
    set_arc_angles(r.arc[0], b + 3, 357);
    set_arc_angles(r.arc[1], 3, e - 3);
    for (int p = 0; p < 2; p++) set_arc_color(r.arc[p], p == active || active < 0 ? PCOL[p] : PMID[p]);
    for (int i = 0; i < 5 && r.pip[i]; i++) {
        lv_obj_t *o = r.pip[i];
        int n = i + 1;
        int size = n < round ? 10 : (n == round ? 14 : 9);
        lv_obj_set_size(o, size, size);
        // pips sit just inside the ring, 10 deg apart: y 25..45, clear of the headers below them
        float a = (-20 + i * 10) * (float)M_PI / 180.0f;
        lv_obj_set_pos(o, CX + (int)lroundf(PIP_R * sinf(a)) - size / 2, CY - (int)lroundf(PIP_R * cosf(a)) - size / 2);
        if (n < round) {
            set_color(o, C_WHITE);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(o, 0, 0);
        } else if (n == round) {
            set_color(o, active < 0 ? C_WHITE : PCOL[active]);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(o, 0, 0);
        } else {
            lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(o, 2, 0);
            lv_obj_set_style_border_color(o, lv_color_hex(0x3A4049), 0);
        }
    }
}


// ---- scoreboard side: name + VP (tap: edit panel), CP chip (tap: spend 1) ----------------------
struct Side { lv_obj_t *btn, *name, *vp, *chip, *cp; };

static void side_make(lv_obj_t *s, Side &d, int p, int x, Act open, Act spend) {
    d.btn = button(s, x, 118, 196, 128, 24, C_BG, C_BTN, open);
    lv_obj_set_flex_flow(d.btn, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(d.btn, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(d.btn, 4, 0);
    lv_obj_set_style_pad_top(d.btn, 6, 0);
    d.name = text(d.btn, &barlow_22, PCOL[p], p ? "P2" : "P1", 0, 0, 0, 2);
    d.vp = text(d.btn, &barlow_120, C_WHITE, "0", 0, 0, 0);

    // CP chip: a quiet pill so it reads as tappable; each tap spends 1
    d.chip = button(s, x + 38, 252, 120, 50, 25, 0x12151A, C_BTN_DOWN, spend);
    lv_obj_set_flex_flow(d.chip, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(d.chip, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(d.chip, 6, 0);
    lv_obj_set_style_pad_bottom(d.chip, 8, 0);
    d.cp = text(d.chip, &barlow_30, C_WHITE, "0", 0, 0, 0);
    lv_obj_set_style_pad_bottom(text(d.chip, &barlow_16, C_MUTED, "CP", 0, 0, 0, 2), 3, 0);
}

// waiting: the player whose turn it is not, drawn dimmer
static void side_update(Side &d, int p, bool tappable, bool waiting = false) {
    set_text_color(d.name, waiting ? PMID[p] : PCOL[p]);
    set_num(d.vp, g.vp(p), waiting ? C_WAIT : C_WHITE, PCOL[p]);
    set_num(d.cp, g.cp(p), waiting ? C_MUTED : C_WHITE, PCOL[p]);
    if (tappable) {
        lv_obj_add_flag(d.btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(d.chip, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(d.chip, LV_OPA_COVER, 0);
    } else {
        lv_obj_clear_flag(d.btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(d.chip, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(d.chip, LV_OPA_TRANSP, 0);
    }
}

struct Pill { lv_obj_t *btn, *small, *big; };

static void pill_make(lv_obj_t *s, Pill &pl, Act a, const char *small, const char *big) {
    pl.btn = button(s, 113, 314, 240, 58, 29, C_WHITE, C_WHITE_DOWN, a);
    pl.small = text(pl.btn, &barlow_16, 0x000000, small, 26, 8, 0, 2);
    pl.big = text(pl.btn, &barlow_30, 0x000000, big, 26, 22, 0, 1);
    lv_obj_t *chev = text(pl.btn, &barlow_30, 0x000000, "›", 0, 0, 0);
    lv_obj_align(chev, LV_ALIGN_RIGHT_MID, -20, -2);
}

// ---- stepper panels: player edit, start of turn, end of turn ------------------------------------------
enum Field { F_CP, F_PRI, F_SEC };
enum PanelKind { K_PLAYER, K_START, K_END };
struct Row { lv_obj_t *minus, *plus, *val, *cap; int p; Field f; bool on; };
struct Panel {
    PanelKind kind;
    lv_obj_t *s, *ring, *head, *head2, *ok, *back;
    VpRing vp;
    Row row[3];
};
static Panel pl, st, en;

static const char *field_name(Field f) { return f == F_CP ? "CP" : f == F_PRI ? "PRIMARY" : "SECONDARY"; }
static int field_value(int p, Field f) { return f == F_CP ? g.cp(p) : f == F_PRI ? g.primary(p) : g.secondary(p); }

static void build_panel(Panel &P, PanelKind kind) {
    P.kind = kind;
    lv_obj_t *s = P.s = screen(true);
    P.ring = nullptr;
    if (kind == K_PLAYER) P.ring = ring_arc(s, 1, 359, PCOL[0], 8);
    else vp_ring_make(s, P.vp);
    P.head = text(s, &barlow_22, PCOL[0], "", 0, 0, 0);
    P.head2 = text(s, &barlow_22, C_WHITE, "", 0, 0, 0);
    for (int r = 0; r < 3; r++) {
        Row &R = P.row[r];
        R.minus = button(s, 82, 0, 88, 74, 22, C_BTN, C_BTN_DOWN, (Act)(A_ROW + r * 2));
        centred(R.minus, &barlow_38, C_WHITE, "–");
        R.plus = button(s, 296, 0, 88, 74, 22, C_BTN, C_BTN_DOWN, (Act)(A_ROW + r * 2 + 1));
        centred(R.plus, &barlow_38, C_WHITE, "+");
        R.val = text(s, &barlow_52, C_WHITE, "0", 170, 0, 126);
        R.cap = text(s, &barlow_16, C_MUTED, "", 160, 0, 146, 2);
    }
    P.back = nullptr;
    if (kind == K_PLAYER) {
        P.ok = button(s, 158, 372, 150, 52, 26, C_WHITE, C_WHITE_DOWN, A_DONE);
        centred(P.ok, &barlow_22, 0x000000, "DONE", 2);
    } else if (kind == K_START) {
        P.ok = button(s, 143, 352, 180, 52, 26, C_WHITE, C_WHITE_DOWN, A_CONFIRM);
        lv_obj_t *l = centred(P.ok, &barlow_22, 0x000000, "START TURN", 2);
    } else {
        P.back = button(s, 118, 352, 78, 50, 25, C_BTN, C_BTN_DOWN, A_BACK);
        centred(P.back, &barlow_16, C_WHITE, "BACK", 2);
        P.ok = button(s, 204, 352, 144, 50, 25, C_WHITE, C_WHITE_DOWN, A_ENDTURN);
        centred(P.ok, &barlow_22, 0x000000, "END TURN", 2);
    }
}

// which rows a panel shows right now
static void set_row(Row &r, int p, Field f, bool on = true) {
    r.p = p;
    r.f = f;
    r.on = on;
}

static void panel_rows(Panel &P) {
    int a = g.turn();
    Row *R = P.row;
    if (P.kind == K_PLAYER) {
        set_row(R[0], edit_p, F_CP);
        set_row(R[1], edit_p, F_PRI);
        set_row(R[2], edit_p, F_SEC);
    } else if (P.kind == K_START) {
        set_row(R[0], 0, F_CP);
        set_row(R[1], 1, F_CP);
        set_row(R[2], a, F_PRI, g.primary_at_start());
    } else {
        int r = 0;
        if (g.primary_at_end()) set_row(R[r++], a, F_PRI);
        set_row(R[r++], 0, F_SEC);
        set_row(R[r++], 1, F_SEC);
        if (r < 3) R[2].on = false;
    }
}

static void update_panel(Panel &P) {
    panel_rows(P);
    int n = 0;
    for (int r = 0; r < 3; r++) n += P.row[r].on;
    static const int ys3[3] = {96, 180, 264}, ys2[2] = {118, 214};
    const int *ys = n == 3 ? ys3 : ys2;
    if (P.kind == K_PLAYER) { static const int ysp[3] = {100, 196, 282}; ys = ysp; }
    int k = 0;
    for (int r = 0; r < 3; r++) {
        Row &R = P.row[r];
        lv_obj_t *objs[4] = {R.minus, R.plus, R.val, R.cap};
        for (lv_obj_t *o : objs) show(o, R.on);
        if (!R.on) continue;
        int y = ys[k++];
        lv_obj_set_y(R.minus, y);
        lv_obj_set_y(R.plus, y);
        lv_obj_set_y(R.val, y + 10);
        lv_obj_set_y(R.cap, y + 50);
        set_num(R.val, field_value(R.p, R.f), C_WHITE, PCOL[R.p]);
        if (P.kind == K_PLAYER) {
            lv_label_set_text(R.cap, field_name(R.f));
            set_text_color(R.cap, C_MUTED);
        } else {
            lv_label_set_text_fmt(R.cap, "P%d %s", R.p + 1, field_name(R.f));
            set_text_color(R.cap, PCOL[R.p]);
        }
    }
    // header: coloured part + white part, centred together
    int a = g.turn();
    if (P.kind == K_PLAYER) {
        set_arc_color(P.ring, PCOL[edit_p]);
        lv_label_set_text_fmt(P.head, "P%d", edit_p + 1);
        set_text_color(P.head, PCOL[edit_p]);
        lv_label_set_text_fmt(P.head2, "%d VP", g.vp(edit_p));
    } else {
        vp_ring_update(P.vp, a, g.round());
        lv_label_set_text_fmt(P.head, "P%d", a + 1);
        set_text_color(P.head, PCOL[a]);
        if (P.kind == K_START) lv_label_set_text_fmt(P.head2, "START OF TURN · R%d", g.round());
        else lv_label_set_text(P.head2, g.last_turn() ? "END OF GAME" : "END OF TURN");
    }
    lv_obj_update_layout(P.s);
    int w1 = lv_obj_get_width(P.head), w2 = lv_obj_get_width(P.head2), gap = 10;
    int x0 = CX - (w1 + gap + w2) / 2, y = P.kind == K_PLAYER ? 58 : (n == 3 ? 52 : 64);
    lv_obj_set_pos(P.head, x0, y);
    lv_obj_set_pos(P.head2, x0 + w1 + gap, y);
}

// ---- screens ------------------------------------------------------------------------------------
static struct {
    lv_obj_t *s, *batt, *pick[2], *pick_l[2], *resume;
    lv_obj_t *half[2];
} su;
static struct {
    lv_obj_t *s, *head, *who, *round, *toast, *toast_l, *chg, *chg_l;
    VpRing ring; Side side[2]; Pill pill;
} bd;
static struct {
    lv_obj_t *s, *sub, *ready[2]; VpRing ring; Side side[2];
} cf;
static struct {
    lv_obj_t *s, *batt, *bright[3], *bright_l[3], *swatch[2], *endgame;
} mn;
static struct {
    lv_obj_t *s, *title, *time, *score[2], *qr;
    VpRing ring;
} rs;
static struct {
    lv_obj_t *s, *wrap, *v[2], *info;
} sv;

static void build_setup() {
    lv_obj_t *s = su.s = screen(true);
    su.half[0] = ring_arc(s, 184, 356, PCOL[0], 8);
    su.half[1] = ring_arc(s, 4, 176, PDIM[1], 8);
    su.batt = text(s, &barlow_16, C_MUTED, "", 0, 34);
    text(s, &barlow_38, C_WHITE, "AUSPEX", 0, 62, 466, 7);
    text(s, &barlow_16, C_MUTED, "WHO GOES FIRST?", 0, 108, 466, 2);
    for (int p = 0; p < 2; p++) {
        su.pick[p] = button(s, p ? 252 : 64, 150, 150, 150, LV_RADIUS_CIRCLE, PCOL[p], PCOL[p], p ? A_PICK2 : A_PICK1);
        su.pick_l[p] = centred(su.pick[p], &barlow_52, 0x000000, "");
        lv_label_set_text(su.pick_l[p], p ? "P2" : "P1");
    }
    Pill pill;
    pill_make(s, pill, A_START, "NEW GAME", "START");
    su.resume = button(s, 173, 384, 120, 46, 23, C_BTN, C_BTN_DOWN, A_RESUME);
    centred(su.resume, &barlow_16, C_WHITE, "RESUME", 2);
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
    lv_obj_t *s = bd.s = screen(true);
    vp_ring_make(s, bd.ring);
    bd.head = lv_obj_create(s);
    lv_obj_remove_style_all(bd.head);
    lv_obj_set_pos(bd.head, 103, 50);
    lv_obj_set_size(bd.head, 260, 64);
    lv_obj_add_flag(bd.head, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(bd.head, on_event, LV_EVENT_ALL, (void *)A_MENU);
    bd.who = text(bd.head, &barlow_38, C_WHITE, "", 0, 4, 260, 2);
    bd.round = text(bd.head, &barlow_16, C_MUTED, "", 0, 46, 260, 2);
    bd.toast = box(s, 103, 58, 260, 50, 25, C_BTN);
    bd.toast_l = centred(bd.toast, &barlow_22, C_WHITE, "", 1);
    side_make(s, bd.side[0], 0, 34, A_OPEN1, A_SPEND1);
    side_make(s, bd.side[1], 1, 236, A_OPEN2, A_SPEND2);
    divider(s);
    pill_make(s, bd.pill, A_SCORE, "END OF TURN", "SCORE");
    lv_obj_t *u = button(s, 199, 384, 68, 52, 26, C_BTN, C_BTN_DOWN, A_UNDO);
    centred(u, &barlow_16, C_WHITE, "UNDO", 2);
    bd.chg = lv_obj_create(s);   // charging: bolt + percent right of UNDO
    lv_obj_remove_style_all(bd.chg);
    lv_obj_set_size(bd.chg, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(bd.chg, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bd.chg, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bd.chg, 4, 0);
    text(bd.chg, &lv_font_montserrat_14, C_CHARGE, LV_SYMBOL_CHARGE, 0, 0, 0);
    bd.chg_l = text(bd.chg, &barlow_16, C_CHARGE, "", 0, 0, 0, 1);
    lv_obj_align_to(bd.chg, u, LV_ALIGN_OUT_RIGHT_MID, 14, 0);
}

static void update_board() {
    int active = g.turn();
    vp_ring_update(bd.ring, active, g.round());
    lv_label_set_text_fmt(bd.who, "P%d TURN", active + 1);
    set_text_color(bd.who, PCOL[active]);
    lv_label_set_text_fmt(bd.round, g.last_turn() ? "ROUND %d / %d · LAST TURN" : "ROUND %d / %d", g.round(), rules::ROUNDS);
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
    for (int p = 0; p < 2; p++) side_update(bd.side[p], p, true, p != active);
    show(bd.chg, charging && battery >= 0);
    lv_label_set_text_fmt(bd.chg_l, "%d%%", battery);
    lv_label_set_text(bd.pill.small, g.last_turn() ? "END OF GAME" : "END OF TURN");
}

static void build_confirm() {
    lv_obj_t *s = cf.s = screen();
    vp_ring_make(s, cf.ring);
    text(s, &barlow_38, C_WHITE, "END GAME?", 0, 56, 466, 2);
    cf.sub = text(s, &barlow_16, C_MUTED, "", 0, 98, 466, 2);
    side_make(s, cf.side[0], 0, 34, A_BACK, A_BACK);
    side_make(s, cf.side[1], 1, 236, A_BACK, A_BACK);
    for (int p = 0; p < 2; p++) {   // battle ready toggles sit where the CP chips are
        show(cf.side[p].chip, false);
        cf.ready[p] = button(s, (p ? 236 : 34) + 23, 252, 150, 50, 25, 0x12151A, C_BTN_DOWN, p ? A_READY2 : A_READY1);
        centred(cf.ready[p], &barlow_16, C_MUTED, "BATTLE READY", 1);
    }
    divider(s);
    Pill pill;
    pill_make(s, pill, A_FINISH, "FINAL SCORE", "FINISH");
    lv_obj_t *b = button(s, 193, 384, 80, 46, 23, C_BTN, C_BTN_DOWN, A_BACK);
    centred(b, &barlow_16, C_WHITE, "BACK", 2);
}

static void update_confirm() {
    vp_ring_update(cf.ring, g.turn(), g.round());
    for (int p = 0; p < 2; p++) {
        side_update(cf.side[p], p, false);
        bool on = g.ready(p);
        set_color(cf.ready[p], on ? PCOL[p] : 0x12151A);
        lv_obj_set_style_border_width(cf.ready[p], on ? 0 : 2, 0);
        lv_obj_set_style_border_color(cf.ready[p], lv_color_hex(PDIM[p]), 0);
        set_text_color(lv_obj_get_child(cf.ready[p], 0), on ? 0x000000 : C_MUTED);
        lv_label_set_text(lv_obj_get_child(cf.ready[p], 0), on ? "BATTLE READY +10" : "BATTLE READY");
    }
    bool early = !g.last_turn() || g.pending();
    if (early) lv_label_set_text_fmt(cf.sub, "EARLY END · ROUND %d · SCORES AS THEY ARE", g.round());
    else lv_label_set_text(cf.sub, "");
}

static void build_result() {
    lv_obj_t *s = rs.s = screen();
    vp_ring_make(s, rs.ring, 12, false);
    rs.title = text(s, &barlow_30, PCOL[0], "", 0, 52, 466, 3);
    rs.time = text(s, &barlow_16, C_MUTED, "", 0, 88, 466, 2);
    lv_obj_t *qbox = box(s, 140, 116, 186, 186, 12, 0xFFFFFF);
    rs.qr = lv_qrcode_create(qbox, 162, lv_color_hex(0x000000), lv_color_hex(0xFFFFFF));
    lv_obj_center(rs.qr);
    for (int p = 0; p < 2; p++) {
        int x = p ? 332 : 38;
        text(s, &barlow_16, PCOL[p], p ? "P2" : "P1", x, 166, 96, 2);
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
    vp_ring_update(rs.ring, -1, g.round());
    for (int p = 0; p < 2; p++) lv_label_set_text_fmt(rs.score[p], "%d", g.vp(p));
    char t[16];
    g.playtime_text(t, sizeof t);
    lv_label_set_text_fmt(rs.time, "PLAYTIME %s", t);
    char q[64];
    g.qr_payload(q, sizeof q);
    lv_qrcode_update(rs.qr, q, strlen(q));
}

static void build_saver() {
    lv_obj_t *s = sv.s = screen();
    sv.wrap = lv_obj_create(s);
    lv_obj_remove_style_all(sv.wrap);
    lv_obj_set_size(sv.wrap, 400, 170);
    lv_obj_clear_flag(sv.wrap, LV_OBJ_FLAG_SCROLLABLE);
    sv.v[0] = text(sv.wrap, &barlow_150, PSAVER[0], "0", 0, 0, 190);
    box(sv.wrap, 199, 22, 2, 70, 0, 0x24282E);
    sv.v[1] = text(sv.wrap, &barlow_150, PSAVER[1], "0", 210, 0, 190);
    sv.info = text(sv.wrap, &barlow_22, 0x4A505A, "", 0, 128, 400, 3);
}

static void update_saver() {
    for (int p = 0; p < 2; p++) {
        lv_label_set_text_fmt(sv.v[p], "%d", g.vp(p));
        // three digits don't fit side by side at 150 px: drop to 120 for that player
        lv_obj_set_style_text_font(sv.v[p], g.vp(p) >= 100 ? &barlow_120 : &barlow_150, 0);
        lv_obj_set_y(sv.v[p], g.vp(p) >= 100 ? 14 : 0);
    }
    lv_label_set_text_fmt(sv.info, "R%d · P%d TURN", g.round(), g.turn() + 1);
    static const int8_t path[8][2] = {{0, 0}, {1, -1}, {2, 0}, {1, 1}, {0, 2}, {-1, 1}, {-2, 0}, {-1, -1}};
    int dx = path[drift_i % 8][0] * DRIFT_PX / 2, dy = path[drift_i % 8][1] * DRIFT_PX / 2;
    lv_obj_set_pos(sv.wrap, CX - 200 + dx, CY - 85 + dy);
}

// ---- long-press menu: battery, brightness, player colours, end game ---------------------------------------
static void build_menu() {
    lv_obj_t *s = mn.s = screen();
    ring_arc(s, 1, 359, 0x2A2F38, 8);
    text(s, &barlow_22, C_WHITE, "MENU", 0, 50, 466, 4);
    mn.batt = text(s, &barlow_16, C_MUTED, "", 0, 82, 466, 1);
    text(s, &barlow_16, C_MUTED, "BRIGHTNESS", 0, 116, 466, 2);
    static const char *names[3] = {"LOW", "MID", "HIGH"};
    for (int i = 0; i < 3; i++) {
        mn.bright[i] = button(s, 98 + i * 92, 140, 86, 50, 25, C_BTN, C_BTN_DOWN, (Act)(A_BRIGHT + i));
        mn.bright_l[i] = centred(mn.bright[i], &barlow_16, C_WHITE, names[i], 2);
    }
    text(s, &barlow_16, C_MUTED, "COLOURS · TAP TO CHANGE", 0, 206, 466, 2);
    for (int p = 0; p < 2; p++) {
        mn.swatch[p] = button(s, p ? 249 : 117, 230, 100, 64, 32, PCOL[p], PCOL[p], p ? A_COLOR2 : A_COLOR1);
        centred(mn.swatch[p], &barlow_30, 0x000000, p ? "P2" : "P1", 1);
    }
    mn.endgame = button(s, 153, 310, 160, 50, 25, C_BTN, C_BTN_DOWN, A_ENDGAME);
    centred(mn.endgame, &barlow_16, C_RED, "END GAME", 2);
    lv_obj_t *b = button(s, 163, 374, 140, 52, 26, C_WHITE, C_WHITE_DOWN, A_MENUBACK);
    centred(b, &barlow_22, 0x000000, "BACK", 2);
}

static void update_menu() {
    if (battery < 0) lv_label_set_text(mn.batt, "BATTERY –");
    else if (charging) lv_label_set_text_fmt(mn.batt, "BATTERY %d%% · CHARGING", battery);
    else if (est_min < 0) lv_label_set_text_fmt(mn.batt, "BATTERY %d%% · ESTIMATING TIME LEFT", battery);
    else if (est_min < 60) lv_label_set_text_fmt(mn.batt, "BATTERY %d%% · ~%d MIN LEFT", battery, est_min);
    else lv_label_set_text_fmt(mn.batt, "BATTERY %d%% · ~%d H %02d MIN LEFT", battery, est_min / 60, est_min % 60);
    for (int i = 0; i < 3; i++) {
        bool on = i == settings.brightness;
        set_color(mn.bright[i], on ? C_WHITE : C_BTN);
        lv_obj_set_style_bg_color(mn.bright[i], lv_color_hex(on ? C_WHITE_DOWN : C_BTN_DOWN), LV_STATE_PRESSED);
        set_text_color(mn.bright_l[i], on ? 0x000000 : C_WHITE);
    }
    for (int p = 0; p < 2; p++) {
        uint32_t c = PALETTE[settings.color[p]];
        set_color(mn.swatch[p], c);
        lv_obj_set_style_bg_color(mn.swatch[p], lv_color_hex(shade(c, 75)), LV_STATE_PRESSED);
    }
    show(mn.endgame, g.started() && !g.over());
}

// ---- new-round transition -------------------------------------------------------------------------------
// A white card with "ROUND n" wipes in from the left behind a 30-degree edge, holds, then wipes off to
// the right revealing the new screen. Each wipe eases in and out (cubic). Matches the approved GIF.
//
// Speed: redrawing the whole screen through LVGL every frame manages only a few frames per second, so
// the transition bypasses LVGL. The card and the new screen are rendered once into PSRAM (snapshots),
// then each frame only the strip the edge swept over since the last frame is copied straight to the
// panel. Wiping in needs no copy of the old screen: the panel still shows it.
static const uint32_t WIPE_IN_MS = 360, WIPE_HOLD_MS = 320, WIPE_OUT_MS = 360;
static const float WIPE_SLANT = 0.5774f;     // tan(30 deg)
static const int WIPE_STRIP = 4;             // rows per transfer: edge steps <= 4 * tan(30) ~ 2 px
static const int SCR = 466;
static UiPlatform plat = {};
static uint16_t *buf_card = nullptr, *buf_next = nullptr;
static uint16_t strip_buf[SCR * WIPE_STRIP];
static lv_obj_t *card_scr = nullptr, *card_top = nullptr, *card_num = nullptr;
static void route();

static float ease_cubic(float t) { return t < 0.5f ? 4 * t * t * t : 1 - 4 * (1 - t) * (1 - t) * (1 - t); }

static void build_card() {
    card_scr = screen();
    lv_obj_set_style_bg_color(card_scr, lv_color_hex(C_WHITE), 0);
    card_top = text(card_scr, &barlow_30, 0x000000, "ROUND", 0, 118, 466, 10);
    card_num = text(card_scr, &barlow_150, 0x000000, "", 0, 168);
}

static bool snap(lv_obj_t *obj, uint16_t *dst) {
    lv_img_dsc_t dsc;
    uint32_t need = lv_snapshot_buf_size_needed(obj, LV_IMG_CF_TRUE_COLOR);
    if (need > (uint32_t)SCR * SCR * sizeof(uint16_t)) return false;
    return lv_snapshot_take_to_buf(obj, LV_IMG_CF_TRUE_COLOR, &dsc, dst, need) == LV_RES_OK;
}

// copy what the edge passed over (top x went from e0 to e1) from src to the panel, in thin strips
static void sweep(const uint16_t *src, float e0, float e1) {
    if (e1 <= e0) return;
    for (int y0 = 0; y0 < SCR; y0 += WIPE_STRIP) {
        int y1 = y0 + WIPE_STRIP > SCR ? SCR : y0 + WIPE_STRIP;
        int xa = (int)floorf(e0 - (y1 - 1) * WIPE_SLANT), xb = (int)ceilf(e1 - y0 * WIPE_SLANT);
        if (xb < 0 || xa > SCR - 1) continue;
        if (xa < 0) xa = 0;
        if (xb > SCR - 1) xb = SCR - 1;
        xa &= ~1;      // the CO5300 wants even start, odd end
        xb |= 1;
        int w = xb - xa + 1, h = y1 - y0;
        for (int r = 0; r < h; r++) memcpy(strip_buf + r * w, src + (y0 + r) * SCR + xa, w * sizeof(uint16_t));
        plat.blit(xa, y0, w, h, strip_buf);
    }
}

static int wipe_phase(const uint16_t *src, uint32_t ms) {
    const float span = SCR + SCR * WIPE_SLANT;
    uint32_t t0 = plat.clock_ms();
    float e = 0;
    int frames = 0;
    for (;;) {
        uint32_t t = plat.clock_ms() - t0;
        float f = t >= ms ? 1.0f : (float)t / ms;
        float ne = ease_cubic(f) * span;
        sweep(src, e, ne);
        e = ne;
        frames++;
        if (f >= 1.0f) return frames;
    }
}

// round > 0: "ROUND n" on white. round 0: the end of the game, "WINNER Pn" on the winner's colour.
static void round_wipe(int round) {
    if (!plat.blit || !plat.clock_ms) { route(); return; }
    if (!buf_card && plat.alloc) buf_card = (uint16_t *)plat.alloc((size_t)SCR * SCR * sizeof(uint16_t));
    if (!buf_next && plat.alloc) buf_next = (uint16_t *)plat.alloc((size_t)SCR * SCR * sizeof(uint16_t));
    int w = g.winner();
    lv_obj_set_style_bg_color(card_scr, lv_color_hex(round || w < 0 ? C_WHITE : PCOL[w]), 0);
    lv_label_set_text(card_top, round ? "ROUND" : (w < 0 ? "DRAW" : "WINNER"));
    if (round) lv_label_set_text_fmt(card_num, "%d", round);
    else if (w < 0) lv_label_set_text_fmt(card_num, "%d", g.vp(0));
    else lv_label_set_text_fmt(card_num, "P%d", w + 1);
    if (!buf_card || !buf_next || !snap(card_scr, buf_card)) { route(); return; }
    if (plat.anim_begin) plat.anim_begin();
    uint32_t start = plat.clock_ms();
    int frames = wipe_phase(buf_card, WIPE_IN_MS);
    uint32_t hold = plat.clock_ms();
    route();                                   // the card covers the panel while the new screen renders
    bool have_next = snap(lv_scr_act(), buf_next);
    while (plat.clock_ms() - hold < WIPE_HOLD_MS) {}
    if (have_next) frames += wipe_phase(buf_next, WIPE_OUT_MS);
    lv_obj_invalidate(lv_scr_act());           // LVGL redraws the same picture; keeps its state in sync
    if (plat.anim_end) plat.anim_end(frames, plat.clock_ms() - start);
}

// ---- controller ---------------------------------------------------------------------------------------
static lv_obj_t *screen_of(View v) {
    switch (v) {
        case View::Setup: return su.s;
        case View::Board: return bd.s;
        case View::Player: return pl.s;
        case View::Start: return st.s;
        case View::End: return en.s;
        case View::Confirm: return cf.s;
        case View::Result: return rs.s;
        case View::Screensaver: return sv.s;
        case View::Menu: return mn.s;
    }
    return bd.s;
}

static Panel *panel_of(View v) {
    return v == View::Player ? &pl : v == View::Start ? &st : v == View::End ? &en : nullptr;
}

static void refresh() {
    switch (view) {
        case View::Setup: update_setup(); break;
        case View::Board: update_board(); break;
        case View::Player: case View::Start: case View::End: update_panel(*panel_of(view)); break;
        case View::Confirm: update_confirm(); break;
        case View::Result: update_result(); break;
        case View::Screensaver: update_saver(); break;
        case View::Menu: update_menu(); break;
    }
}

static void go(View v) {
    if (v != View::Menu) menu_until = 0;
    view = v;
    refresh();
    if (lv_scr_act() != screen_of(v)) lv_scr_load(screen_of(v));
}

static void route() {
    if (g.over()) go(View::Result);
    else if (g.pending()) go(View::Start);
    else go(View::Board);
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

static void step(int p, Field f, int n) {
    if (f == F_CP) g.add_cp(p, n);
    else if (f == F_PRI) g.add_primary(p, n);
    else g.add_secondary(p, n);
}

static void set_palette() {
    for (int p = 0; p < 2; p++) {
        uint32_t c = PALETTE[settings.color[p]];
        PCOL[p] = c;
        PDIM[p] = shade(c, 30);
        PMID[p] = shade(c, 60);
        PSAVER[p] = shade(c, 55);
    }
}

static void apply_settings(const UiSettings &ns) {
    bool ok = ns.brightness < 3 && ns.color[0] < PALETTE_N && ns.color[1] < PALETTE_N && ns.color[0] != ns.color[1];
    settings = ok ? ns : UI_SETTINGS_DEFAULT;
    set_palette();
    if (settings_fn) settings_fn(settings);
}

// colours are baked into the screens: build them all again (the menu stays)
static void build_screens() {
    lv_obj_t *old[] = {su.s, bd.s, pl.s, st.s, en.s, cf.s, rs.s, sv.s};
    for (lv_obj_t *o : old)
        if (o && o != lv_scr_act()) lv_obj_del(o);
    build_setup();
    build_board();
    build_panel(pl, K_PLAYER);
    build_panel(st, K_START);
    build_panel(en, K_END);
    build_confirm();
    build_result();
    build_saver();
}

static void open_menu() {
    if (view == View::Menu) return;
    bool playing = g.started() && !g.over() && view != View::Setup;
    menu_from = playing ? (g.pending() ? View::Start : View::Board) : view;
    go(View::Menu);
    menu_until = now + MENU_TIMEOUT_MS;
}

static void close_menu(View to) {
    if (menu_dirty) {
        menu_dirty = false;
        build_screens();
    }
    go(to);
}

static void act(Act a, lv_event_code_t code) {
    bool tap = code == LV_EVENT_SHORT_CLICKED;
    bool hold = code == LV_EVENT_LONG_PRESSED || code == LV_EVENT_LONG_PRESSED_REPEAT;
    if (a >= A_ROW) {
        Panel *P = panel_of(view);
        int r = (a - A_ROW) / 2, sign = (a - A_ROW) % 2 ? 1 : -1;
        if (!P || r > 2 || !P->row[r].on) return;
        Row &R = P->row[r];
        // CP: tap = 1, holding repeats 1. VP: tap = 1, hold = 5 (repeats)
        int n = R.f == F_CP ? ((tap || code == LV_EVENT_LONG_PRESSED_REPEAT) ? 1 : 0) : (tap ? 1 : (hold ? 5 : 0));
        if (!n) return;
        step(R.p, R.f, sign * n);
        refresh();
        save();
        return;
    }
    switch (a) {
        case A_PICK1: case A_PICK2: if (tap) { first_pick = a == A_PICK2; update_setup(); } return;
        case A_START: if (tap) { g.start(first_pick); can_resume = true; route(); } break;
        case A_RESUME: if (tap && can_resume) route(); return;
        case A_MENU:   // long press on any non-stepper spot
            if (code == LV_EVENT_LONG_PRESSED) open_menu();
            return;
        case A_MENUBACK: if (tap) close_menu(menu_from); return;
        case A_ENDGAME: if (tap) close_menu(View::Confirm); return;
        case A_COLOR1: case A_COLOR2: {
            if (!tap) return;
            int p = a == A_COLOR2;
            UiSettings ns = settings;
            do ns.color[p] = (uint8_t)((ns.color[p] + 1) % PALETTE_N); while (ns.color[p] == ns.color[1 - p]);
            apply_settings(ns);
            menu_dirty = true;
            menu_until = now + MENU_TIMEOUT_MS;
            update_menu();
            return;
        }
        case A_READY1: case A_READY2: {
            if (!tap) return;
            int p = a == A_READY2;
            g.set_ready(p, !g.ready(p));
            break;
        }
        case A_SCORE: if (tap) go(View::End); return;
        case A_UNDO: {
            if (!tap) return;
            char m[48];
            if (g.undo(m, sizeof m)) { set_banner(m, false); route(); }
            break;
        }
        case A_OPEN1: case A_OPEN2:
            if (code == LV_EVENT_LONG_PRESSED) { act(A_MENU, code); return; }
            if (tap) { edit_p = a == A_OPEN2; go(View::Player); }
            return;
        case A_SPEND1: case A_SPEND2: {
            if (code == LV_EVENT_LONG_PRESSED) { act(A_MENU, code); return; }
            if (!tap) return;
            int p = a == A_SPEND2;
            char m[48];
            if (g.cp(p) == 0) {
                snprintf(m, sizeof m, "P%d HAS NO CP", p + 1);
                set_banner(m, true);
                update_board();
                return;
            }
            g.add_cp(p, -1);
            snprintf(m, sizeof m, "P%d –1 CP · %d LEFT", p + 1, g.cp(p));
            set_banner(m, false);
            break;
        }
        case A_DONE: if (tap) go(View::Board); return;
        case A_CONFIRM: if (tap) { g.start_turn(); route(); } break;
        case A_ENDTURN: {
            if (!tap) return;
            int r = g.round();
            if (g.end_turn()) {
                if (g.round() != r) {   // the wipe routes once the card covers the screen
                    round_wipe(g.round());
                    save();
                    return;
                }
                route();
            } else {
                go(View::Confirm);
            }
            break;
        }
        case A_FINISH:
            if (!tap) return;
            g.finish();
            round_wipe(0);   // winner card, then the result
            save();
            return;
        case A_BACK: if (tap) route(); return;
        case A_NEWGAME: if (tap) { can_resume = false; go(View::Setup); } return;
        default:
            if (a >= A_BRIGHT && a < A_BRIGHT + 3 && tap) {
                UiSettings ns = settings;
                ns.brightness = (uint8_t)(a - A_BRIGHT);
                apply_settings(ns);
                menu_until = now + MENU_TIMEOUT_MS;
                update_menu();
            }
            return;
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
void ui_init(const uint8_t *saved, size_t saved_len, SaveFn fn, const UiSettings &st0, SettingsFn sfn) {
    save_fn = fn;
    apply_settings(st0);   // before settings_fn is set: nothing to store yet
    settings_fn = sfn;
    lv_indev_t *in = lv_indev_get_next(nullptr);
    if (in) {
        in->driver->long_press_time = 600;
        in->driver->long_press_repeat_time = 450;
    }
    build_screens();
    build_menu();
    build_card();
    if (g.load(saved, saved_len)) {
        g.dump(last_save);
        can_resume = !g.over();
        if (!g.over()) { route(); return; }
    }
    go(View::Setup);
}

void ui_tick(uint32_t t) {
    if (play_last && g.started() && !g.over()) g.add_playtime_ms(t - play_last);
    play_last = t ? t : 1;
    now = t;
    if (now - play_saved_at >= PLAYTIME_SAVE_MS) {   // playtime only reaches flash once a minute
        play_saved_at = now;
        save();
    }
    if (view == View::Menu && menu_until && (int32_t)(now - menu_until) >= 0) close_menu(menu_from);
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

// Time left = drain rate since the last full-ish reading (any state: play, saver, sleep).
// ponytail: linear on a coarse gauge; settles after the first ~2 % drop, restarts after charging.
void ui_set_battery(int percent, bool chg) {
    if (percent == battery && chg == charging) return;
    uint32_t t = plat.clock_ms ? plat.clock_ms() : now;
    if (chg || percent < 0) {
        est_pct = -1;
        est_min = -1;
    } else if (est_pct < 0 || percent > est_pct) {
        est_pct = percent;
        est_ms = t;
    } else if (est_pct - percent >= 2) {
        est_min = (int)((uint64_t)(t - est_ms) * percent / (est_pct - percent) / 60000);
    }
    battery = percent;
    charging = chg;
    if (view == View::Board || view == View::Setup || view == View::Menu) refresh();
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

Game &ui_game() { return g; }

void ui_debug_show(View v, int player) {
    edit_p = player;
    go(v);
}

void ui_debug_banner(const char *t, bool alert) {
    set_banner(t, alert);
    refresh();
}

void ui_set_platform(const UiPlatform &p) { plat = p; }

void ui_debug_wipe(int round) { round_wipe(round); }

void ui_debug_settings(const UiSettings &ns) {
    apply_settings(ns);
    build_screens();
    refresh();
}

