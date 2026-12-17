/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * A mission on screen (see game.h).
 */
#include <string.h>
#include <stdio.h>
#include "game.h"
#include "sys.h"
#include "gfx.h"
#include "data.h"
#include "sim.h"
#include "snd.h"
#include "sprites.h"
#include <mint/osbind.h>

TestHooks test_hooks;
int32_t game_frames;
uint32_t game_draw_hz, game_sim_hz, game_worst_draw_hz, game_worst_sim_hz;
int32_t game_ticks_run;
int game_fast;

static int camx, camy, mapw, maph;
static int mode;            /* what a left click on the battlefield does */
static int build_type = -1; /* the building being placed */
static int page;            /* side panel: 0 build, 1 orders */
static int build_page;
static uint8_t prev_buttons;
static int drag, drag_x, drag_y; /* a box being dragged, in screen pixels */
static int minimap_ox, minimap_oy;
static int paused;
static int test_mx = -1, test_my, test_mb;
static uint16_t test_k;

static int unit_shown(const Unit* u);

enum { M_NONE, M_MOVE, M_ATTACK, M_PATROL, M_GUARD, M_DGUN, M_RECLAIM, M_BUILD, M_CAPTURE, M_REPAIR };

/* The ST draws the battlefield at half TA's scale, the TT at TA's own
 * (BF_SHIFT). The simulation keeps TA's pixels; camx, camy, mapw, maph, the
 * rings and the screen are battlefield pixels, two of TA's each way on the
 * ST. BF() takes TA's to the battlefield's, WORLD() back. */
#define BF(v) ((v) >> BF_SHIFT)
#define WORLD(v) ((v) * (1 << BF_SHIFT))

#define EDGE_SPEED BF(512) /* pixels a second the screen's edges scroll the view */
/* A screen point over the view in TA's pixels, flat: the ground's height
 * not counted */
#define VIEW_TA_X(sx) WORLD((sx) - VIEW_X + camx)
#define VIEW_TA_Y(sy) WORLD((sy) - VIEW_Y + camy)

/* The side panel's minimap, at its top left: MINI pixels square */
#define MINI TT_ST(128, 64)

/* ------------------------------------------------------------ helpers */

int input_x(void) {
    return test_mx >= 0 ? test_mx : mouse_x;
}

int input_y(void) {
    return test_mx >= 0 ? test_my : mouse_y;
}

int input_buttons(void) {
    return test_mx >= 0 ? test_mb : mouse_buttons;
}

uint16_t input_key(void) {
    uint16_t k = test_k ? test_k : sys_key();
    test_k = 0;
    return k;
}

void test_mouse(int x, int y, int buttons) {
    test_mx = x;
    test_my = y;
    test_mb = buttons;
}

void test_key(uint16_t key) {
    test_k = key;
}

static void clamp_camera(void) {
    if (camx > mapw - VIEW_W)
        camx = mapw - VIEW_W;
    if (camy > maph - VIEW_H)
        camy = maph - VIEW_H;
    if (camx < 0)
        camx = 0;
    if (camy < 0)
        camy = 0;
    camx &= ~15; /* across by whole groups: the copy to the screen moves groups */
}

/* Centres the view on a point of TA's */
static void centre_on(int x, int z) {
    camx = BF(x) - VIEW_W / 2;
    camy = BF(z) - VIEW_H / 2;
    clamp_camera();
}

void game_list_features(void) {
    int i, n = 0;
    for (i = 0; i < nfeats && n < 8; i++) {
        const Feature* f = &feats[i];
        int sx = VIEW_X + BF(f->x) - camx, sy = VIEW_Y + BF(ground_screen_y(f->x, f->z)) - camy - BF(8);
        if (!f->alive || sx < VIEW_X + BF(16) || sx > VIEW_X + VIEW_W - BF(16) ||
            sy < VIEW_Y + BF(16) || sy > VIEW_Y + VIEW_H - BF(16))
            continue;
        test_log(
            "feature %d %s on screen at %d,%d metal %ld energy %ld",
            i,
            feat_type(f->type)->name,
            sx,
            sy,
            (long)f->metal,
            (long)f->energy
        );
        n++;
    }
}

void game_camera(int x, int z) {
    centre_on(x, z);
}

/* The player's Commander, or -1 once it is gone */
static int find_commander(void) {
    int i;
    for (i = 0; i < unit_hi; i++)
        if (units[i].alive && units[i].owner == PLAYER &&
            (unittypes[units[i].type].flags & UF_COMMANDER))
            return i;
    return -1;
}

static int following;        /* the pointer scrolls the view after the Commander (test scripts) */
static int follow_x, follow_y; /* where the pointer rests between pushes */

void game_follow(int on) {
    following = on;
    follow_x = input_x();
    follow_y = input_y();
}

/* A test script's follow: when the Commander strays from the middle of the
 * view, the pointer goes to the screen's edges, as a player's would, and it
 * comes back once the view has passed it a little. */
static void follow_pointer(void) {
    static uint32_t then;
    static int push_x, push_y;
    uint32_t dt = HZ200 - then;
    int c = find_commander(), x = input_x(), y = input_y(), tx, ty, dx, dy, d;
    then += dt;
    if (c < 0)
        return;
    dx = BF(units[c].x >> FIX) - (camx + VIEW_W / 2);
    dy = BF(unit_screen_y(&units[c])) - (camy + VIEW_H / 2);
    push_x = dx > BF(96) ? 1 : dx < -BF(96) ? -1 : push_x * dx < -BF(32) ? 0 : push_x;
    push_y = dy > BF(96) ? 1 : dy < -BF(96) ? -1 : push_y * dy < -BF(32) ? 0 : push_y;
    tx = push_x > 0 ? SCREEN_W - 1 : push_x < 0 ? 0 : follow_x;
    ty = push_y > 0 ? SCREEN_H - 1 : push_y < 0 ? 0 : follow_y;
    /* 600 pixels a second, 300 on the ST */
    d = BF(3 * (int)(dt > 20 ? 20 : dt));
    x += tx > x + d ? d : tx < x - d ? -d : tx - x;
    y += ty > y + d ? d : ty < y - d ? -d : ty - y;
    test_mouse(x, y, input_buttons());
}

/* The point of TA's under a screen point, z found through the ground's height */
static void screen_to_world(int sx, int sy, int* wx, int* wz) {
    int x = VIEW_TA_X(sx), y = VIEW_TA_Y(sy), z = y, i;
    for (i = 0; i < 2; i++)
        z = y + ground_height(x, z) / 2;
    *wx = x;
    *wz = z;
}

static int in_view(int x, int y) {
    return x >= VIEW_X && x < VIEW_X + VIEW_W && y >= VIEW_Y && y < VIEW_Y + VIEW_H;
}

/* How far along an unbuilt unit is, out of scale (at most 256): in 32 bits
 * while the product fits, as it does for every type of the demo's */
static int built_of(const Unit* u, int scale) {
    uint32_t need = unittypes[u->type].buildtime * TICKS;
    if (u->progress < (1UL << 24))
        return (int)(u->progress * (uint32_t)scale / need);
    return (int)((int64_t)u->progress * scale / need);
}

/* The point of TA's a point on the minimap stands for */
static void minimap_to_world(int x, int y, int* wx, int* wz) {
    *wx = WORLD((x - minimap_ox) * mapw / mission.mw);
    *wz = WORLD((y - minimap_oy) * maph / mission.mh);
}

/* What the selection holds: how many units of each sort, and the first of them */
enum { SEL_ALL, SEL_MOBILE, SEL_ARMED, SEL_BUILDER, SEL_MOBILE_BUILDER, SEL_FACTORY, SEL_SORTS };

static struct {
    int32_t version; /* the selection's, and the sim's roster, when it was counted */
    uint32_t roster;
    int n[SEL_SORTS], first[SEL_SORTS];
} sel;

static int32_t sel_version; /* goes up when the player changes the selection */

static void sel_add(int sort, int i) {
    if (!sel.n[sort]++)
        sel.first[sort] = i;
}

/* How many selected units are of a sort, counted again when the selection
 * changes or a unit comes or goes; first gets the lowest numbered (-1 when
 * none) */
static int selected(int sort, int* first) {
    int i;
    if (sel.version != sel_version || sel.roster != sim_roster) {
        sel.version = sel_version;
        sel.roster = sim_roster;
        for (i = 0; i < SEL_SORTS; i++) {
            sel.n[i] = 0;
            sel.first[i] = -1;
        }
        for (i = 0; i < unit_hi; i++) {
            const Unit* u = &units[i];
            const UnitType* t;
            if (!u->alive || !(u->flags & UF_SELECTED))
                continue;
            t = &unittypes[u->type];
            sel_add(SEL_ALL, i);
            if (t->kind == UK_MOBILE)
                sel_add(SEL_MOBILE, i);
            if (t->flags & (UF_ARMED | UF_KAMIKAZE))
                sel_add(SEL_ARMED, i);
            if (t->flags & UF_BUILDER) {
                sel_add(SEL_BUILDER, i);
                if (t->kind == UK_MOBILE)
                    sel_add(SEL_MOBILE_BUILDER, i);
                if (t->kind == UK_FACTORY)
                    sel_add(SEL_FACTORY, i);
            }
        }
    }
    if (first)
        *first = sel.first[sort];
    return sel.n[sort];
}

/* The first selected unit of a sort answers an order */
static void acknowledge(int sort) {
    int f;
    if (selected(sort, &f))
        snd_play(unittypes[units[f].type].snd_ok, 1);
}

/* A unit a box or Ctrl+A selects */
static int selectable(const Unit* u) {
    return u->alive && u->owner == PLAYER && unittypes[u->type].kind == UK_MOBILE &&
           !(u->flags & UF_UNBUILT);
}

static void deselect_all(void) {
    int i;
    sel_version++;
    for (i = 0; i < unit_hi; i++)
        units[i].flags &= (uint8_t)~UF_SELECTED;
}

static void selection_changed(void) {
    sel_version++;
    build_page = 0;
    page = selected(SEL_BUILDER, 0) ? 0 : 1;
    if (mode == M_BUILD)
        mode = M_NONE;
}

/* The unit whose build menu the side panel shows: a builder, preferring a factory */
static int menu_unit(void) {
    int f;
    if (selected(SEL_FACTORY, &f))
        return f;
    selected(SEL_BUILDER, &f);
    return f;
}

/* ------------------------------------------------------------ orders from clicks */

static void order_selected_move(int wx, int wz, int kind, int queue) {
    int i, n = selected(SEL_MOBILE, 0), cols = 1, k = 0;
    while (cols * cols < n)
        cols++;
    for (i = 0; i < unit_hi; i++) {
        Unit* u = &units[i];
        if (!u->alive || !(u->flags & UF_SELECTED))
            continue;
        if (unittypes[u->type].kind != UK_MOBILE)
            continue;
        if (kind == O_PATROL) {
            u->homex = (int16_t)(u->x >> FIX);
            u->homez = (int16_t)(u->z >> FIX);
        }
        /* a block of places around the point, 28 pixels apart */
        order_at(
            u,
            kind,
            wx + ((k % cols) - (cols - 1) / 2) * 28,
            wz + ((k / cols) - (cols - 1) / 2) * 28,
            queue
        );
        k++;
    }
    acknowledge(SEL_MOBILE);
}

static void order_selected_unit(int kind, int target, int queue) {
    int i, any = 0;
    for (i = 0; i < unit_hi; i++) {
        Unit* u = &units[i];
        const UnitType* t;
        if (!u->alive || !(u->flags & UF_SELECTED) || i == target)
            continue;
        t = &unittypes[u->type];
        if (kind == O_ATTACK && !(t->flags & (UF_ARMED | UF_KAMIKAZE)))
            continue;
        if (kind == O_CAPTURE && !(t->flags & UF_CAPTURE))
            continue;
        if (kind == O_REPAIR && !(t->flags & UF_REPAIR))
            continue;
        if (kind == O_RECLAIM && !((t->flags & UF_BUILDER) && t->kind == UK_MOBILE))
            continue;
        if (kind == O_GUARD && t->kind != UK_MOBILE)
            continue;
        order_on(u, kind, target, queue);
        if (kind == O_ATTACK)
            u->target = (int16_t)target;
        any = 1;
    }
    if (any)
        acknowledge(SEL_ALL);
}

static void order_build(int wx, int wz, int queue) {
    int i, x = snap_build_x(build_type, wx), z = snap_build_z(build_type, wz), any = 0;
    if (!can_build_at(build_type, x, z)) {
        snd_play(SND_CANTDO, 1);
        return;
    }
    for (i = 0; i < unit_hi; i++) {
        Unit* u = &units[i];
        const UnitType* t;
        Order o;
        int k, ok = 0;
        if (!u->alive || !(u->flags & UF_SELECTED))
            continue;
        t = &unittypes[u->type];
        if (!(t->flags & UF_BUILDER) || t->kind != UK_MOBILE)
            continue;
        for (k = 0; k < t->nbuild; k++)
            if (t->build[k] == build_type)
                ok = 1;
        if (!ok)
            continue;
        memset(&o, 0, sizeof o);
        o.kind = O_BUILD;
        o.a = (uint16_t)build_type;
        o.x = (int16_t)x;
        o.z = (int16_t)z;
        o.target = -1;
        order_add(u, &o, queue);
        any = 1;
    }
    if (any)
        snd_play(SND_ADDBUILD, 1);
}

static void click_battlefield(int sx, int sy, int queue) {
    int wx, wz, own, enemy, at[2], d[2], wxs = VIEW_TA_X(sx), wsy = VIEW_TA_Y(sy);
    units_at(wxs, wsy, 3, unit_shown, at, d);
    own = at[PLAYER];
    enemy = at[ENEMY];
    screen_to_world(sx, sy, &wx, &wz);
    switch (mode) {
    case M_BUILD:
        order_build(wx, wz, queue);
        if (!queue)
            mode = M_NONE;
        return;
    case M_MOVE:
        order_selected_move(wx, wz, O_MOVE, queue);
        mode = M_NONE;
        return;
    case M_PATROL:
        order_selected_move(wx, wz, O_PATROL, queue);
        mode = M_NONE;
        return;
    case M_ATTACK:
        if (enemy >= 0)
            order_selected_unit(O_ATTACK, enemy, queue);
        else
            order_selected_move(wx, wz, O_FIGHT, queue);
        mode = M_NONE;
        return;
    case M_GUARD:
        if (own >= 0)
            order_selected_unit(O_GUARD, own, queue);
        mode = M_NONE;
        return;
    case M_RECLAIM: {
        int f = feature_at(wxs, wsy);
        if (f >= 0)
            order_selected_unit(O_RECLAIM, f, queue);
        mode = M_NONE;
        return;
    }
    case M_CAPTURE:
        if (enemy >= 0)
            order_selected_unit(O_CAPTURE, enemy, queue);
        mode = M_NONE;
        return;
    case M_REPAIR:
        if (own >= 0)
            order_selected_unit(O_REPAIR, own, queue);
        mode = M_NONE;
        return;
    case M_DGUN: {
        int i;
        for (i = 0; i < unit_hi; i++) {
            Unit* u = &units[i];
            if (u->alive && (u->flags & UF_SELECTED) && manual_weapon(&unittypes[u->type]) >= 0)
                order_at(u, O_DGUN, wx, wz, queue);
        }
        mode = M_NONE;
        return;
    }
    }
    if (own >= 0) {
        if (!queue)
            deselect_all();
        units[own].flags ^= UF_SELECTED;
        selection_changed();
        snd_play(unittypes[units[own].type].snd_select, 1);
        return;
    }
    if (!selected(SEL_ALL, 0))
        return;
    if (enemy >= 0 && selected(SEL_ARMED, 0)) {
        order_selected_unit(O_ATTACK, enemy, queue);
        return;
    }
    {
        int f = feature_at(wxs, wsy);
        if (f >= 0 && selected(SEL_MOBILE_BUILDER, 0)) {
            order_selected_unit(O_RECLAIM, f, queue);
            return;
        }
    }
    order_selected_move(wx, wz, O_MOVE, queue);
}

static void box_select(int x0, int y0, int x1, int y1, int add) {
    int i, n = 0, t;
    if (x0 > x1) {
        t = x0;
        x0 = x1;
        x1 = t;
    }
    if (y0 > y1) {
        t = y0;
        y0 = y1;
        y1 = t;
    }
    x0 = VIEW_TA_X(x0);
    x1 = VIEW_TA_X(x1);
    y0 = VIEW_TA_Y(y0);
    y1 = VIEW_TA_Y(y1);
    if (!add)
        deselect_all();
    for (i = 0; i < unit_hi; i++) {
        Unit* u = &units[i];
        int ux, uy;
        if (!selectable(u))
            continue;
        ux = u->x >> FIX;
        uy = unit_draw_y(u);
        if (ux >= x0 && ux <= x1 && uy >= y0 && uy <= y1) {
            u->flags |= UF_SELECTED;
            n++;
        }
    }
    selection_changed();
    if (n) {
        int f;
        selected(SEL_ALL, &f);
        snd_play(unittypes[units[f].type].snd_select, 1);
    }
}

/* ------------------------------------------------------------ the side panel */

#define TAB_Y TT_ST(132, 66) /* the BUILD and ORDERS tabs */
#define PIC_Y TT_ST(154, 77)  /* the build pictures, two across and three down */

/* The slot of the build picture at a point of the side panel, or -1 */
static int pic_slot(int x, int y) {
    if (x >= VIEW_X || y < PIC_Y || y >= PIC_Y + 3 * PIC)
        return -1;
    return (y - PIC_Y) / PIC * 2 + (x >= PIC);
}
#define BTN_Y PIC_Y
/* the order buttons' columns, and the rows' step */
#define BTN_X0 TT_ST(6, 3)
#define BTN_X1 TT_ST(68, 34)
#define BTN_DY TT_ST(34, 17)

/* What a builder's menu offers: its options the mission lets the player build */
static int menu_options(int unit, uint16_t* out) {
    const UnitType* t = &unittypes[units[unit].type];
    int k, n = 0;
    for (k = 0; k < t->nbuild; k++)
        if (build_allowed(t->build[k]))
            out[n++] = t->build[k];
    return n;
}

static int build_option(int unit, int slot) {
    uint16_t opts[MAX_BUILD];
    int n = menu_options(unit, opts), k = build_page * 6 + slot;
    return k < n ? opts[k] : -1;
}

/* The ORDERS page's buttons and their keys; mode -1 is Stop */
static const struct {
    int btn, mode, x, y;
    char key;
} order_buttons[] = {
    {BTN_MOVE, M_MOVE, BTN_X0, BTN_Y, 'M'},
    {BTN_ATTACK, M_ATTACK, BTN_X1, BTN_Y, 'A'},
    {BTN_STOP, -1, BTN_X0, BTN_Y + BTN_DY, 'S'},
    {BTN_PATROL, M_PATROL, BTN_X1, BTN_Y + BTN_DY, 'P'},
    {BTN_GUARD, M_GUARD, BTN_X0, BTN_Y + 2 * BTN_DY, 'G'},
    {BTN_DGUN, M_DGUN, BTN_X1, BTN_Y + 2 * BTN_DY, 'D'},
    {BTN_RECLAIM, M_RECLAIM, BTN_X0, BTN_Y + 3 * BTN_DY, 'R'},
    {BTN_CAPTURE, M_CAPTURE, BTN_X1, BTN_Y + 3 * BTN_DY, 'T'},
    {BTN_REPAIR, M_REPAIR, BTN_X0, BTN_Y + 4 * BTN_DY, 'E'},
};

#define NORDER_BUTTONS ((int)(sizeof order_buttons / sizeof order_buttons[0]))

static void stop_selected(void) {
    int i;
    for (i = 0; i < unit_hi; i++)
        if (units[i].alive && (units[i].flags & UF_SELECTED))
            order_stop(&units[i]);
}

/* What an order button or its key does */
static void order_button(int b) {
    if (order_buttons[b].mode < 0)
        stop_selected();
    else if (selected(SEL_ALL, 0))
        mode = order_buttons[b].mode;
}

static void panel_click(int x, int y, int right) {
    int mu = menu_unit();
    /* the two tabs */
    if (y >= TAB_Y - TT_ST(2, 1) && y < TAB_Y + TT_ST(18, 10)) {
        page = x < VIEW_X / 2 ? 0 : 1;
        snd_play(SND_BUTTON, 1);
        return;
    }
    if (page == 0 && mu >= 0) {
        int slot = pic_slot(x, y);
        if (slot >= 0) {
            {
                int bt = build_option(mu, slot);
                Unit* u = &units[mu];
                if (bt < 0)
                    return;
                if (unittypes[u->type].kind == UK_FACTORY) {
                    int n = (sys_shift() & 1) ? 5 : 1;
                    if (factory_queue(u, bt, right ? -n : n))
                        snd_play(SND_ADDBUILD, 1);
                } else {
                    build_type = bt;
                    mode = M_BUILD;
                    snd_play(SND_BUTTON, 1);
                }
            }
            return;
        }
        if (y >= PIC_Y + TT_ST(196, 98) && y < PIC_Y + TT_ST(216, 108)) {
            uint16_t opts[MAX_BUILD];
            int pages = (menu_options(mu, opts) + 5) / 6;
            build_page = (build_page + (x < VIEW_X / 2 ? pages - 1 : 1)) % (pages ? pages : 1);
            snd_play(SND_BUTTON, 1);
        }
        return;
    }
    {
        int i;
        for (i = 0; i < NORDER_BUTTONS; i++) {
            int bx = order_buttons[i].x, by = order_buttons[i].y;
            if (x >= bx && x < bx + TT_ST(54, 27) && y >= by && y < by + TT_ST(30, 15)) {
                snd_play(SND_BUTTON, 1);
                if (order_buttons[i].mode < 0)
                    stop_selected();
                else
                    mode = order_buttons[i].mode;
                return;
            }
        }
    }
}

static void draw_button(uint8_t* scr, int b, int x, int y, int lit) {
    int f = lit && panel.button_frames[b] > 1 ? 1 : 0;
    if (!panel.button_frames[b])
        return;
    gfx_sprite(scr, panel_sprite(panel.button[b][f]), x, y);
}

static void draw_side_panel(uint8_t* scr) {
    int mu = menu_unit();
    uint16_t opts[MAX_BUILD];
    char s[32];
    gfx_clip(0, MINI, VIEW_X - 1, VIEW_Y + VIEW_H - 1);
    draw_button(scr, BTN_BUILD, TT_ST(4, 2), TAB_Y, page == 0);
    draw_button(scr, BTN_ORDERS, TT_ST(66, 33), TAB_Y, page == 1);
    if (page == 0 && mu >= 0) {
        const Unit* u = &units[mu];
        int slot, nopts = menu_options(mu, opts);
        for (slot = 0; slot < 6; slot++) {
            int k = build_page * 6 + slot, bt, px = (slot & 1) * PIC, py = PIC_Y + (slot >> 1) * PIC, n;
            if (k >= nopts)
                continue;
            bt = opts[k];
            {
                const uint16_t* pic = unit_pic(bt);
                if (pic)
                    gfx_image(scr, pic, px, py, PIC / 16, PIC);
                else
                    gfx_text(scr, px + TT_ST(4, 2), py + TT_ST(24, 12), unittypes[bt].name, C_WHITE);
            }
            n = factory_queued(u, bt);
            if (n) {
                sprintf(s, "%d", n);
                gfx_fill(scr, px + TT_ST(2, 1), py + TT_ST(2, 1), px + TT_ST(4, 2) + gfx_text_width(s), py + TT_ST(13, 8),
                         C_BLACK);
                gfx_text(scr, px + TT_ST(3, 2), py + TT_ST(2, 1), s, C_YELLOW);
            }
            if (mode == M_BUILD && bt == build_type)
                gfx_rect(scr, px, py, px + PIC - 1, py + PIC - 1, C_GREEN);
            /* a frame being built shows how far along it is */
            if (u->nano >= 0 && units[u->nano].alive && units[u->nano].type == bt &&
                (units[u->nano].flags & UF_UNBUILT)) {
                int w = built_of(&units[u->nano], TT_ST(60, 29));
                gfx_fill(scr, px + TT_ST(2, 1), py + TT_ST(58, 29), px + TT_ST(2, 1) + w, py + TT_ST(61, 30), C_GREEN);
            }
        }
        if (nopts > 6) {
            draw_button(scr, BTN_PREV, TT_ST(8, 4), PIC_Y + TT_ST(198, 99), 0);
            draw_button(scr, BTN_NEXT, TT_ST(74, 37), PIC_Y + TT_ST(198, 99), 0);
        }
    } else {
        int i;
        for (i = 0; i < NORDER_BUTTONS; i++)
            draw_button(
                scr,
                order_buttons[i].btn,
                order_buttons[i].x,
                order_buttons[i].y,
                order_buttons[i].mode == mode
            );
        if (!selected(SEL_ALL, 0))
#if TARGET_TT
            gfx_text(scr, 8, BTN_Y + 176, "No units selected", C_LGREY);
#else
            gfx_text_box(scr, 4, BTN_Y + 88, VIEW_X - 8, "No units selected", C_LGREY);
#endif
    }
}

/* ------------------------------------------------------------ what each screen holds */

/* The battlefield is drawn from two buffers, in TT-RAM on a TT: a background, the
 * terrain with the trees and wrecks over it and the fog over what is
 * unexplored, and a composite, the background
 * with this frame's moving things. Both are rings the size of the view: the
 * battlefield's 16-pixel group g and row y (as on screen) are kept at group
 * g mod RING_G and row y mod RING_H, so when the view moves only the strips
 * that come into it are drawn, and nothing already there moves. The view
 * moves across by whole groups (clamp_camera()).
 *
 * A screen that already shows this view has only the 16x16 cells that changed
 * copied to it; one that shows another has the whole view copied. */
#define RING_G (VIEW_W / 16) /* groups across */
#define RING_H ((VIEW_H + 15) & ~15) /* rows: whole cells, as many as the view or a few more */
#define RING_STRIDE (RING_G * 8)
#define CELL_ROWS (RING_H / 16)
#define VIEW_COLS (VIEW_W / 16)
#define VIEW_ROWS ((VIEW_H + 15) / 16)
#define RING_ALL (0xFFFFFFFFUL >> (32 - RING_G)) /* a cell row's bits, all set */

/* sys_flip() hands the screens out in turn, so each is drawn again every
 * NSCREENS frames: the composite's marks are kept for that many */
#define NMARKS NSCREENS

/* The bars' parts: metal and energy above the battlefield, and the line below it */
enum { BAR_METAL, BAR_ENERGY, BAR_INFO, NBARS };

typedef struct {
    uint8_t* scr;
    int32_t last_frame;                                  /* the frame it was last drawn in */
    int32_t side_serial, bar_serial[NBARS], mini_serial; /* the versions of ui's parts it shows */
    int cam_x, cam_y;                                    /* the view it shows; -1 for none */
    int panel_ok;
    int cur_x0, cur_y0, cur_x1, cur_y1;
    uint8_t extra[VIEW_ROWS][VIEW_COLS] __attribute__((aligned(4))); /* cells its own pointer covered */
} Screen;

/* A part of the rings that holds a rectangle of the battlefield without
 * wrapping: battlefield x, y is at x + dx, y + dy in it */
typedef struct {
    int x0, y0, x1, y1; /* the battlefield rectangle */
    int dx, dy;
} Piece;

/* ------------------------------------------------------------ the explored map */

/* The missions start unmapped: ground no unit of the player's has seen is
 * black, on the battlefield and the minimap. explored[] holds a byte a
 * 32x32 sight cell of TA's map as drawn (x, and y on screen): 32 of the
 * battlefield's pixels on the TT, 16 on the ST. After each tick a unit
 * that came into a new cell explores the disc of its sight. The black's
 * edges are the demo's fog tiles (common.fog), a sight cell square on the
 * battlefield: tile tx, ty lies half a tile right of and below sight cell
 * tx, ty, across the corners of four sight cells, so a
 * cell uncovered changes the four tiles over it, and the background draws
 * those again. */
#define EX_SHIFT 5                       /* a sight cell is 32 of TA's pixels */
#define EX_BF (EX_SHIFT - BF_SHIFT)      /* and 32 or 16 of the battlefield's */
#define FOG_TILE (1 << EX_BF)            /* a fog tile's side on the battlefield */
#define EX_NONE 0xFFFF
/* sized to the map when a mission starts (ex_alloc()): explored is ex_h
 * rows of ex_stride bytes, fog_dirty fog_stride */
static int ex_stride;  /* explored's stride: the sight cells across, a multiple of 4 */
static int fog_stride; /* fog_dirty's: tiles -1 to ex_stride - 1, and room */
static uint8_t* explored;
static int ex_w, ex_h;
static uint16_t ex_x[MAX_UNITS], ex_y[MAX_UNITS]; /* the cell a unit last explored from (y on screen) */
static int16_t ex_units[MAX_UNITS]; /* the units that explore: the player's, once built */
static int ex_n;
static uint32_t ex_roster; /* the sim's roster when ex_units[] was made */
static uint16_t ex_z[MAX_UNITS];                  /* and its z cell, to tell when it has moved */
static uint8_t* fog_dirty;  /* tiles to draw again, tile tx, ty at ty + 1, tx + 1 */
static int fog_t0, fog_t1;  /* the rows of fog_dirty in use */
static int fog_all;         /* the whole view to draw again */
static uint8_t* mini_dirty; /* cell rows the minimap has still to show */
static int mini_any;
static void* ex_block;

static void ex_free(void) {
    sys_free(ex_block);
    ex_block = 0;
}

static int ex_alloc(void) {
    uint8_t* p;
    ex_free();
    ex_w = (mission.w + 1) / 2;
    ex_h = (mission.h + 1) / 2;
    ex_stride = (ex_w + 3) & ~3;
    fog_stride = ex_stride + 4;
    ex_block = sys_alloc_any((int32_t)ex_stride * ex_h + (int32_t)(ex_h + 2) * fog_stride + ex_h + 16);
    if (!ex_block)
        return 0;
    p = (uint8_t*)(((uint32_t)ex_block + 3) & ~3UL);
    explored = p;
    p += ex_stride * ex_h;
    fog_dirty = p;
    p += (ex_h + 2) * fog_stride;
    mini_dirty = p;
    memset(explored, 0, (size_t)ex_stride * ex_h);
    memset(fog_dirty, 0, (size_t)(ex_h + 2) * fog_stride);
    memset(mini_dirty, 0, (size_t)ex_h);
    return 1;
}

static int explored_at(int x, int y) {
    int cx = x >> EX_SHIFT, cy = y >> EX_SHIFT;
    return cx < 0 || cy < 0 || cx >= ex_w || cy >= ex_h || explored[mul16(cy, ex_stride) + cx];
}

/* Whether an enemy is shown, given where it stands on screen (unit_screen_y()) */
static int enemy_shown(const Unit* u, int gy) {
    return (u->flags & (UF_SEEN | UF_WAS_SEEN)) && explored_at(u->x >> FIX, gy);
}

/* Whether a unit is shown: the player's always; an enemy where the sim's
 * sight saw it (a building, where it was last seen), on explored ground */
static int unit_shown(const Unit* u) {
    return u->owner == PLAYER || enemy_shown(u, unit_screen_y(u));
}

/* Explores cells c0..c1 of row r, and notes the fog tiles and minimap rows
 * over those it uncovers */
static void explore_row(int r, int c0, int c1) {
    uint8_t* e = explored + mul16(r, ex_stride);
    int c = c0;
    for (;;) {
        int start;
        /* past what is explored: four cells at a time where they line up */
        while (c <= c1) {
            if (!(c & 3) && c + 3 <= c1 && *(const uint32_t*)(e + c) == 0x01010101UL) {
                c += 4;
                continue;
            }
            if (!e[c])
                break;
            c++;
        }
        if (c > c1)
            break;
        start = c;
        while (c <= c1 && !e[c])
            e[c++] = 1;
        /* tiles start - 1..c - 1 in tile rows r - 1 and r */
        memset(fog_dirty + mul16(r, fog_stride) + start, 1, (size_t)(c - start + 1));
        memset(fog_dirty + mul16(r + 1, fog_stride) + start, 1, (size_t)(c - start + 1));
        if (r < fog_t0)
            fog_t0 = r;
        if (r + 1 > fog_t1)
            fog_t1 = r + 1;
        mini_dirty[r] = 1;
        mini_any = 1;
    }
}

/* Each of the player's units that came into a new cell explores the disc of
 * its sight. Everything in the disc it explored last time is explored
 * already, so a row is looked at only beyond that disc. */
static void explore(void) {
    int i, k;
    if (ex_roster != sim_roster) {
        ex_roster = sim_roster;
        ex_n = 0;
        for (i = 0; i < unit_hi; i++) {
            const Unit* u = &units[i];
            if (u->alive && u->owner == PLAYER && !(u->flags & UF_UNBUILT))
                ex_units[ex_n++] = (int16_t)i;
            else
                ex_x[i] = EX_NONE;
        }
    }
    for (k = 0; k < ex_n; k++) {
        const Unit* u = &units[i = ex_units[k]];
        const uint8_t* wt;
        int cx, cz, cy, ox = ex_x[i], oy, r, d;
        cx = (u->x >> FIX) >> EX_SHIFT;
        cz = (u->z >> FIX) >> EX_SHIFT;
        if (cx == ox && cz == ex_z[i])
            continue;
        cy = unit_screen_y(u) >> EX_SHIFT;
        if (cx < 0 || cy < 0 || cx >= ex_w || cy >= ex_h || cz < 0)
            continue;
        oy = ex_y[i];
        ex_x[i] = (uint16_t)cx;
        ex_z[i] = (uint16_t)cz;
        ex_y[i] = (uint16_t)cy;
        r = unittypes[u->type].sight >> EX_SHIFT;
        if (r > 31)
            r = 31;
        wt = disc_widths(r);
        for (d = -r; d <= r; d++) {
            int y = cy + d, w = wt[d < 0 ? -d : d], x0, x1, od = y - oy;
            if (y < 0 || y >= ex_h)
                continue;
            x0 = cx - w < 0 ? 0 : cx - w;
            x1 = cx + w >= ex_w ? ex_w - 1 : cx + w;
            if (ox != EX_NONE && od >= -r && od <= r) {
                /* the old disc's part of the row is explored */
                int ow = wt[od < 0 ? -od : od], o0 = ox - ow, o1 = ox + ow;
                if (o0 <= x1 && o1 >= x0) {
                    if (x0 < o0)
                        explore_row(y, x0, o0 - 1);
                    if (x1 > o1)
                        explore_row(y, o1 + 1, x1);
                    continue;
                }
            }
            explore_row(y, x0, x1);
        }
    }
}

void game_log_explored(void) {
    char line[260];
    int y, x;
    for (y = 0; y < ex_h; y++) {
        for (x = 0; x < ex_w && x < 255; x++)
            line[x] = explored[y * ex_stride + x] ? '#' : '.';
        line[x] = 0;
        test_log("ex %3d %s", y, line);
    }
}

void game_explore_all(void) {
    memset(explored, 1, (size_t)ex_stride * ex_h);
    memset(mini_dirty, 1, (size_t)ex_h);
    mini_any = 1;
    fog_all = 1;
}

static Screen screens[NSCREENS];
static Screen* S;
static uint8_t* bg;   /* terrain, features and fog of the view */
static uint8_t* comp; /* bg with this frame's moving things */
static int ring_g0 = -100000, ring_y0; /* the rings hold groups ring_g0.. and rows ring_y0.. */
static Piece pieces[4];
static int npieces;
static int32_t bg_version = -1;
static uint32_t marks[NMARKS][CELL_ROWS]; /* ring cells changed, a frame each: a bit a column */
static int mark_cur;
static int16_t feat_order[MAX_FEATS];  /* the features drawn on their own, back to front */
static int16_t feat_order_z[MAX_FEATS]; /* and each one's z when it went in */
static uint8_t in_order[MAX_FEATS];

/* A feature type's sprite: the mission's, or a unit type's wreck; null for none */
static const int16_t* feat_sprite(int type) {
    const FeatureType* ft = feat_type(type);
    if (ft->sprite == FEAT_WRECK)
        return unit_wreck(type - mission.nftypes);
    if (ft->sprite == FEAT_NONE)
        return 0;
    return (const int16_t*)(mission.bank + ft->sprite);
}
static int nfeat_order;

static int piece_cols, seam_x, seam_y; /* how the pieces lie: where the second column and row start */
static int ring_r0, ring_rr0;          /* the cell row ring_y0 is in, and its ring row */

static int ring_mod(int v, int n) {
    v %= n;
    return v < 0 ? v + n : v;
}

/* Splits what the rings hold, from ring_g0 and ring_y0, into the pieces that
 * do not wrap: two across and two down at most */
static void set_pieces(void) {
    int c0 = ring_mod(ring_g0, RING_G), r0 = ring_mod(ring_y0, RING_H), i, j;
    int ncols = c0 ? 2 : 1, nrows = r0 ? 2 : 1;
    npieces = 0;
    piece_cols = ncols;
    seam_x = c0 ? (ring_g0 + RING_G - c0) * 16 : 0x7FFF;
    seam_y = r0 ? ring_y0 + RING_H - r0 : 0x7FFF;
    ring_r0 = ring_y0 >> 4;
    ring_rr0 = ring_mod(ring_r0, CELL_ROWS);
    for (j = 0; j < nrows; j++)
        for (i = 0; i < ncols; i++) {
            Piece* p = &pieces[npieces++];
            int g = ring_g0 + (i ? RING_G - c0 : 0), y = ring_y0 + (j ? RING_H - r0 : 0);
            p->x0 = g * 16;
            p->x1 = (i || !c0 ? ring_g0 + RING_G : ring_g0 + RING_G - c0) * 16 - 1;
            p->y0 = y;
            p->y1 = (j || !r0 ? ring_y0 + RING_H : ring_y0 + RING_H - r0) - 1;
            p->dx = (i ? 0 : c0 * 16) - p->x0;
            p->dy = (j ? 0 : r0) - p->y0;
        }
}

/* Ring cells a bit each, a word a cell row: bit c is ring column c */
_Static_assert(RING_G <= 32, "a cell row's bits are a word");
static uint32_t dirty[CELL_ROWS]; /* the cells to draw again this frame */
static uint32_t trans[CELL_ROWS]; /* those this frame's shots, effects and boxes went over */

/* The ring cells under a battlefield rectangle: its first ring row, its
 * number of rows and its columns' bits; 0 when it lies outside the rings */
static int ring_cells(int x0, int y0, int x1, int y1, int* rr, uint32_t* cols) {
    int c0, n;
    uint32_t m;
    if (x0 < ring_g0 * 16)
        x0 = ring_g0 * 16;
    if (y0 < ring_y0)
        y0 = ring_y0;
    if (x1 > (ring_g0 + RING_G) * 16 - 1)
        x1 = (ring_g0 + RING_G) * 16 - 1;
    if (y1 > ring_y0 + RING_H - 1)
        y1 = ring_y0 + RING_H - 1;
    if (x0 > x1 || y0 > y1)
        return 0;
    c0 = (x0 >> 4) & (RING_G - 1);
    n = (x1 >> 4) - (x0 >> 4) + 1;
    m = n >= RING_G ? RING_ALL : (1UL << n) - 1;
    *cols = c0 ? (m << c0 | m >> (RING_G - c0)) & RING_ALL : m;
    *rr = ring_rr0 + (y0 >> 4) - ring_r0; /* 0 to CELL_ROWS rows on: wrapped by a subtraction */
    if (*rr >= CELL_ROWS)
        *rr -= CELL_ROWS;
    return (y1 >> 4) - (y0 >> 4) + 1;
}

/* Marks a battlefield rectangle's ring cells in a grid */
static void mark_in(uint32_t* grid, int x0, int y0, int x1, int y1) {
    uint32_t cols;
    int rr, n = ring_cells(x0, y0, x1, y1, &rr, &cols);
    for (; n > 0; n--) {
        grid[rr] |= cols;
        if (++rr == CELL_ROWS)
            rr = 0;
    }
}

/* Marks a rectangle's cells in a grid if it meets one marked already, and
 * says whether it did */
static int spread(uint32_t* grid, int x0, int y0, int x1, int y1) {
    uint32_t cols;
    int rr, r, k, n = ring_cells(x0, y0, x1, y1, &rr, &cols);
    for (r = 0, k = rr; r < n && !(grid[k] & cols); r++)
        if (++k == CELL_ROWS)
            k = 0;
    if (r == n)
        return 0;
    for (; n > 0; n--) {
        grid[rr] |= cols;
        if (++rr == CELL_ROWS)
            rr = 0;
    }
    return 1;
}

/* Marks the cells a shot, an effect or a box goes over this frame */
static void mark(int x0, int y0, int x1, int y1) {
    mark_in(trans, x0, y0, x1, y1);
}

/* The battlefield rectangle a sprite drawn at x, y can cover */
static void sprite_box(const int16_t* spr, int x, int y, int* x0, int* y0, int* x1, int* y1) {
    *x0 = x - spr[2];
    *y0 = y - spr[3];
    *x1 = *x0 + spr[0] * 16 + 15;
    *y1 = *y0 + spr[1] - 1;
}


/* Drawing on the composite at battlefield coordinates. Most things lie in
 * one piece, which draws them; what crosses a seam is drawn by each piece it
 * meets, clipped to that piece. FOR_PIECES(p, rectangle) runs its body for
 * each, with the clip set: the body draws at x + p->dx, y + p->dy. */
static const Piece* clipped; /* the piece the clip is set to, or null */
static int piece_whole;      /* whether the rectangle lies in the one piece */

static void clip_to(const Piece* p) {
    if (p != clipped) {
        gfx_clip(p->x0 + p->dx, p->y0 + p->dy, p->x1 + p->dx, p->y1 + p->dy);
        clipped = p;
    }
}

/* The piece after p (or the first, for null) that a rectangle meets, with
 * the clip set to it, or null */
static const Piece* next_piece(const Piece* p, int x0, int y0, int x1, int y1) {
    if (piece_whole)
        return 0;
    for (p = p ? p + 1 : pieces; p < pieces + npieces; p++)
        if (x0 <= p->x1 && x1 >= p->x0 && y0 <= p->y1 && y1 >= p->y0) {
            clip_to(p);
            return p;
        }
    return 0;
}

static const Piece* first_piece(int x0, int y0, int x1, int y1) {
    const Piece* p = clipped; /* the last piece drawn in, most likely */
    if (!p || x0 < p->x0 || x1 > p->x1 || y0 < p->y0 || y1 > p->y1)
        p = &pieces[(y0 >= seam_y ? piece_cols : 0) + (x0 >= seam_x)];
    piece_whole = x0 >= p->x0 && x1 <= p->x1 && y0 >= p->y0 && y1 <= p->y1;
    if (!piece_whole)
        return next_piece(0, x0, y0, x1, y1);
    clip_to(p);
    return p;
}

#define FOR_PIECES(p, x0, y0, x1, y1)                                                              \
    for (p = first_piece(x0, y0, x1, y1); p; p = next_piece(p, x0, y0, x1, y1))

enum { BLIT_SPRITE, BLIT_NANO, BLIT_TINT };

/* Draws a sprite on the composite */
static void comp_draw(int how, const int16_t* spr, int x, int y, int arg) {
    int x0, y0, x1, y1;
    const Piece* p;
    if (spr[0] <= 0)
        return;
    sprite_box(spr, x, y, &x0, &y0, &x1, &y1);
    FOR_PIECES(p, x0, y0, x1, y1) {
        if (how == BLIT_NANO)
            gfx_sprite_nano(comp, spr, x + p->dx, y + p->dy, arg);
        else if (how == BLIT_TINT)
            gfx_sprite_tint(comp, spr, x + p->dx, y + p->dy, arg);
        else
            gfx_sprite(comp, spr, x + p->dx, y + p->dy);
    }
}

/* Draws a shot's, an effect's or a title's sprite, marking where it went */
static void comp_blit(int how, const int16_t* spr, int x, int y, int arg) {
    int x0, y0, x1, y1;
    if (spr[0] <= 0)
        return;
    sprite_box(spr, x, y, &x0, &y0, &x1, &y1);
    mark(x0, y0, x1, y1);
    comp_draw(how, spr, x, y, arg);
}

/* What follows draws on the composite what is not a unit, and marks it */

static void comp_fill(int x0, int y0, int x1, int y1, int c) {
    const Piece* p;
    FOR_PIECES(p, x0, y0, x1, y1)
        gfx_fill(comp, x0 + p->dx, y0 + p->dy, x1 + p->dx, y1 + p->dy, c);
    mark(x0, y0, x1, y1);
}

static void comp_rect(int x0, int y0, int x1, int y1, int c) {
    const Piece* p;
    FOR_PIECES(p, x0, y0, x1, y1)
        gfx_rect(comp, x0 + p->dx, y0 + p->dy, x1 + p->dx, y1 + p->dy, c);
    mark(x0, y0, x1, y1);
}

static void comp_line(int x0, int y0, int x1, int y1, int c) {
    int lx = x0 < x1 ? x0 : x1, ty = y0 < y1 ? y0 : y1, rx = x0 > x1 ? x0 : x1, by = y0 > y1 ? y0 : y1;
    const Piece* p;
    FOR_PIECES(p, lx, ty, rx, by)
        gfx_line(comp, x0 + p->dx, y0 + p->dy, x1 + p->dx, y1 + p->dy, c);
    mark(lx, ty, rx, by);
}

static void comp_text(int x, int y, const char* s, int c) {
    int x1 = x + gfx_text_width(s), y0 = y - TT_ST(4, 2), y1 = y + TT_ST(16, 8);
    const Piece* p;
    FOR_PIECES(p, x, y0, x1, y1)
        gfx_text(comp, x + p->dx, y + p->dy, s, c);
    mark(x, y0, x1, y1);
}

/* Whether a feature is drawn on its own: it has a sprite, not baked in the map */
static int drawn_alone(int i) {
    const FeatureType* ft = feat_type(feats[i].type);
    return ft->sprite != FEAT_NONE && !(ft->flags & FF_BAKED);
}

/* Features back to front, kept in order as they come and go: those gone
 * (or whose slot another took, at another z) leave the order, and each new
 * one goes in at its place, after those of its z */
static void sort_features(void) {
    int i, n = 0;
    for (i = 0; i < nfeat_order; i++) {
        int k = feat_order[i];
        if (feats[k].alive && feats[k].z == feat_order_z[i] && drawn_alone(k)) {
            feat_order[n] = (int16_t)k;
            feat_order_z[n++] = feats[k].z;
        } else {
            in_order[k] = 0;
        }
    }
    nfeat_order = n;
    for (i = 0; i < nfeats; i++) {
        int lo = 0, hi = nfeat_order, z = feats[i].z;
        if (in_order[i] || !feats[i].alive || !drawn_alone(i))
            continue;
        while (lo < hi) {
            int mid = (lo + hi) >> 1;
            if (feat_order_z[mid] <= z)
                lo = mid + 1;
            else
                hi = mid;
        }
        memmove(feat_order + lo + 1, feat_order + lo, (size_t)(nfeat_order - lo) * sizeof feat_order[0]);
        memmove(feat_order_z + lo + 1, feat_order_z + lo, (size_t)(nfeat_order - lo) * sizeof feat_order_z[0]);
        feat_order[lo] = (int16_t)i;
        feat_order_z[lo] = (int16_t)z;
        nfeat_order++;
        in_order[i] = 1;
    }
}

/* A feature's sprite reaches FEAT_SIDE battlefield pixels either side of
 * its place on screen, FEAT_UP above it and FEAT_DOWN below */
#define FEAT_SIDE BF(80)
#define FEAT_UP BF(96)
#define FEAT_DOWN BF(16)

#if TARGET_TT
/* Lays the fog over rows ya..yb (of one 16-pixel cell row gy) of a piece,
 * cells gx0..gx1. A 16-pixel cell gx, gy is one quarter of fog tile
 * (gx - 1) / 2, (gy - 1) / 2; past the map's edges, the nearest sight cell
 * on it stands in. */
static void fog_rows(const Piece* p, int gy, int ya, int yb, int gx0, int gx1) {
    int tj = (gy - 1) >> 1, qy = (gy - 1) & 1, gx, r0 = tj, r1 = tj + 1;
    const uint8_t *e0, *e1;
    if (r0 < 0)
        r0 = 0;
    if (r0 >= ex_h)
        r0 = ex_h - 1;
    if (r1 >= ex_h)
        r1 = ex_h - 1;
    e0 = explored + mul16(r0, ex_stride);
    e1 = explored + mul16(r1, ex_stride);
    for (gx = gx0; gx <= gx1; gx++) {
        int ti = (gx - 1) >> 1, a = ti < 0 ? 0 : ti >= ex_w ? ex_w - 1 : ti, b = ti + 1 >= ex_w ? ex_w - 1 : ti + 1;
        int pat = (e0[a] ? 0 : 1) | (e0[b] ? 0 : 2) | (e1[a] ? 0 : 4) | (e1[b] ? 0 : 8), y;
        const uint16_t* keep;
        uint16_t* w;
        if (!pat)
            continue;
        w = (uint16_t*)(bg + (ya + p->dy) * RING_STRIDE + ((gx * 16 + p->dx) >> 4) * 8);
        if (pat == 15) {
            for (y = ya; y <= yb; y++, w += RING_STRIDE / 2) {
                ((uint32_t*)w)[0] = 0;
                ((uint32_t*)w)[1] = 0;
            }
            continue;
        }
        keep = common.fog + ((((ti * 7 + tj * 13) & 3) * 16 + pat) * 4 + qy * 2 + ((gx - 1) & 1)) * 16;
        for (y = ya; y <= yb; y++, w += RING_STRIDE / 2) {
            uint16_t k = keep[y & 15];
            w[0] &= k;
            w[1] &= k;
            w[2] &= k;
            w[3] &= k;
        }
    }
}
#else
/* The pattern of unexplored corners of fog tile ti in the tile row whose
 * top and bottom sight cells are e0 and e1; past the map's edges, the
 * nearest sight cell on it stands in */
static inline int fog_pat(const uint8_t* e0, const uint8_t* e1, int ti) {
    int a = ti, b = ti + 1;
    if (a < 0 || b >= ex_w) {
        a = ti < 0 ? 0 : ti >= ex_w ? ex_w - 1 : ti;
        b = ti + 1 >= ex_w ? ex_w - 1 : ti + 1 < 0 ? 0 : ti + 1;
    }
    return (e0[a] ? 0 : 1) | (e0[b] ? 0 : 2) | (e1[a] ? 0 : 4) | (e1[b] ? 0 : 8);
}

/* A fog tile's quarter, 8 rows of a byte: qx and qy 0 left and top, 1
 * right and bottom */
static const uint8_t* fog_quarter(int ti, int tj, int pat, int qx, int qy) {
    return common.fog + ((((ti * 7 + tj * 13) & 3) * 16 + pat) * 4 + qy * 2 + qx) * 8;
}

/* Lays the fog over rows ya..yb (of one 16-pixel cell row gy) of a piece,
 * cells gx0..gx1. Cell gx, gy is a quarter each of four fog tiles: its top
 * half of tiles gx - 1 and gx in row gy - 1, its bottom half of the same in
 * row gy, the left of each half of tile gx - 1 and the right of tile gx. */
static void fog_rows(const Piece* p, int gy, int ya, int yb, int gx0, int gx1) {
    int h;
    for (h = 0; h < 2; h++) {
        int y0 = gy * 16 + h * 8, y1 = y0 + 7, tj = gy - 1 + h, r0 = tj, r1 = tj + 1, gx, pr;
        const uint8_t *e0, *e1;
        if (y0 < ya)
            y0 = ya;
        if (y1 > yb)
            y1 = yb;
        if (y0 > y1)
            continue;
        r0 = r0 < 0 ? 0 : r0 >= ex_h ? ex_h - 1 : r0;
        r1 = r1 < 0 ? 0 : r1 >= ex_h ? ex_h - 1 : r1;
        e0 = explored + mul16(r0, ex_stride);
        e1 = explored + mul16(r1, ex_stride);
        /* a cell's right tile is the next one's left */
        pr = fog_pat(e0, e1, gx0 - 1);
        for (gx = gx0; gx <= gx1; gx++) {
            int pl = pr, y;
            const uint8_t *kl, *kr;
            uint16_t* w;
            pr = fog_pat(e0, e1, gx);
            if (!(pl | pr))
                continue;
            w = (uint16_t*)(bg + (y0 + p->dy) * RING_STRIDE + ((gx * 16 + p->dx) >> 4) * 8);
            if ((pl & pr) == 15) {
                for (y = y0; y <= y1; y++, w += RING_STRIDE / 2) {
                    ((uint32_t*)w)[0] = 0;
                    ((uint32_t*)w)[1] = 0;
                }
                continue;
            }
            kl = fog_quarter(gx - 1, tj, pl, 1, 1 - h);
            kr = fog_quarter(gx, tj, pr, 0, 1 - h);
            for (y = y0; y <= y1; y++, w += RING_STRIDE / 2) {
                uint16_t k = (uint16_t)(kl[y & 7] << 8 | kr[y & 7]);
                w[0] &= k;
                w[1] &= k;
                w[2] &= k;
                w[3] &= k;
            }
        }
    }
}
#endif

/* Draws one piece's part of the background over its terrain: battlefield
 * x0..x1 (on group edges), y0..y1, all inside the piece */
static void bg_render_piece(const Piece* p, int x0, int y0, int x1, int y1) {
    int i, lo, hi, zlo, zhi;
    gfx_clip(x0 + p->dx, y0 + p->dy, x1 + p->dx, y1 + p->dy);
    /* the features are in order of z, and a feature's y on screen is z less at
     * most 127 of TA's pixels (half the greatest height): find the first that
     * can reach */
    zlo = WORLD(y0 - FEAT_DOWN);
    zhi = WORLD(y1 + FEAT_UP) + 127;
    lo = 0;
    hi = nfeat_order;
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        if (feats[feat_order[mid]].z < zlo)
            lo = mid + 1;
        else
            hi = mid;
    }
    for (i = lo; i < nfeat_order && feats[feat_order[i]].z <= zhi; i++) {
        const Feature* f = &feats[feat_order[i]];
        int sx = BF(f->x), sy;
        if (sx < x0 - FEAT_SIDE || sx > x1 + FEAT_SIDE)
            continue;
        sy = BF(ground_screen_y(f->x, f->z));
        if (sy < y0 - FEAT_DOWN || sy > y1 + FEAT_UP)
            continue;
        gfx_sprite(bg, feat_sprite(f->type), sx + p->dx, sy + p->dy);
    }
    /* the fog over what no unit has explored */
    for (i = (y0 < 0 ? 0 : y0) >> 4; i <= y1 >> 4; i++)
        fog_rows(p, i, i * 16 > y0 ? i * 16 : y0, i * 16 + 15 < y1 ? i * 16 + 15 : y1, x0 >> 4, x1 >> 4);
}

/* Draws the background's battlefield rectangle x0..x1, y0..y1, as much of it
 * as the rings hold and the map has, and has the composite and the screens
 * take those cells from it */
static void bg_render(int x0, int y0, int x1, int y1) {
    int i, pass;
    x0 &= ~15;
    x1 |= 15;
    if (x0 < 0)
        x0 = 0;
    if (x1 > mapw - 1)
        x1 = mapw - 1;
    /* the rings can hold a few rows more than the view, past the map's end */
    if (y1 > maph - 1)
        y1 = maph - 1;
    if (y0 > y1)
        return;
    clipped = 0; /* bg_render_piece() sets clips of its own */
    /* every piece's terrain, drawn together, then the rest piece by piece:
     * the pieces never meet */
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < npieces; i++) {
            const Piece* p = &pieces[i];
            int ax = x0 > p->x0 ? x0 : p->x0, bx = x1 < p->x1 ? x1 : p->x1;
            int ay = y0 > p->y0 ? y0 : p->y0, by = y1 < p->y1 ? y1 : p->y1;
            if (ax > bx || ay > by)
                continue;
            if (pass)
                bg_render_piece(p, ax, ay, bx, by);
            else
                gfx_terrain(bg, mission.tilemap, mission.tw, ax, ay, ax + p->dx, ay + p->dy, bx - ax + 1, by - ay + 1);
        }
        if (!pass)
            gfx_terrain_flush(bg);
    }
    mark_in(dirty, x0, y0, x1, y1);
}

/* Brings the background up to date with the view, the features and the
 * explored map: draws only what came into the rings, the area round a
 * feature that came or went, and the fog tiles over cells uncovered */
static void bg_update(void) {
    int g0 = camx >> 4, dg = g0 - ring_g0, dy = camy - ring_y0, t;
    int left = g0 * 16, right = (g0 + RING_G) * 16 - 1, top = camy, bottom = camy + RING_H - 1;
    /* the features in order first, for whatever is drawn below */
    if (bg_version != feat_version) {
        bg_version = feat_version;
        sort_features();
    }
    if (dg || dy) {
        ring_g0 = g0;
        ring_y0 = camy;
        set_pieces();
    }
    if (fog_all || dg <= -RING_G || dg >= RING_G || dy <= -RING_H || dy >= RING_H) {
        bg_render(left, top, right, bottom);
    } else {
        if (dy > 0)
            bg_render(left, bottom - dy + 1, right, bottom);
        else if (dy < 0)
            bg_render(left, top, right, top - dy - 1);
        if (dg > 0)
            bg_render((g0 + RING_G - dg) * 16, top, right, bottom);
        else if (dg < 0)
            bg_render(left, top, (g0 - dg) * 16 - 1, bottom);
        /* the fog tiles over cells uncovered: a run of them at a time */
        for (t = fog_t0; t <= fog_t1; t++) {
            const uint8_t* row = fog_dirty + t * fog_stride;
            int y0 = t * FOG_TILE - FOG_TILE / 2, c = 0, start;
            if (y0 + FOG_TILE - 1 < top || y0 > bottom)
                continue;
            for (;;) {
                while (c < fog_stride && !row[c])
                    c++;
                if (c == fog_stride)
                    break;
                start = c;
                while (c < fog_stride && row[c])
                    c++;
                if (c * FOG_TILE - FOG_TILE / 2 - 1 >= left && start * FOG_TILE - FOG_TILE / 2 <= right)
                    bg_render(start * FOG_TILE - FOG_TILE / 2, y0, c * FOG_TILE - FOG_TILE / 2 - 1,
                              y0 + FOG_TILE - 1);
            }
        }
        if (feat_dirty_x0 <= feat_dirty_x1)
            bg_render(
                BF(feat_dirty_x0) - FEAT_SIDE,
                BF(feat_dirty_y0) - FEAT_UP,
                BF(feat_dirty_x1) + FEAT_SIDE,
                BF(feat_dirty_y1) + FEAT_DOWN
            );
    }
    for (t = fog_t0; t <= fog_t1; t++)
        memset(fog_dirty + t * fog_stride, 0, fog_stride);
    fog_t0 = ex_h + 1;
    fog_t1 = -1;
    fog_all = 0;
    feat_dirty_x0 = 0;
    feat_dirty_x1 = -1;
}

/* Whether a row of the view's cells, 32 on the TT or 16 on the ST, has none
 * marked, looked at four cells at a time */
_Static_assert(VIEW_COLS == 32 || VIEW_COLS == 16, "row_clear() looks at rows of 32 or 16 cells");
static int row_clear(const uint8_t* m) {
    const uint32_t* w = (const uint32_t*)m;
    return !(w[0] | w[1] | w[2] | w[3] | (VIEW_COLS == 32 ? w[4] | w[5] | w[6] | w[7] : 0));
}

/* Readies the composite: the background in the cells to draw again */
static void comp_restore(void) {
    int r;
    gfx_batch(comp, bg);
    for (r = 0; r < CELL_ROWS; r++) {
        uint32_t m = dirty[r];
        int c = 0;
        while (m) {
            int n = 0;
            for (; !(m & 1); m >>= 1)
                c++;
            for (; m & 1; m >>= 1)
                n++;
            gfx_batch_add(c * 16, r * 16, c * 16, r * 16, n * 16, 16);
            c += n;
        }
    }
    gfx_batch_end();
}

/* Keeps the cells of the composite that changed this frame, for the
 * screens: those drawn again and those drawn over */
static void comp_marks(void) {
    int r;
    mark_cur = (mark_cur + 1) % NMARKS;
    for (r = 0; r < CELL_ROWS; r++) {
        marks[mark_cur][r] = dirty[r] | trans[r];
        dirty[r] = 0;
    }
}

/* Copies n groups of the composite's ring row row, from ring group c on, to d */
static void view_row(uint32_t* d, const uint8_t* row, int c, int n) {
    const uint32_t* a = (const uint32_t*)(row + c * 8);
    int i, first = (RING_G - c < n ? RING_G - c : n) * 2;
    for (i = 0; i < first; i++)
        d[i] = a[i];
    a = (const uint32_t*)row - first;
    for (; i < n * 2; i++)
        d[i] = a[i];
}

/* The ring row of the view's first row, set by comp_to_screen() */
static int view_rr;

/* Copies view rows y0..y1, screen groups k0..k1, from the composite to the
 * screen comp_to_screen() batches for: in up to four blits, where the ring
 * wraps across and down */
static void copy_view(int y0, int y1, int k0, int k1) {
    int c = ((camx >> 4) + k0) & (RING_G - 1), n = k1 - k0 + 1;
    int first = RING_G - c < n ? RING_G - c : n, rest = n - first;
    int rr = view_rr + y0, h = y1 - y0 + 1, top;
    if (rr >= RING_H)
        rr -= RING_H;
    top = RING_H - rr < h ? RING_H - rr : h;
    int x = VIEW_X + k0 * 16, y = VIEW_Y + y0;
    gfx_batch_add(x, y, c * 16, rr, first * 16, top);
    if (rest)
        gfx_batch_add(x + first * 16, y, 0, rr, rest * 16, top);
    if (h > top) {
        gfx_batch_add(x, y + top, c * 16, 0, first * 16, h - top);
        if (rest)
            gfx_batch_add(x + first * 16, y + top, 0, 0, rest * 16, h - top);
    }
}

/* Copies to the screen what changed in the composite since it was last copied there */
static void comp_to_screen(uint8_t* scr) {
    int r, k, g0 = camx >> 4, age = (int)(game_frames - S->last_frame);
    view_rr = ring_mod(camy, RING_H);
    gfx_batch(scr, comp);
    if (S->cam_x != camx || S->cam_y != camy || age < 1 || age > NMARKS) {
        S->cam_x = camx;
        S->cam_y = camy;
        copy_view(0, VIEW_H - 1, 0, VIEW_COLS - 1);
    } else {
        /* the battlefield's cells in view that a frame since marked: screen
         * group j shows the battlefield's group g0 + j, ring column cg + j */
        int rr = ring_mod(camy >> 4, CELL_ROWS), cg = ring_mod(g0, RING_G), i, m = mark_cur;
        uint32_t since[CELL_ROWS]; /* the cells marked since this screen was drawn */
        memcpy(since, marks[m], sizeof since);
        for (i = 1; i < age; i++) {
            m = m ? m - 1 : NMARKS - 1;
            for (r = 0; r < CELL_ROWS; r++)
                since[r] |= marks[m][r];
        }
        for (r = camy >> 4; r <= (camy + VIEW_H - 1) >> 4; r++, rr = rr + 1 < CELL_ROWS ? rr + 1 : 0) {
            int y0 = r * 16 > camy ? r * 16 - camy : 0;
            int y1 = r * 16 + 15 < camy + VIEW_H - 1 ? r * 16 + 15 - camy : VIEW_H - 1;
            int j = 0;
            uint32_t v = since[rr];
            if (cg)
                v = (v >> cg | v << (RING_G - cg)) & RING_ALL; /* bit j for screen group j */
            while (v) {
                int j0;
                for (; !(v & 1); v >>= 1)
                    j++;
                j0 = j;
                for (; v & 1; v >>= 1)
                    j++;
                copy_view(y0, y1, j0, j - 1);
            }
        }
        /* and the cells this screen's own pointer covered */
        for (r = 0; r < VIEW_ROWS; r++) {
            if (row_clear(S->extra[r]))
                continue;
            for (k = 0; k < VIEW_COLS; k++) {
                int n = k;
                if (!S->extra[r][k])
                    continue;
                while (n + 1 < VIEW_COLS && S->extra[r][n + 1])
                    n++;
                copy_view(r * 16, r * 16 + 15 < VIEW_H ? r * 16 + 15 : VIEW_H - 1, k, n);
                k = n;
            }
        }
    }
    gfx_batch_end();
    memset(S->extra, 0, sizeof S->extra);
    S->last_frame = game_frames;
}

/* ------------------------------------------------------------ the bars */

/* A resource's bar is RES_W pixels long; the line below the battlefield
 * starts at INFO_X, with a line of text at INFO_Y0 and one at INFO_Y1 */
#define RES_W TT_ST(100, 50)
#define INFO_X TT_ST(140, 70)
#define INFO_Y0 TT_ST(452, 185)
#define INFO_Y1 TT_ST(464, 192)

static void draw_resource(uint8_t* scr, int x, int32_t have, int32_t store, int32_t income, int colour) {
    char s[32];
    int w = store > 0 ? (int)((int64_t)(have >> 8) * RES_W / store) : 0;
    if (w > RES_W)
        w = RES_W;
    if (w < 0)
        w = 0;
    gfx_fill(scr, x, TT_ST(9, 4), x + RES_W, TT_ST(12, 6), C_BLACK);
    gfx_fill(scr, x, TT_ST(9, 4), x + w, TT_ST(12, 6), colour);
    sprintf(s, "%ld", (long)(have >> 8));
    gfx_text(scr, x, TT_ST(16, 8), s, C_WHITE);
    sprintf(s, "%ld", (long)store);
    gfx_text(scr, x + RES_W - gfx_text_width(s), TT_ST(16, 8), s, C_LGREY);
    sprintf(
        s,
        "%c%ld.%ld",
        income < 0 ? '-' : '+',
        (long)((income < 0 ? -income : income) * TICKS / 256),
        (long)((income < 0 ? -income : income) * TICKS * 10 / 256 % 10)
    );
    gfx_text(scr, x + RES_W + TT_ST(8, 4), TT_ST(5, 2), s, income >= 0 ? C_GREEN : C_RED);
}

/* The units under the pointer, found once a frame (and again if it moves):
 * the player's and the computer's in under[], and the nearer of them */
static int under[2];
static int hover_unit(void) {
    static int32_t frame = -1;
    static int hover, x, y;
    if (frame != game_frames || x != input_x() || y != input_y()) {
        frame = game_frames;
        x = input_x();
        y = input_y();
        under[0] = under[1] = hover = -1;
        if (in_view(x, y)) {
            int d[2];
            units_at(VIEW_TA_X(x), VIEW_TA_Y(y), 3, unit_shown, under, d);
            hover = nearer_of(under, d);
        }
    }
    return hover;
}

/* The unit type of the build picture under the pointer, or -1 */
static int hover_pic(void) {
    int mu = menu_unit(), slot = pic_slot(input_x(), input_y());
    if (page != 0 || mu < 0 || slot < 0)
        return -1;
    return build_option(mu, slot);
}

/* The bars' parts (BAR_METAL ...), the last about the unit under the pointer
 * or selected, and messages. Each is drawn into ui, and copied to the
 * screens, only when what it shows changes; the boxes are whole groups, so
 * that text clips cleanly at their edges. */
static const struct {
    int16_t x0, y0, x1, y1;
} bar_box[NBARS] = {
    {TT_ST(208, 96), 0, TT_ST(399, 207), VIEW_Y - 1},
    {TT_ST(464, 224), 0, SCREEN_W - 1, VIEW_Y - 1},
    {VIEW_X, VIEW_Y + VIEW_H, SCREEN_W - 1, SCREEN_H - 1},
};

/* The unit the line below the battlefield is about: the one under the
 * pointer (hover), else the first selected, or -1 */
static int info_unit(int* hover) {
    int sel = -1;
    *hover = hover_unit();
    if (*hover >= 0)
        sel = *hover;
    else
        selected(SEL_ALL, &sel);
    return sel;
}

static uint32_t bar_key(int part) {
    const Player* p = &players[PLAYER];
    uint32_t k;
    int h, sel;
    if (part == BAR_METAL)
        return (uint32_t)(p->metal >> 8) * 31 + (uint32_t)p->mstore * 7 + (uint32_t)p->mincome * 3;
    if (part == BAR_ENERGY)
        return (uint32_t)(p->energy >> 8) * 31 + (uint32_t)p->estore * 7 + (uint32_t)p->eincome * 3;
    sel = info_unit(&h);
    k = (uint32_t)(sel + 1) * 1009 + (uint32_t)selected(SEL_ALL, 0) * 77 + (h >= 0);
    if (sel >= 0) {
        const Unit* u = &units[sel];
        k += (uint32_t)u->hp * 3 + u->paralyzed + (uint32_t)u->owner * 8191 +
             (u->flags & UF_UNBUILT ? (uint32_t)built_of(u, 100) * 5 + 4099 : 0);
    }
    k += (sim_tick_count - sim_message_tick < TICKS * 4) ? (uint32_t)sim_message_tick : 0;
    k += (uint32_t)(hover_pic() + 2) * 7919;
    return k;
}

/* The line below the battlefield */
static void draw_info(uint8_t* scr) {
    char s[96];
    int hover, sel = info_unit(&hover);
    if (hover_pic() >= 0)
        sel = -1;
    if (sel >= 0) {
        const Unit* u = &units[sel];
        const UnitType* t = &unittypes[u->type];
        int w = (int)((int64_t)u->hp * 100 / (t->maxhp ? t->maxhp : 1)), n = selected(SEL_ALL, 0);
        if (w < 0)
            w = 0;
        if (n > 1 && hover < 0)
            sprintf(s, "%s - %s  (%d selected)", t->title, t->desc, n);
        else
            sprintf(s, "%s - %s", t->title, t->desc);
        gfx_text(scr, INFO_X, INFO_Y0, s, u->owner == PLAYER ? C_WHITE : C_RED);
        gfx_fill(scr, INFO_X, TT_ST(468, 194), INFO_X + 100 / TT_ST(1, 2), TT_ST(472, 196), C_BLACK);
        gfx_fill(scr, INFO_X, TT_ST(468, 194), INFO_X + w / TT_ST(1, 2), TT_ST(472, 196),
                 w > 50 ? C_GREEN : (w > 25 ? C_YELLOW : C_RED));
        if (u->flags & UF_UNBUILT) {
            sprintf(s, "Being built: %d%%", built_of(u, 100));
            gfx_text(scr, TT_ST(250, 125), INFO_Y1, s, C_GREEN);
        } else if (u->paralyzed) {
            gfx_text(scr, TT_ST(250, 125), INFO_Y1, "Paralyzed", C_YELLOW);
        } else {
            sprintf(s, "%ld/%d", (long)u->hp, t->maxhp);
            gfx_text(scr, TT_ST(250, 125), INFO_Y1, s, C_LGREY);
        }
    }
    {
        int bt = hover_pic();
        if (bt >= 0) {
            const UnitType* t = &unittypes[bt];
            sprintf(s, "%s - %s", t->title, t->desc);
            gfx_text(scr, INFO_X, INFO_Y0, s, C_WHITE);
            sprintf(
                s,
                "Metal %lu   Energy %lu",
                (unsigned long)t->metalcost,
                (unsigned long)t->energycost
            );
            gfx_text(scr, INFO_X, INFO_Y1, s, C_YELLOW);
        }
    }
    if (sim_tick_count - sim_message_tick < TICKS * 4)
        gfx_text(scr, TT_ST(420, 210), INFO_Y1, sim_message, C_YELLOW);
}

/* A part of the bars, clipped to its box */
static void draw_bar(uint8_t* scr, int part) {
    const Player* p = &players[PLAYER];
    gfx_clip(bar_box[part].x0, bar_box[part].y0, bar_box[part].x1, bar_box[part].y1);
    if (part == BAR_METAL)
        draw_resource(scr, TT_ST(212, 106), p->metal, p->mstore, p->mincome, C_SILVER);
    else if (part == BAR_ENERGY)
        draw_resource(scr, TT_ST(466, 233), p->energy, p->estore, p->eincome, C_YELLOW);
    else
        draw_info(scr);
    gfx_clip_full();
}

static uint32_t side_key(void) {
    int mu = menu_unit(), i;
    uint32_t k = (uint32_t)page * 7 + (uint32_t)mode * 131 + (uint32_t)(build_type + 1) * 1031 +
                 (uint32_t)build_page * 17 + (uint32_t)(mu + 1) * 4099 + (uint32_t)selected(SEL_ALL, 0) * 3;
    if (mu >= 0) {
        const Unit* u = &units[mu];
        for (i = 0; i < 6; i++)
            k = k * 31 + u->fq_count[i] * 7 + u->fq_type[i];
        if (u->nano >= 0 && units[u->nano].alive)
            k += units[u->nano].progress >> 8;
    }
    return k;
}

/* The minimap as explored: the mission's, black where no unit has been */
static uint16_t* mini;
static uint16_t mini_cx[MINI], mini_cy[MINI]; /* the sight cell under the minimap's each column and row */

/* What the minimap last showed, to draw again only the rows that change: each
 * unit's dot (0 for none, else 1 << 31, whether it is selected, its colour,
 * row and column), and the view's box */
static uint32_t mini_dot[MAX_UNITS];
static int mini_hi, mini_box[4];
static uint8_t mini_redraw[MINI]; /* ui's rows to draw again */
static int32_t mini_serial;       /* the minimap's version in ui */
static int32_t mini_row[MINI];    /* the version in which each of ui's first MINI rows last changed */

static void mini_start(void) {
    int i;
    for (i = 0; i < mission.mw && i < MINI; i++)
        mini_cx[i] = (uint16_t)(((2 * i + 1) * mapw / (2 * mission.mw)) >> EX_BF);
    for (i = 0; i < mission.mh && i < MINI; i++)
        mini_cy[i] = (uint16_t)(((2 * i + 1) * maph / (2 * mission.mh)) >> EX_BF);
    memset(mini_dirty, 1, (size_t)ex_h);
    mini_any = 1;
    memset(mini_dot, 0, sizeof mini_dot);
    memset(mini_row, 0, sizeof mini_row);
    mini_hi = 0;
    memset(mini_box, 0xFF, sizeof mini_box);
}

/* Brings the minimap's rows over the cell rows explored since up to date;
 * rows over the same cell row share their masks */
static void mini_update(void) {
    int y, g, b, groups = mission.mw / 16, last = -1;
    uint16_t m[MINI / 16];
    for (y = 0; y < mission.mh; y++) {
        const uint16_t* s = mission.minimap + y * groups * 4;
        uint16_t* d = mini + y * groups * 4;
        int cy = mini_cy[y];
        if (!mini_dirty[cy])
            continue;
        mini_redraw[minimap_oy + y] = 1;
        if (cy != last) {
            /* explored[] holds 0 or 1: the bits are added in, left to right */
            const uint8_t* e = explored + mul16(cy, ex_stride);
            const uint16_t* cx = mini_cx;
            last = cy;
            for (g = 0; g < groups; g++) {
                uint16_t k = 0;
                for (b = 0; b < 16; b++)
                    k = (uint16_t)(k + k + e[*cx++]);
                m[g] = k;
            }
        }
        for (g = 0; g < groups; g++, s += 4, d += 4) {
            d[0] = s[0] & m[g];
            d[1] = s[1] & m[g];
            d[2] = s[2] & m[g];
            d[3] = s[3] & m[g];
        }
    }
    memset(mini_dirty, 0, (size_t)ex_h);
    mini_any = 0;
}

/* A unit's dot on the minimap, as mini_dot holds it */
/* A battlefield x or y on the minimap: they are 0 to mapw and maph or a
 * view's width past them, below 32768, so the products fit in 32 bits */
static int mini_x(int bx) {
    return minimap_ox + (int)divu16(mulu16(bx, mission.mw), mapw);
}

static int mini_y(int by) {
    return minimap_oy + (int)divu16(mulu16(by, mission.mh), maph);
}

static uint32_t mini_dot_of(const Unit* u) {
    uint32_t x, y;
    if (!u->alive || (!unit_shown(u) && !(u->flags & UF_ON_RADAR)))
        return 0;
    x = (uint32_t)mini_x(BF(u->x >> FIX)) & 0x3FF;
    y = (uint32_t)mini_y(BF(u->z >> FIX)) & 0x3FF;
    return 0x80000000UL | (uint32_t)((u->flags & UF_SELECTED) != 0) << 24 |
           (uint32_t)(unittypes[u->type].side ? C_RED : C_BLUE) << 20 | y << 10 | x;
}

/* Marks ui's rows y0..y1 to draw again, those in the minimap */
static void mini_mark(int y0, int y1) {
    if (y0 < minimap_oy)
        y0 = minimap_oy;
    if (y1 > minimap_oy + mission.mh - 1)
        y1 = minimap_oy + mission.mh - 1;
    for (; y0 <= y1; y0++)
        mini_redraw[y0] = 1;
}

/* Marks the rows a dot covers */
static void mini_mark_dot(uint32_t d) {
    int y = (int)(d >> 10 & 0x3FF);
    if (d)
        mini_mark(y, d >> 24 & 1 ? y + 1 : y);
}

/* Draws again the minimap's rows where a dot, the view's box or what is
 * explored changed, as the whole would be drawn, and records them in
 * mini_row; 0 if none did */
static int draw_minimap(uint8_t* scr) {
    int i, y, y0, ox = minimap_ox, oy = minimap_oy, groups = mission.mw / 16, hi;
    int box[4];
    box[0] = mini_x(camx);
    box[1] = mini_y(camy);
    box[2] = mini_x(camx + VIEW_W) - 1;
    box[3] = mini_y(camy + VIEW_H) - 1;
    if (mini_any)
        mini_update();
    if (memcmp(box, mini_box, sizeof box)) {
        mini_mark(mini_box[1], mini_box[3]);
        mini_mark(box[1], box[3]);
        memcpy(mini_box, box, sizeof box);
    }
    hi = unit_hi > mini_hi ? unit_hi : mini_hi;
    for (i = 0; i < hi; i++) {
        uint32_t d = i < unit_hi ? mini_dot_of(&units[i]) : 0;
        if (d != mini_dot[i]) {
            mini_mark_dot(mini_dot[i]);
            mini_mark_dot(d);
            mini_dot[i] = d;
        }
    }
    mini_hi = unit_hi;
    for (y = oy; y < oy + mission.mh && !mini_redraw[y]; y++)
        ;
    if (y == oy + mission.mh)
        return 0;
    /* the terrain, a run of rows at a time, then the dots and the view's box */
    for (y = oy; y < oy + mission.mh; y++) {
        if (!mini_redraw[y])
            continue;
        for (y0 = y; y < oy + mission.mh && mini_redraw[y]; y++)
            mini_row[y] = mini_serial + 1;
        gfx_copy(scr, ox, y0, (uint8_t*)mini, 0, y0 - oy, groups * 16, y - y0);
    }
    gfx_clip(ox, oy, ox + mission.mw - 1, oy + mission.mh - 1);
    {
        /* the units' dots on the rows drawn again, as one list in the order
         * they were drawn one by one */
        static gfx_point pts[MAX_UNITS * 3];
        static uint8_t cols[MAX_UNITS * 3];
        int n = 0;
        for (i = 0; i < unit_hi; i++) {
            uint32_t d = mini_dot[i];
            int x = (int)(d & 0x3FF);
            uint8_t c = (uint8_t)(d >> 20 & 15);
            if (!d)
                continue;
            y = (int)(d >> 10 & 0x3FF);
            if (y < MINI && mini_redraw[y]) {
                pts[n].x = (int16_t)x;
                pts[n].y = (int16_t)y;
                cols[n++] = c;
                pts[n].x = (int16_t)(x + 1);
                pts[n].y = (int16_t)y;
                cols[n++] = c;
            }
            if (d >> 24 & 1 && y + 1 < MINI && mini_redraw[y + 1]) {
                pts[n].x = (int16_t)x;
                pts[n].y = (int16_t)(y + 1);
                cols[n++] = C_WHITE;
            }
        }
        gfx_points(scr, pts, cols, n);
    }
    for (y = oy; y < oy + mission.mh; y++) {
        if (!mini_redraw[y])
            continue;
        for (y0 = y; y < oy + mission.mh && mini_redraw[y]; y++)
            ;
        gfx_clip(ox, y0, ox + mission.mw - 1, y - 1);
        gfx_rect(scr, box[0], box[1], box[2], box[3], C_WHITE);
    }
    memset(mini_redraw, 0, sizeof mini_redraw);
    return 1;
}

/* ------------------------------------------------------------ the battlefield */

#define MAX_DRAW 450
static uint32_t drawlist[MAX_DRAW];
static int16_t draw_y[MAX_UNITS]; /* where each unit in the list is drawn on screen (unit_draw_y()) */

static void sort_draw(int n) {
    /* Shell sort on depth (high 16 bits), by Ciura's gaps */
    static const int gaps[] = {132, 57, 23, 10, 4, 1};
    int g, i, j;
    for (g = 0; g < 6; g++) {
        int gap = gaps[g];
        for (i = gap; i < n; i++) {
            uint32_t v = drawlist[i];
            for (j = i; j >= gap && drawlist[j - gap] > v; j -= gap)
                drawlist[j] = drawlist[j - gap];
            drawlist[j] = v;
        }
    }
}

#if TARGET_ST
/* The selection's boxes this frame, drawn together a piece at a time: the
 * corners as two lists of runs, the health bars as one a colour. A call
 * of STDL's costs its set-up, a few thousand cycles on a 68000, and with
 * every unit selected four a box were a fifth of a frame. */
#define SEL_BOXES 64
static struct {
    int16_t x, top, bot, r, w;
    uint8_t colour; /* the bar's, 1 to 3 */
} sel_box[SEL_BOXES];
static int nsel_box;

static void flush_selection(void) {
    static gfx_span h[SEL_BOXES * 4], v[SEL_BOXES * 4], bar[4][SEL_BOXES];
    static const uint8_t bar_colour[4] = {C_BLACK, C_GREEN, C_YELLOW, C_RED};
    int i, k, c;
    for (k = 0; k < npieces; k++) {
        const Piece* p = &pieces[k];
        int nh = 0, nb[4] = {0, 0, 0, 0};
        for (i = 0; i < nsel_box; i++) {
            int x = sel_box[i].x, r = sel_box[i].r, sx, t0, b0;
            gfx_span* q;
            if (x - r > p->x1 || x + r < p->x0 || sel_box[i].top > p->y1 || sel_box[i].bot + 2 < p->y0)
                continue;
            sx = x + p->dx;
            t0 = sel_box[i].top + p->dy;
            b0 = sel_box[i].bot + p->dy;
            /* the corners' eight lines, 3 pixels each */
            q = h + nh;
            q[0].x = q[2].x = (int16_t)(sx - r);
            q[1].x = q[3].x = (int16_t)(sx + r - 2);
            q[0].y = q[1].y = (int16_t)t0;
            q[2].y = q[3].y = (int16_t)b0;
            q = v + nh;
            q[0].x = q[2].x = (int16_t)(sx - r);
            q[1].x = q[3].x = (int16_t)(sx + r);
            q[0].y = q[1].y = (int16_t)t0;
            q[2].y = q[3].y = (int16_t)(b0 - 2);
            for (c = 0; c < 4; c++)
                h[nh + c].len = v[nh + c].len = 3;
            nh += 4;
            q = &bar[0][nb[0]++];
            q->x = (int16_t)(sx - r);
            q->y = (int16_t)(b0 + 2);
            q->len = (int16_t)(2 * r + 1);
            c = sel_box[i].colour;
            q = &bar[c][nb[c]++];
            q->x = (int16_t)(sx - r);
            q->y = (int16_t)(b0 + 2);
            q->len = (int16_t)(sel_box[i].w + 1);
        }
        if (!nh)
            continue;
        clip_to(p);
        gfx_hspans(comp, h, nh, C_WHITE);
        gfx_vspans(comp, v, nh, C_WHITE);
        for (c = 0; c < 4; c++)
            if (nb[c])
                gfx_hspans(comp, bar[c], nb[c], bar_colour[c]);
    }
    nsel_box = 0;
}

#endif

/* A selected unit's box, at x, y on the battlefield: its corners, and its
 * health under it */
static void draw_selection(const Unit* u, int x, int y) {
    const UnitType* t = &unittypes[u->type];
    int r = BF(t->radius) + TT_ST(2, 1), top = y - BF(t->top) - TT_ST(2, 1), bot = y + TT_ST(4, 2), w;
#if TARGET_TT
    int l = 4;
    const Piece* p;
#endif
    if (t->kind != UK_MOBILE) {
        r = BF(t->footx * 8);
        bot = y + BF(t->footz * 8) - TT_ST(4, 2);
    }
#if TARGET_TT
    /* the health bar: hp is at most 65535, so this fits 32 bits */
    w = (int)(u->hp * 2 * r / (t->maxhp ? t->maxhp : 1));
    if (w < 0)
        w = 0;
    FOR_PIECES(p, x - r, top, x + r, bot + 3) {
        int sx = x + p->dx, t0 = top + p->dy, b0 = bot + p->dy;
        /* the corners' eight lines as two lists, which STDL draws in a
         * call each */
        gfx_span h[4] = {{(int16_t)(sx - r), (int16_t)t0, (int16_t)(l + 1)},
                         {(int16_t)(sx + r - l), (int16_t)t0, (int16_t)(l + 1)},
                         {(int16_t)(sx - r), (int16_t)b0, (int16_t)(l + 1)},
                         {(int16_t)(sx + r - l), (int16_t)b0, (int16_t)(l + 1)}};
        gfx_span v[4] = {{(int16_t)(sx - r), (int16_t)t0, (int16_t)(l + 1)},
                         {(int16_t)(sx + r), (int16_t)t0, (int16_t)(l + 1)},
                         {(int16_t)(sx - r), (int16_t)(b0 - l), (int16_t)(l + 1)},
                         {(int16_t)(sx + r), (int16_t)(b0 - l), (int16_t)(l + 1)}};
        gfx_hspans(comp, h, 4, C_WHITE);
        gfx_vspans(comp, v, 4, C_WHITE);
        gfx_fill(comp, sx - r, b0 + 2, sx + r, b0 + 3, C_BLACK);
        gfx_fill(comp, sx - r, b0 + 2, sx - r + w, b0 + 3, w > r ? C_GREEN : (w > r / 2 ? C_YELLOW : C_RED));
    }
    mark(x - r, top, x + r, bot + 3);
#else
    /* the health bar: hp is at most 65535 and the box under 256 wide, so
     * this is a 16-bit multiply and a 32 by 16-bit division */
    w = u->hp <= 0 || !t->maxhp ? 0 : (int)divu16(mulu16(u->hp < t->maxhp ? u->hp : t->maxhp, 2 * r), t->maxhp);
    if (nsel_box == SEL_BOXES)
        flush_selection();
    sel_box[nsel_box].x = (int16_t)x;
    sel_box[nsel_box].top = (int16_t)top;
    sel_box[nsel_box].bot = (int16_t)bot;
    sel_box[nsel_box].r = (int16_t)r;
    sel_box[nsel_box].w = (int16_t)w;
    sel_box[nsel_box++].colour = (uint8_t)(w > r ? 1 : w > r / 2 ? 2 : 3);
    mark(x - r, top, x + r, bot + 2);
#endif
}

/* What each unit drew on the composite last frame. A unit that draws the
 * same again is left there, unless something under or over it is drawn
 * again: those cells are drawn again whole, from the background up. */
enum { LOOK_PLAIN, LOOK_NANO, LOOK_TINT }; /* drawn whole, half built, paralyzed in its flash */
typedef struct {
    const int16_t* spr;     /* null for nothing */
    int16_t x0, y0, x1, y1; /* the box it covers */
    int32_t built;          /* how far built, for the nanolathe's frame */
    uint16_t depth;         /* its place in the order */
    uint16_t type;          /* its type */
    uint8_t look;           /* a LOOK_ */
    uint8_t seen;           /* the drawing it was last in */
} Drawn;
static Drawn drawn[MAX_UNITS];
static int drawn_hi, ndraw;
static uint8_t draw_no;
static uint8_t redraw[MAX_DRAW];

static void draw_unit(const Drawn* d) {
    int x = d->x0 + d->spr[2], y = d->y0 + d->spr[3];
    if (d->look == LOOK_NANO) {
        comp_draw(BLIT_NANO, d->spr, x, y, (int)d->built);
    } else {
        comp_draw(BLIT_SPRITE, d->spr, x, y, 0);
        if (d->look == LOOK_TINT)
            comp_draw(BLIT_TINT, d->spr, x, y, C_WHITE);
    }
}

/* Notes what each unit in the draw list draws this frame, marking where it
 * was and where it is when that changed, and where units no longer drawn
 * were */
static void units_changed(int n) {
    int k, i, hi = 0;
    draw_no++;
    for (k = 0; k < n; k++) {
        const Unit* u;
        const UnitType* t;
        const int16_t* spr;
        Drawn* d;
        int sx, sy, x0, y0, x1, y1, look = LOOK_PLAIN;
        int32_t built = 0;
        i = drawlist[k] & 0xFFFF;
        u = &units[i];
        t = &unittypes[u->type];
        d = &drawn[i];
        spr = unit_frame(u->type, t->ndirs == 16 ? ((u->heading + 2048) >> 12) & 15 : 0);
        sx = BF(u->x >> FIX);
        sy = draw_y[i];
        if (u->flags & UF_UNBUILT) {
            look = LOOK_NANO;
            built = built_of(u, 256);
        } else {
            /* a walking unit bobs a pixel as it goes */
            if (u->speed && t->kind == UK_MOBILE && ((game_frames >> 1) & 1))
                sy--;
            if (u->paralyzed && (game_frames & 2))
                look = LOOK_TINT;
        }
        redraw[k] = 0;
        d->seen = draw_no;
        if (i >= hi)
            hi = i + 1;
        if (spr[0] <= 0)
            spr = 0;
        else
            sprite_box(spr, sx, sy, &x0, &y0, &x1, &y1);
        if (spr == d->spr && (!spr || (x0 == d->x0 && y0 == d->y0 && u->type == d->type &&
                                       look == d->look && built == d->built &&
                                       drawlist[k] >> 16 == d->depth)))
            continue;
        if (d->spr)
            mark_in(dirty, d->x0, d->y0, d->x1, d->y1);
        d->spr = spr;
        if (!spr)
            continue;
        d->x0 = (int16_t)x0;
        d->y0 = (int16_t)y0;
        d->x1 = (int16_t)x1;
        d->y1 = (int16_t)y1;
        d->type = u->type;
        d->look = (uint8_t)look;
        d->built = built;
        d->depth = (uint16_t)(drawlist[k] >> 16);
        mark_in(dirty, x0, y0, x1, y1);
        redraw[k] = 1;
    }
    for (i = 0; i < drawn_hi; i++)
        if (drawn[i].spr && drawn[i].seen != draw_no) {
            mark_in(dirty, drawn[i].x0, drawn[i].y0, drawn[i].x1, drawn[i].y1);
            drawn[i].spr = 0;
        }
    drawn_hi = hi;
}

/* Draws this frame's moving things on the composite, at battlefield
 * coordinates (y as on screen) */
static void draw_battlefield(void) {
    int i, n = 0, grew;
    /* what can reach into the view, in TA's pixels */
    int x0 = WORLD(camx) - 96, x1 = WORLD(camx + VIEW_W) + 96, y0 = WORLD(camy) - 64, y1 = WORLD(camy + VIEW_H) + 128;
    uint32_t tt0 = HZ200;
    for (i = 0; i < unit_hi && n < MAX_DRAW; i++) {
        const Unit* u = &units[i];
        const UnitType* t;
        int ux, uz, gy, lift;
        if (!u->alive)
            continue;
        ux = u->x >> FIX;
        uz = u->z >> FIX;
        if (ux < x0 || ux > x1 || uz < y0 || uz > y1)
            continue;
        gy = unit_screen_y(u);
        if (u->owner != PLAYER && !enemy_shown(u, gy))
            continue;
        t = &unittypes[u->type];
        lift = unit_lift(u);
        draw_y[i] = (int16_t)BF(gy - lift);
        /* buildings sort by their back edge, so units in front of them come
         * later; aircraft come after everything on the ground */
        if (t->kind != UK_MOBILE)
            uz -= t->footz * 8 - 8;
        else if (lift)
            uz += 0x4000;
        drawlist[n++] = (uint32_t)(uz + 64) << 16 | (uint32_t)i;
    }
    sort_draw(n);
    ndraw = n;
    /* the cells to draw again: where the background changed, where last
     * frame's shots and effects were, and where units changed; then those
     * of every unit that meets them, until none does */
    for (i = 0; i < CELL_ROWS; i++) {
        dirty[i] |= trans[i];
        trans[i] = 0;
    }
    units_changed(n);
    do {
        grew = 0;
        for (i = 0; i < n; i++) {
            const Drawn* d = &drawn[drawlist[i] & 0xFFFF];
            if (!redraw[i] && d->spr && spread(dirty, d->x0, d->y0, d->x1, d->y1))
                redraw[i] = grew = 1;
        }
    } while (grew);
    comp_restore();
    stage_hz[5] += HZ200 - tt0;
    tt0 = HZ200;
    clipped = 0;
    for (i = 0; i < n; i++)
        if (redraw[i])
            draw_unit(&drawn[drawlist[i] & 0xFFFF]);
    stage_hz[6] += HZ200 - tt0;
    /* nanolathe sprays */
    for (i = 0; i < unit_hi; i++) {
        const Unit* u = &units[i];
        int sx, sy, tx, ty;
        if (!u->alive || u->nano == -1 || (u->flags & UF_UNBUILT))
            continue;
        if (u->owner != PLAYER && !((u->flags & UF_SEEN) && unit_shown(u)))
            continue;
        sx = u->x >> FIX;
        sy = unit_draw_y(u) - unittypes[u->type].top / 2;
        if (u->nano >= 0) {
            const Unit* v = &units[u->nano];
            if (!v->alive)
                continue;
            tx = (v->x >> FIX) + ((game_frames * 7 + i * 3) % 17) - 8;
            ty = unit_draw_y(v) - unittypes[v->type].top / 2 + ((game_frames * 5 + i) % 11) - 5;
        } else {
            const Feature* f;
            if (~u->nano >= nfeats)
                continue;
            f = &feats[~u->nano];
            if (!f->alive)
                continue;
            tx = f->x + ((game_frames * 7) % 13) - 6;
            ty = ground_screen_y(f->x, f->z) - 8;
        }
        if (sx < x0 - 200 || sx > x1 + 200 || tx < x0 - 200 || tx > x1 + 200 || sy < y0 - 200 ||
            sy > y1 + 200)
            continue;
        comp_line(BF(sx), BF(sy), BF(tx), BF(ty), C_GREEN);
    }
    /* shots and beams */
    for (i = 0; i < MAX_PROJ; i++) {
        const Projectile* p = &projs[i];
        const WeaponType* w;
        int px, pz, sx, sy;
        if (!p->alive)
            continue;
        w = &weapons[p->weapon];
        px = p->x >> FIX;
        pz = p->z >> FIX;
        if (px < x0 || px > x1 || pz < y0 || pz > y1)
            continue;
        sx = BF(px);
        sy = BF(ground_screen_y(px, pz) - (p->y >> 8));
        if (w->kind == WK_DGUN) {
            comp_fill(sx - TT_ST(3, 2), sy - TT_ST(3, 2), sx + TT_ST(3, 2), sy + TT_ST(3, 2), C_YELLOW);
            comp_fill(sx - TT_ST(1, 0), sy - TT_ST(1, 0), sx + TT_ST(1, 0), sy + TT_ST(1, 0), C_WHITE);
        } else if (w->kind == WK_ROCKET) {
            int bx = sx - BF((int)(p->vx >> (FIX + 1))), by = sy - BF((int)(p->vz >> (FIX + 1)));
            comp_line(bx, by, sx, sy, C_LGREY);
            comp_fill(sx, sy, sx, sy, C_WHITE);
        } else {
            comp_fill(sx, sy, sx + TT_ST(1, 0), sy + TT_ST(1, 0), C_YELLOW);
        }
    }
    for (i = 0; i < MAX_BEAMS; i++) {
        const Beam* b = &beams[i];
        if (!b->alive)
            continue;
        if (b->x0 < x0 - 400 || b->x0 > x1 + 400 || b->y0 < y0 - 400 || b->y0 > y1 + 400)
            continue;
        comp_line(BF(b->x0), BF(b->y0), BF(b->x1), BF(b->y1), b->colour);
    }
    for (i = 0; i < MAX_FX; i++) {
        const Effect* e = &fx[i];
        if (!e->alive || e->x < x0 || e->x > x1 || e->y < y0 || e->y > y1)
            continue;
        comp_blit(BLIT_SPRITE, anim_frame(e->anim, e->frame), BF(e->x), BF(e->y), 0);
    }
    for (i = 0; i < unit_hi; i++) {
        const Unit* u = &units[i];
        int ux, uy;
        if (!u->alive || !(u->flags & UF_SELECTED))
            continue;
        ux = u->x >> FIX;
        if (ux < x0 || ux > x1) /* off the view across: no need for its height */
            continue;
        uy = unit_draw_y(u);
        if (uy < y0 || uy > y1)
            continue;
        draw_selection(u, BF(ux), BF(uy));
    }
#if TARGET_ST
    flush_selection();
#endif
    /* the building being placed */
    if (mode == M_BUILD && build_type >= 0 && in_view(input_x(), input_y())) {
        int wx, wz, bx, bz, sy, ok;
        const UnitType* t = &unittypes[build_type];
        const int16_t* spr = unit_frame(build_type, 0);
        screen_to_world(input_x(), input_y(), &wx, &wz);
        bx = snap_build_x(build_type, wx);
        bz = snap_build_z(build_type, wz);
        ok = can_build_at(build_type, bx, bz);
        sy = BF(bz - type_ground(build_type, bx, bz) / 2);
        bx = BF(bx);
        comp_blit(BLIT_TINT, spr, bx, sy, ok ? C_GREEN : C_RED);
        comp_rect(bx - BF(t->footx * 8), sy - BF(t->footz * 8), bx + BF(t->footx * 8) - 1,
                  sy + BF(t->footz * 8) - 1, ok ? C_GREEN : C_RED);
    }
    if (drag && (input_buttons() & 1)) {
        int dx = input_x(), dy = input_y();
        if (dx < VIEW_X)
            dx = VIEW_X;
        if (dy < VIEW_Y)
            dy = VIEW_Y;
        /* the box on screen, as battlefield coordinates */
        dx += camx - VIEW_X;
        dy += camy - VIEW_Y;
        {
            int ax = drag_x + camx - VIEW_X, ay = drag_y + camy - VIEW_Y;
            comp_rect(ax < dx ? ax : dx, ay < dy ? ay : dy, ax > dx ? ax : dx, ay > dy ? ay : dy, C_WHITE);
        }
    }
    /* the pause and the mission's end, over the middle of the view */
    if (paused || sim_result) {
        int vx = camx, vy = camy;
        const char* s = paused ? "Esc: resume   Q: quit to menu" : "Click to continue";
        if (paused)
            comp_blit(BLIT_SPRITE, world_sprite(world.title[TITLE_PAUSED]), vx + TT_ST(200, 100), vy + TT_ST(150, 66), 0);
        else
            comp_blit(
                BLIT_SPRITE,
                world_sprite(world.title[sim_result > 0 ? TITLE_VICTORY : TITLE_DEFEAT]),
                vx + TT_ST(190, 95),
                vy + TT_ST(150, 66),
                0
            );
#if TARGET_TT
        comp_text(vx + (paused ? 150 : 180), vy + 190, s, C_WHITE);
#else
        comp_text(vx + (VIEW_W - gfx_text_width(s)) / 2, vy + 92, s, C_WHITE);
#endif
    }
    comp_marks();
}

/* Each mode's pointer over the battlefield; M_NONE's is what it is over */
static const uint8_t mode_cursor[] = {CUR_NORMAL, CUR_MOVE,    CUR_ATTACK, CUR_PATROL,  CUR_GUARD,
                                      CUR_ATTACK, CUR_RECLAIM, CUR_NORMAL, CUR_CAPTURE, CUR_REPAIR};

static void draw_cursor(uint8_t* scr) {
    int c = CUR_NORMAL, x = input_x(), y = input_y();
    const int16_t* spr;
    if (in_view(x, y)) {
        c = mode_cursor[mode];
        if (mode == M_NONE) {
            hover_unit(); /* fills under[] */
            if (under[PLAYER] >= 0)
                c = CUR_SELECT;
            else if (under[ENEMY] >= 0 && selected(SEL_ARMED, 0))
                c = CUR_ATTACK;
            else if (selected(SEL_MOBILE, 0))
                c = CUR_MOVE;
        }
    }
    spr = world_sprite(world.cursor[c]);
    gfx_clip_full();
    gfx_sprite(scr, spr, x, y);
    sprite_box(spr, x, y, &S->cur_x0, &S->cur_y0, &S->cur_x1, &S->cur_y1);
}

/* The interface around the battlefield is drawn once a change into ui, a
 * screen-sized buffer, and each screen copies the parts it lacks. The
 * panels as loaded are kept where they show, to draw on afresh: the side
 * panel's rows of VIEW_X pixels, then the top bar's rows from VIEW_X on,
 * then the bottom bar's. */
static uint8_t* ui;
static uint8_t* keep;
#define SIDE_BYTES (VIEW_X / 2)
#define BAR_BYTES ((SCREEN_W - VIEW_X) / 2)
#define KEEP_SIDE (SCREEN_H * SIDE_BYTES)
#define KEEP_BAR (VIEW_Y * BAR_BYTES)
#define KEEP_BOTTOM ((SCREEN_H - VIEW_Y - VIEW_H) * BAR_BYTES)

static void keep_panels(void) {
    int y;
    for (y = 0; y < SCREEN_H; y++)
        memcpy(keep + y * SIDE_BYTES, ui + y * LINE_BYTES, SIDE_BYTES);
    for (y = 0; y < VIEW_Y; y++)
        memcpy(keep + KEEP_SIDE + y * BAR_BYTES, ui + y * LINE_BYTES + SIDE_BYTES, BAR_BYTES);
    for (y = 0; y < SCREEN_H - VIEW_Y - VIEW_H; y++)
        memcpy(keep + KEEP_SIDE + KEEP_BAR + y * BAR_BYTES, ui + (VIEW_Y + VIEW_H + y) * LINE_BYTES + SIDE_BYTES,
               BAR_BYTES);
}

/* The side panel's rows y0..y1 put back in ui as loaded */
static void restore_side(int y0, int y1) {
    int y;
    for (y = y0; y <= y1; y++)
        memcpy(ui + y * LINE_BYTES, keep + y * SIDE_BYTES, SIDE_BYTES);
}

/* A part of the bars put back in ui as loaded: keep holds the top bar's rows,
 * then the bottom bar's, each from VIEW_X on */
static void restore_bar(int part) {
    int g = bar_box[part].x0 >> 4, n = ((bar_box[part].x1 >> 4) - g + 1) * 8, y;
    for (y = bar_box[part].y0; y <= bar_box[part].y1; y++)
        memcpy(
            ui + y * LINE_BYTES + g * 8,
            keep + KEEP_SIDE + (y < VIEW_Y ? y : y - VIEW_H) * BAR_BYTES + (g - VIEW_X / 16) * 8,
            n
        );
}
static uint32_t ui_side_key, ui_bar_key[NBARS];
static int32_t ui_bar_frame, ui_mini_frame = -100;
static int32_t side_serial, bar_serial[NBARS];

/* Copies to the screen the minimap's rows that changed since it last had them */
static void mini_to_screen(uint8_t* scr) {
    int y = 0, y0;
    while (y < MINI) {
        if (mini_row[y] <= S->mini_serial) {
            y++;
            continue;
        }
        for (y0 = y; y < MINI && mini_row[y] > S->mini_serial; y++)
            ;
        gfx_copy_rect(scr, ui, 0, y0, VIEW_X - 1, y - 1);
    }
    S->mini_serial = mini_serial;
}

/* Takes away last time's pointer: the battlefield under it comes back from
 * the composite with the view; box gets what it covered, for uncover() */
static void erase_cursor(int* box) {
    int x0 = S->cur_x0, y0 = S->cur_y0, x1 = S->cur_x1, y1 = S->cur_y1;
    int r0 = (y0 - VIEW_Y) >> 4, r1 = (y1 - VIEW_Y) >> 4, c0 = (x0 - VIEW_X) >> 4, c1 = (x1 - VIEW_X) >> 4, r, c;
    box[0] = x0;
    box[1] = y0;
    box[2] = x1;
    box[3] = y1;
    if (x1 < x0)
        return;
    for (r = r0 < 0 ? 0 : r0; r <= r1 && r < VIEW_ROWS; r++)
        for (c = c0 < 0 ? 0 : c0; c <= c1 && c < VIEW_COLS; c++)
            S->extra[r][c] = 1;
    S->cur_x1 = S->cur_x0 - 1;
}

/* The interface under last time's pointer, outside the battlefield, back from
 * ui: copies for the batch from ui to scr */
static void uncover(uint8_t* scr, const int* box) {
    int x0 = box[0], y0 = box[1], x1 = box[2], y1 = box[3];
    if (x1 < x0)
        return;
    if (x0 < VIEW_X)
        gfx_copy_rect(scr, ui, x0, y0, x1 < VIEW_X - 1 ? x1 : VIEW_X - 1, y1);
    if (y0 < VIEW_Y)
        gfx_copy_rect(scr, ui, x0, y0, x1, VIEW_Y - 1);
    if (y1 >= VIEW_Y + VIEW_H)
        gfx_copy_rect(scr, ui, x0, VIEW_Y + VIEW_H, x1, y1);
}

uint32_t stage_hz[7];

/* Counts the group rows where two rings differ, leaving out the cells
 * marked in skip, if any; first gets the first, as row * 1000 + column */
static int ring_diff(const uint8_t* a, const uint8_t* b, const uint32_t* skip, int* first) {
    int y, c, n = 0;
    *first = -1;
    for (y = 0; y < RING_H; y++)
        for (c = 0; c < RING_G; c++)
            if (!(skip && (skip[y >> 4] >> c & 1)) &&
                memcmp(a + y * RING_STRIDE + c * 8, b + y * RING_STRIDE + c * 8, 8)) {
                if (*first < 0)
                    *first = y * 1000 + c;
                n++;
            }
    return n;
}

/* Checks: group rows of the composite that differ from the background with
 * the units drawn on it afresh, outside what the last frame drew over them;
 * group rows of the front screen that differ from the view the composite
 * holds; and group rows of the background that differ from the same drawn
 * afresh */
void game_check_layers(void) {
    int y, c, bad_comp = -1, bad_scr = 0, first_c = -1, first_s = -1;
    uint32_t want[VIEW_COLS * 2];
    uint8_t* fresh = sys_alloc_any((int32_t)RING_STRIDE * RING_H);
    if (fresh) {
        uint8_t* kept = comp;
        int i;
        memcpy(fresh, bg, (size_t)RING_STRIDE * RING_H);
        comp = fresh;
        gfx_target(fresh, RING_G * 16, RING_H);
        clipped = 0;
        for (i = 0; i < ndraw; i++) {
            const Drawn* d = &drawn[drawlist[i] & 0xFFFF];
            if (d->spr)
                draw_unit(d);
        }
        clipped = 0;
        comp = kept;
        bad_comp = ring_diff(comp, fresh, trans, &first_c);
        gfx_untarget(fresh);
        sys_free(fresh);
    }
    for (y = 0; y < VIEW_H; y++) {
        const uint8_t* f = sys_front + (VIEW_Y + y) * LINE_BYTES + VIEW_X / 2;
        view_row(want, comp + ring_mod(camy + y, RING_H) * RING_STRIDE, ring_mod(camx >> 4, RING_G), VIEW_COLS);
        for (c = 0; c < VIEW_COLS; c++)
            if (memcmp((const uint8_t*)want + c * 8, f + c * 8, 8)) {
                if (first_s < 0)
                    first_s = y * 1000 + c;
                bad_scr++;
            }
    }
    test_log(
        "check: composite differs from a fresh drawing in %d group rows (first row %d col %d); screen "
        "differs from composite in %d (first row %d col %d)",
        bad_comp,
        first_c / 1000,
        first_c % 1000,
        bad_scr,
        first_s / 1000,
        first_s % 1000
    );
    /* the background as kept, against the same drawn afresh */
    {
        uint8_t* kept = sys_alloc_any((int32_t)RING_STRIDE * RING_H);
        int bad_bg, first_b;
        if (!kept)
            return;
        memcpy(kept, bg, (size_t)RING_STRIDE * RING_H);
        bg_render(ring_g0 * 16, ring_y0, (ring_g0 + RING_G) * 16 - 1, ring_y0 + RING_H - 1);
        bad_bg = ring_diff(kept, bg, 0, &first_b);
        sys_free(kept);
        test_log(
            "check: background differs from a fresh drawing in %d group rows (first row %d col %d)",
            bad_bg,
            first_b / 1000,
            first_b % 1000
        );
    }
}

static void draw_frame(void) {
    uint8_t* scr = sys_back;
    uint32_t t = HZ200, t2, k;
    int i, box[4];
    {
        S = &screens[0];
        for (i = 0; i < NSCREENS; i++)
            if (screens[i].scr == sys_back)
                S = &screens[i];
    }
    if (!S->panel_ok) {
        memcpy(scr, ui, SCREEN_BYTES);
        S->panel_ok = 1;
        S->cam_x = -1;
        S->side_serial = S->mini_serial = -1;
        memset(S->bar_serial, 0xFF, sizeof S->bar_serial);
        S->cur_x1 = S->cur_x0 - 1;
    }
    erase_cursor(box);
    bg_update();
    t2 = HZ200;
    stage_hz[0] += t2 - t;
    t = t2;
    draw_battlefield();
    comp_to_screen(scr);
    t2 = HZ200;
    stage_hz[1] += t2 - t;
    t = t2;
    /* the interface: drawn into ui when it changes, the minimap and bars no more
     * often than every few frames */
    gfx_clip_full();
    if (game_frames - ui_mini_frame >= 6) {
        ui_mini_frame = game_frames;
        if (draw_minimap(ui))
            mini_serial++;
    }
    t2 = HZ200;
    stage_hz[2] += t2 - t;
    t = t2;
    k = side_key();
    if (k != ui_side_key || !side_serial) {
        ui_side_key = k;
        restore_side(MINI, SCREEN_H - 1);
        draw_side_panel(ui);
        side_serial++;
    }
    t2 = HZ200;
    stage_hz[3] += t2 - t;
    t = t2;
    if (game_frames - ui_bar_frame >= 8 || !bar_serial[0]) {
        for (i = 0; i < NBARS; i++) {
            k = bar_key(i);
            if (k != ui_bar_key[i] || !bar_serial[i]) {
                ui_bar_frame = game_frames;
                ui_bar_key[i] = k;
                restore_bar(i);
                draw_bar(ui, i);
                bar_serial[i]++;
            }
        }
    }
    gfx_clip_full();
    /* the parts of ui that changed since this screen had them, and what the
     * pointer covered, as one list */
    gfx_batch(scr, ui);
    uncover(scr, box);
    if (S->mini_serial != mini_serial)
        mini_to_screen(scr);
    if (S->side_serial != side_serial) {
        S->side_serial = side_serial;
        gfx_copy_rect(scr, ui, 0, MINI, VIEW_X - 1, SCREEN_H - 1);
    }
    for (i = 0; i < NBARS; i++)
        if (S->bar_serial[i] != bar_serial[i]) {
            S->bar_serial[i] = bar_serial[i];
            gfx_copy_rect(scr, ui, bar_box[i].x0, bar_box[i].y0, bar_box[i].x1, bar_box[i].y1);
        }
    gfx_batch_end();
    t2 = HZ200;
    stage_hz[4] += t2 - t;
    t = t2;
    draw_cursor(scr);
}

/* ------------------------------------------------------------ input */

static void select_all(void) {
    int i;
    for (i = 0; i < unit_hi; i++)
        if (selectable(&units[i]))
            units[i].flags |= UF_SELECTED;
    selection_changed();
}

/* 1 to leave the mission */
static int handle_keys(void) {
    uint16_t k;
    while ((k = input_key()) != 0) {
        int scan = k >> 8, ch = k & 0xFF, b;
        if (ch >= 'a' && ch <= 'z')
            ch -= 32;
        if (paused) {
            if (scan == 0x01)
                paused = 0;
            else if (ch == 'Q')
                return 1;
            continue;
        }
        if (sim_result)
            return 1;
        switch (scan) {
        case 0x01:
            paused = 1;
            continue; /* Esc */
        case 0x48:
            camy -= BF(64);
            break; /* arrows */
        case 0x50:
            camy += BF(64);
            break;
        case 0x4B:
            camx -= BF(64);
            break;
        case 0x4D:
            camx += BF(64);
            break;
        case 0x62:
            paused = 1;
            continue; /* Help */
        }
        clamp_camera();
        if (ch == 1) {
            select_all();
            continue;
        } /* Ctrl+A */
        for (b = 0; b < NORDER_BUTTONS; b++)
            if (order_buttons[b].key == ch) {
                order_button(b);
                break;
            }
        switch (ch) {
        case 'B':
            page = 0;
            break;
        case 'O':
            page = 1;
            break;
        case 'C': {
            int i = find_commander();
            if (i >= 0) {
                deselect_all();
                units[i].flags |= UF_SELECTED;
                selection_changed();
                centre_on(units[i].x >> FIX, units[i].z >> FIX);
            }
            break;
        }
        case 'X':
            snd_enabled = !snd_enabled;
            break;
        }
    }
    return 0;
}

static int handle_mouse(void) {
    uint8_t b = (uint8_t)input_buttons();
    uint8_t pressed = (uint8_t)(b & ~prev_buttons), released = (uint8_t)(~b & prev_buttons);
    int x = input_x(), y = input_y(), queue = sys_shift() & 1;
    prev_buttons = b;
    if (sim_result) {
        if (pressed)
            return 1;
        return 0;
    }
    if (paused)
        return 0;
    /* scrolling at the screen's edges, EDGE_SPEED pixels a second however
     * fast the frames come: down by the pixel, across a group at a time once
     * the pixels add up to one. */
    {
        static uint32_t then;
        static int32_t part; /* 200ths of a pixel not yet moved */
        static int across;   /* pixels across not yet moved, as a whole group */
        uint32_t now = HZ200, dt = now - then;
        int step, push_x = x <= 1 ? -1 : x >= SCREEN_W - 2, push_y = y <= 1 ? -1 : y >= SCREEN_H - 2;
        then = now;
        if (dt > 20)
            dt = 20; /* the first frame, or one after a wait: no leap */
        part += (int32_t)dt * EDGE_SPEED;
        step = (int)(part / 200);
        part %= 200;
        if (push_x)
            across += push_x * step;
        else
            across = 0;
        while (across >= 16) {
            camx += 16;
            across -= 16;
        }
        while (across <= -16) {
            camx -= 16;
            across += 16;
        }
        camy += push_y * step;
    }
    clamp_camera();
    if (pressed & 1) {
        if (in_view(x, y)) {
            if (mode == M_NONE) {
                drag = 1;
                drag_x = x;
                drag_y = y;
            } else {
                click_battlefield(x, y, queue);
            }
        } else if (x < VIEW_X && y >= MINI) {
            panel_click(x, y, 0);
        }
    }
    /* holding the left button on the minimap moves the view */
    if ((b & 1) && x < VIEW_X && y < MINI && !drag) {
        int wx, wz;
        minimap_to_world(x, y, &wx, &wz);
        centre_on(wx, wz);
    }
    if (released & 1) {
        if (drag) {
            int dx = x - drag_x, dy = y - drag_y;
            drag = 0;
            if (dx > 4 || dx < -4 || dy > 4 || dy < -4)
                box_select(drag_x, drag_y, x, y, queue);
            else
                click_battlefield(drag_x, drag_y, queue);
        }
    }
    if (pressed & 2) {
        if (x < VIEW_X && y >= MINI)
            panel_click(x, y, 1);
        else if (x < VIEW_X && y < MINI && selected(SEL_ALL, 0)) {
            int wx, wz;
            minimap_to_world(x, y, &wx, &wz);
            order_selected_move(wx, wz, O_MOVE, queue);
        } else if (mode != M_NONE)
            mode = M_NONE;
        else {
            deselect_all();
            selection_changed();
        }
    }
    return 0;
}

/* ------------------------------------------------------------ the mission */

/* What a mission keeps back from the sprites, for its other needs, of
 * TT-RAM and of ST-RAM: on the ST nothing in a mission allocates, but TOS
 * may want some */
#define SPR_RESERVE_TT (48 * 1024L)
#define SPR_RESERVE_ST TT_ST(160 * 1024L, 32 * 1024L)
#define SPR_MIN (128 * 1024L)
#define SPR_MAX (1536 * 1024L)

static const char* run_error;

const char* game_error(void) {
    return run_error;
}

/* Everything a mission needs beside its file: the screen's buffers, its
 * world's colours and panels, the sim's and the explored map's arrays, and
 * what is left for the units' sprites */
static int mission_start(int difficulty) {
    int32_t tt, st, room;
    int i;
    if (!bg) {
        bg = sys_alloc_any((int32_t)RING_STRIDE * RING_H);
        comp = sys_alloc_any((int32_t)RING_STRIDE * RING_H);
        ui = sys_alloc_any(SCREEN_BYTES);
        mini = sys_alloc_any(MINI / 16 * 8 * MINI);
        keep = sys_alloc_any(KEEP_SIDE + KEEP_BAR + KEEP_BOTTOM);
        if (bg && comp && ui) {
            gfx_target(bg, RING_G * 16, RING_H);
            gfx_target(comp, RING_G * 16, RING_H);
            gfx_target(ui, SCREEN_W, SCREEN_H);
        }
    }
    if (!bg || !comp || !ui || !mini || !keep) {
        run_error = "needs more free RAM for the battlefield";
        return 0;
    }
    /* the minimap's rows as wide as this map's */
    gfx_target((uint8_t*)mini, mission.mw, mission.mh);
    gfx_tileset(mission.tiles, mission.ntiles);
    if (!load_world(mission.world) || !load_panel(mission.world, mission.side, ui)) {
        run_error = data_error();
        return 0;
    }
    keep_panels();
    if (!sim_start(difficulty) || !ex_alloc()) {
        run_error = "needs more free RAM for this mission's map";
        return 0;
    }
    /* the larger of what TT-RAM and ST-RAM leave */
    tt = sys_largest(1) - SPR_RESERVE_TT;
    st = sys_largest(0) - SPR_RESERVE_ST;
    room = tt > st ? tt : st;
#if TARGET_ST
    test_log("free memory for the sprites: %ld", (long)st + SPR_RESERVE_ST);
#endif
    if (room > SPR_MAX)
        room = SPR_MAX;
    if (room < SPR_MIN || !spr_open(mission.world, room)) {
        run_error = room < SPR_MIN ? "needs more free RAM for the units" : "can't read the units' sprites";
        return 0;
    }
    for (i = 0; i < mission.nneed; i++)
        spr_load(mission.need[i]);
#if TARGET_ST
    /* the placed units' sounds too, so that they are not read in a battle */
    for (i = 0; i < mission.nneed; i++)
        spr_type_sounds(mission.need[i]);
#endif
    return 1;
}

static void mission_end(void) {
    spr_close();
    ex_free();
    sim_stop();
}

/* A tick of the simulation, and what the player's units explore in it */
static void tick(void) {
    uint32_t t0 = HZ200;
    sim_tick();
    explore();
    game_ticks_run++;
    if (HZ200 - t0 > game_worst_sim_hz && game_frames >= 5)
        game_worst_sim_hz = HZ200 - t0;
}

int game_run(int difficulty) {
    uint32_t last, acc = 0;
    int i, result = 0;
    mapw = BF(mission.w * 16);
    maph = BF(mission.h * 16);
    if (!mission_start(difficulty)) {
        mission_end();
        return GAME_FAILED;
    }
    mode = M_NONE;
    page = 1;
    build_page = 0;
    paused = 0;
    drag = 0;
    prev_buttons = (uint8_t)input_buttons();
    minimap_ox = ((MINI - mission.mw) / 2) & ~15;
    minimap_oy = (MINI - mission.mh) / 2;
    test_log("map %dx%d, minimap %dx%d at %d,%d", mapw, maph, mission.mw, mission.mh, minimap_ox, minimap_oy);
    memset(ex_x, 0xFF, sizeof ex_x);
    ex_roster = sim_roster - 1; /* make the list of units that explore */
    fog_t0 = ex_h + 1;
    fog_t1 = -1;
    explore(); /* what the units see from the start; the first frame draws it all */
    game_frames = 0;
    game_draw_hz = game_sim_hz = game_worst_draw_hz = game_worst_sim_hz = 0;
    game_ticks_run = 0;
    /* start looking at the Commander, or else the first of the player's units */
    {
        int first = find_commander();
        for (i = 0; first < 0 && i < unit_hi; i++)
            if (units[i].alive && units[i].owner == PLAYER)
                first = i;
        if (first >= 0)
            centre_on(units[first].x >> FIX, units[first].z >> FIX);
    }
    gfx_set_font(common.font);
    sys_set_palette(world.palette);
    mini_start();
    side_serial = mini_serial = 0;
    memset(bar_serial, 0, sizeof bar_serial);
    ui_mini_frame = -100;
    memset(screens, 0, sizeof screens);
    for (i = 0; i < NSCREENS; i++)
        screens[i].scr = sys_screens[i];
    /* the rings hold nothing yet: the first frame draws them whole */
    bg_version = -1;
    nfeat_order = 0;
    memset(in_order, 0, sizeof in_order);
    following = 0;
    ring_g0 = -100000;
    ring_y0 = 0;
    set_pieces();
    mark_cur = 0;
    memset(marks, 0, sizeof marks);
    memset(dirty, 0, sizeof dirty);
    memset(trans, 0, sizeof trans);
    memset(drawn, 0, sizeof drawn);
    drawn_hi = ndraw = 0;
    last = HZ200;
    for (;;) {
        uint32_t now, t0;
        int ticks = 0;
        if (test_hooks.next && test_hooks.next() < 0)
            break;
        if (following)
            follow_pointer();
        if (handle_keys() || handle_mouse()) {
            result = sim_result;
            break;
        }
        view_x0 = WORLD(camx);
        view_y0 = WORLD(camy);
        view_x1 = WORLD(camx + VIEW_W);
        view_y1 = WORLD(camy + VIEW_H);
        now = HZ200;
        t0 = now;
        if (game_fast) {
            if (!paused && !sim_result)
                tick();
        } else {
            /* 15 ticks a second: 40/3 of the 200 Hz clock a tick */
            acc += (now - last) * 3;
            last = now;
            if (acc > 40 * 3)
                acc = 40 * 3; /* the machine is behind: let the game slow down */
            while (acc >= 40 && ticks < 3) {
                acc -= 40;
                if (!paused && !sim_result)
                    tick();
                ticks++;
            }
        }
        game_sim_hz += HZ200 - t0;
        t0 = HZ200;
        spr_frame();
        snd_music(sim_tick_count - sim_last_fight < TICKS * 5);
        snd_update();
        draw_frame();
        game_draw_hz += HZ200 - t0;
        if (HZ200 - t0 > game_worst_draw_hz && game_frames >= 5)
            game_worst_draw_hz = HZ200 - t0;
        sys_flip();
        game_frames++;
    }
    snd_silence();
    mission_end();
    return result;
}
