/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * AnnihilaTTion and Total NihiliST: Total Annihilation in TT medium
 * resolution, the demo's three Arm missions or the full game's two
 * campaigns as the data beside it holds, or the demo's missions in the
 * ST's low resolution. The title menu, the campaigns' menus, the
 * briefings, and the scripted test driver (OATEST.TXT beside the data)
 * that automated checks use.
 */
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <mint/osbind.h>
#include "sys.h"
#include "gfx.h"
#include "data.h"
#include "sim.h"
#include "snd.h"
#include "game.h"
#include "sprites.h"
#include "film.h"

static const char* difficulty_names[3] = {"Easy", "Medium", "Hard"};

/* How far the player has got in each campaign: the missions open to play,
 * kept in PROGRESS.DAT */
static uint8_t progress[MAX_CAMPAIGNS];

static const char* game_names[GAME_BT + 1] = {"TOTAL ANNIHILATION", "THE CORE CONTINGENCY", "BATTLE TACTICS"};

/* A campaign's name for its screens: an expansion's with the expansion's */
static const char* campaign_title(int c) {
    static char s[64];
    if (campaigns[c].game == GAME_TA)
        return campaigns[c].name;
    sprintf(s, "%s: %s", game_names[campaigns[c].game], campaigns[c].name);
    return s;
}

static void load_progress(void) {
    long fh = data_open("PROGRESS.DAT");
    int i;
    memset(progress, 1, sizeof progress);
    if (fh >= 0) {
        (void)Fread((short)fh, sizeof progress, progress);
        (void)Fclose((short)fh);
    }
    for (i = 0; i < (int)sizeof progress; i++)
        if (!progress[i])
            progress[i] = 1;
}

static void save_progress(void) {
    long fh = data_create("PROGRESS.DAT");
    if (fh >= 0) {
        (void)Fwrite((short)fh, sizeof progress, progress);
        (void)Fclose((short)fh);
    }
}

/* The campaign a mission is in */
static int campaign_of(int m) {
    int c;
    for (c = 0; c < ncampaigns; c++)
        if (m >= campaigns[c].first && m < campaigns[c].first + campaigns[c].count)
            return c;
    return 0;
}

/* What skips a film: a key or a click; in a test, its frames running out */
static int film_frames_left = -1;
static uint8_t film_buttons;

static int film_skip(int shown) {
    uint8_t b = mouse_buttons, pressed = (uint8_t)(b & ~film_buttons);
    if (film_frames_left >= 0)
        return shown >= film_frames_left;
    film_buttons = b;
    return sys_key() != 0 || (pressed & 3);
}

/* Plays a film when the data has it; 1 when it played */
static int film(int n) {
    int k;
    film_buttons = mouse_buttons;
    k = film_play(n, film_skip);
    return k >= 0;
}

/* The side the player takes in a skirmish: 0 Arm, 1 Core */
static int skirmish_side;

/* Readies a loaded mission: a skirmish's computer builds its base, and the
 * player playing Core takes the second start, the computer the first */
static void prepare_mission(int m) {
    int i, j;
    if (campaigns[campaign_of(m)].side != 2)
        return;
    mission.skirmish = 1;
    if (!skirmish_side)
        return;
    mission.side = 1;
    for (i = 0; i < mission.nschema; i++)
        for (j = 0; j < mission.schema[i].nunits; j++)
            mission.schema[i].units[j].player ^= 1;
}

/* The demo: one campaign of a few missions, chosen on its own screen */
static int is_demo(void) {
    return ncampaigns == 1 && campaigns[0].count <= 3;
}
/* ------------------------------------------------------------ the test driver */

static char* test_text;
static char* test_cur;
static int test_wait;
static int test_mission = -1, test_difficulty = 1;
static char test_mission_name[16]; /* named in the header, found once GAME.DAT is read */
static long logfh = -1;
static int test_quit;

void test_log(const char* fmt, ...) {
    char buf[256];
    va_list ap;
    if (logfh < 0)
        return;
    va_start(ap, fmt);
    vsprintf(buf, fmt, ap);
    va_end(ap);
    strcat(buf, "\r\n");
    (void)Fwrite((short)logfh, (long)strlen(buf), buf);
}

void test_screenshot(const char* name) {
    char fn[32];
    long fh;
    sprintf(fn, "%s.RAW", name);
    fh = Fcreate(fn, 0);
    if (fh < 0)
        return;
    {
        uint16_t pal[16];
        sys_get_palette(pal);
        (void)Fwrite((short)fh, 32, pal);
    }
    (void)Fwrite((short)fh, SCREEN_BYTES, sys_front);
    (void)Fclose((short)fh);
}

static int next_line(char* line, int n) {
    int i = 0;
    if (!test_cur || !*test_cur)
        return 0;
    while (*test_cur && *test_cur != '\n' && i < n - 1) {
        if (*test_cur != '\r')
            line[i++] = *test_cur;
        test_cur++;
    }
    if (*test_cur == '\n')
        test_cur++;
    line[i] = 0;
    return 1;
}

static void log_stats(const char* what) {
    test_log(
        "stages ms: bg %ld field %ld (restore %ld, units %ld) minimap %ld side %ld bars %ld",
        (long)stage_hz[0] * 5,
        (long)stage_hz[1] * 5,
        (long)stage_hz[5] * 5,
        (long)stage_hz[6] * 5,
        (long)stage_hz[2] * 5,
        (long)stage_hz[3] * 5,
        (long)stage_hz[4] * 5
    );
    test_log(
        "%s frames %ld ticks %ld draw %ld ms sim %ld ms (ms/frame draw %ld sim %ld) units %d",
        what,
        (long)game_frames,
        (long)game_ticks_run,
        (long)game_draw_hz * 5,
        (long)game_sim_hz * 5,
        game_frames ? (long)game_draw_hz * 5 / game_frames : 0L,
        game_frames ? (long)game_sim_hz * 5 / game_frames : 0L,
        players[0].units + players[1].units
    );
    test_log("%s worst: draw %ld ms a frame, sim %ld ms a tick", what, (long)game_worst_draw_hz * 5, (long)game_worst_sim_hz * 5);
}

#if TARGET_TT
/* How fast the disk reads a data file: a megabyte at a time from further
 * into it each time, so that no cache holds it, in reads of 8, 32 and 64 KB,
 * into ST-RAM, into TT-RAM, and into TT-RAM as the game reads
 * (data_read()), and which way data_read() chose */
static void test_disk(const char* name) {
    static const long reads[3] = {8192, 32768, 65536};
    static const char* const into[4] = {"ST-RAM", "TT-RAM", "TT-RAM by data_read()", "ST-RAM again"};
    long fh = data_open(name), ofs = 0;
    uint8_t *st, *tt;
    uint32_t t0;
    int m, r;
    if (fh < 0) {
        test_log("disk: can't open %s", name);
        return;
    }
    /* the last set reads into ST-RAM again, further into the file, to show
     * whether the place in the file matters */
    for (m = 0; m < 4; m++) {
        uint8_t* buf = (uint8_t*)Mxalloc(65536, m == 1 || m == 2);
        if ((long)buf <= 0) {
            test_log("disk: no room in %s", into[m]);
            continue;
        }
        for (r = 0; r < (m == 3 ? 1 : 3); r++) {
            long got = 0, n;
            uint32_t t;
            t0 = HZ200;
            (void)Fseek(ofs, (short)fh, 0);
            while (got < 1024L * 1024 &&
                   (n = m == 2 ? data_read(fh, reads[r], buf) : Fread((short)fh, reads[r], buf)) > 0)
                got += n;
            t = (HZ200 - t0) * 5;
            ofs += got;
            test_log(
                "disk: %s into %s in reads of %ld KB: %ld KB in %ld ms, %ld KB/s",
                name,
                into[m],
                reads[r] / 1024,
                got / 1024,
                (long)t,
                t ? got / 1024 * 1000 / (long)t : 0L
            );
        }
        (void)Mfree(buf);
    }
    (void)Fclose((short)fh);
    /* what data_read() adds to a read into TT-RAM: its copy alone */
    st = sys_alloc_st(8192);
    tt = (uint8_t*)Mxalloc(65536, 1);
    if (st && (long)tt > 0) {
        t0 = HZ200;
        for (r = 0; r < 128; r++)
            memcpy(tt + (r & 7) * 8192L, st, 8192);
        test_log("disk: copying 1024 KB from ST-RAM to TT-RAM, 8 KB at a time: %ld ms", (long)(HZ200 - t0) * 5);
    }
    if ((long)tt > 0)
        (void)Mfree(tt);
    sys_free(st);
    {
        static const char* const way[3] = {"is still trying both ways", "reads through ST-RAM", "reads straight"};
        long ms[2];
        int w = data_read_way(ms);
        test_log(
            "disk: data_read() %s into TT-RAM: 512 KB through ST-RAM in %ld ms, straight in %ld ms", way[w + 1], ms[0], ms[1]
        );
    }
}

#endif
/* One frame of the script: runs commands until a wait */
static int test_next(void) {
    char line[128];
    if (test_wait > 0) {
        test_wait--;
        return 0;
    }
    while (next_line(line, sizeof line)) {
        int a = 0, b = 0, c = 0;
        char word[32];
        if (sscanf(line, "%31s", word) != 1 || word[0] == '#')
            continue;
        if (!strcmp(word, "wait")) {
            sscanf(line + 4, "%d", &a);
            test_wait = a - 1;
            return 0;
        } else if (!strcmp(word, "shot")) {
            sscanf(line + 4, "%31s", word);
            test_screenshot(word);
            test_log(
                "shot %s at frame %ld tick %ld", word, (long)game_frames, (long)sim_tick_count
            );
        } else if (!strcmp(word, "mouse")) {
            sscanf(line + 5, "%d %d %d", &a, &b, &c);
            test_mouse(a, b, c);
        } else if (!strcmp(word, "key")) {
            sscanf(line + 3, "%x %x", (unsigned*)&a, (unsigned*)&b);
            test_key((uint16_t)(a << 8 | b));
        } else if (!strcmp(word, "say")) {
            test_log("%s", line + 4);
        } else if (!strcmp(word, "stats")) {
            log_stats("stats");
        } else if (!strcmp(word, "fast")) {
            game_fast = 1;
        } else if (!strcmp(word, "slow")) {
            game_fast = 0;
        } else if (!strcmp(word, "end")) {
            log_stats("end");
            test_log("result %d", sim_result);
            return -1;
        } else if (!strcmp(word, "quit")) {
            test_quit = 1;
            return -1;
        } else if (!strcmp(word, "units")) {
            int i;
            for (i = 0; i < unit_hi; i++)
                if (units[i].alive)
                    test_log(
                        "unit %d %s owner %d at %ld,%ld hp %ld orders %d kind %d",
                        i,
                        unittypes[units[i].type].name,
                        units[i].owner,
                        (long)(units[i].x >> FIX),
                        (long)(units[i].z >> FIX),
                        (long)units[i].hp,
                        units[i].norders,
                        units[i].norders ? units[i].order[0].kind : 0
                    );
        } else if (!strcmp(word, "debug")) {
            Unit* u;
            sscanf(line + 5, "%d", &a);
            u = &units[a];
            test_log(
                "debug %d %s alive %d at %ld,%ld goal %d,%d has %d want %d path %d/%d stuck %d "
                "repaths %d speed %d heading %u",
                a,
                unittypes[u->type].name,
                u->alive,
                (long)(u->x >> FIX),
                (long)(u->z >> FIX),
                u->goalx,
                u->goalz,
                u->has_goal,
                u->want_path,
                u->pathi,
                u->npath,
                u->stuck,
                u->repaths,
                u->speed,
                u->heading
            );
            {
                int k;
                for (k = 0; k < u->npath; k++)
                    test_log("  path %d: cell %u", k, u->path[k]);
            }
        } else if (!strcmp(word, "kill")) {
            char nm[16];
            int i, n = 0;
            sscanf(line + 4, "%15s", nm);
            for (i = 0; i < unit_hi; i++)
                if (units[i].alive && units[i].owner == ENEMY &&
                    !strcmp(unittypes[units[i].type].name, nm)) {
                    sim_kill(i);
                    n++;
                }
            test_log("killed %d %s", n, nm);
        } else if (!strcmp(word, "killall")) {
            int i, n = 0;
            for (i = 0; i < unit_hi; i++)
                if (units[i].alive && units[i].owner == ENEMY) {
                    sim_kill(i);
                    n++;
                }
            test_log("killed %d", n);
        } else if (!strcmp(word, "give") || !strcmp(word, "spawn")) {
            char nm[16];
            int i, t = -1;
            a = b = c = 0;
            sscanf(line + strlen(word), "%15s %d %d %d", nm, &a, &b, &c);
            for (i = 0; i < nunittypes; i++)
                if (!strcmp(unittypes[i].name, nm))
                    t = i;
            if (word[0] == 'g') {
                for (i = 0; i < unit_hi; i++)
                    if (units[i].alive && units[i].owner == ENEMY && units[i].type == t) {
                        sim_capture(i, PLAYER);
                        break;
                    }
                test_log("gave %s: unit %d", nm, i < unit_hi ? i : -1);
            } else {
                test_log("spawned %s: unit %d", nm, t >= 0 ? sim_spawn(t, c ? ENEMY : PLAYER, a, b) : -1);
            }
        } else if (!strcmp(word, "move") || !strcmp(word, "attack") || !strcmp(word, "capture")) {
            sscanf(line + strlen(word), "%d %d %d", &a, &b, &c);
            if (a >= 0 && a < unit_hi && units[a].alive) {
                if (word[0] == 'm') {
                    order_at(&units[a], O_MOVE, b, c, 0);
                } else {
                    order_on(&units[a], word[0] == 'a' ? O_ATTACK : O_CAPTURE, b, 0);
                }
            }
        } else if (!strcmp(word, "teleport")) {
            sscanf(line + 8, "%d %d %d", &a, &b, &c);
            units[a].x = (int32_t)b << FIX;
            units[a].z = (int32_t)c << FIX;
            order_stop(&units[a]);
        } else if (!strcmp(word, "feat")) {
            game_list_features();
        } else if (!strcmp(word, "result")) {
            test_log("result now %d", sim_result);
        } else if (!strcmp(word, "check")) {
            game_check_layers();
        } else if (!strcmp(word, "proj")) {
            int i, n = 0, nb = 0;
            for (i = 0; i < MAX_PROJ; i++)
                if (projs[i].alive) {
                    if (n++ < 12)
                        test_log(
                            "proj %d weapon %s owner %d at %ld,%ld ticks %d",
                            i,
                            weapons[projs[i].weapon].name,
                            projs[i].owner,
                            (long)(projs[i].x >> FIX),
                            (long)(projs[i].z >> FIX),
                            projs[i].ticks
                        );
                }
            for (i = 0; i < MAX_BEAMS; i++)
                nb += beams[i].alive;
            test_log("projectiles %d beams %d", n, nb);
        } else if (!strcmp(word, "camera")) {
            sscanf(line + 6, "%d %d", &a, &b);
            game_camera(a, b);
        } else if (!strcmp(word, "follow")) {
            game_follow(sscanf(line + 6, "%d", &a) == 1 ? a : 1);
        } else if (!strcmp(word, "explore")) {
            game_explore_all();
        } else if (!strcmp(word, "explored")) {
            game_log_explored();
#if TARGET_TT
        } else if (!strcmp(word, "disk")) {
            sscanf(line + 4, "%31s", word);
            test_disk(word);
#endif
        } else if (!strcmp(word, "film")) {
            uint32_t t0 = HZ200;
            int k;
            a = 0;
            b = -1;
            sscanf(line + 4, "%d %d", &a, &b);
            film_frames_left = b;
            k = film_play(a, film_skip);
            film_frames_left = -1;
            test_log(
                "film %d: %d frames in %ld ms, read ahead into %ld KB, reading %ld ms, drawing %ld ms, "
                "%d late by up to %ld ms",
                a,
                k,
                (long)(HZ200 - t0) * 5,
                film_stats.ring_kb,
                film_stats.read_ms,
                film_stats.draw_ms,
                film_stats.late,
                film_stats.late_ms
            );
        } else if (!strcmp(word, "sprites")) {
            int32_t used, size;
            int n = spr_stats(&used, &size);
            test_log("sprites: %d types held, %ld of %ld bytes", n, (long)used, (long)size);
        } else if (!strcmp(word, "res")) {
            for (a = 0; a < 2; a++)
                test_log(
                    "%s metal %ld/%ld (+%ld) energy %ld/%ld (+%ld) units %d kills %d losses %d",
                    a ? "core" : "player",
                    (long)(players[a].metal >> 8),
                    (long)players[a].mstore,
                    (long)players[a].mincome,
                    (long)(players[a].energy >> 8),
                    (long)players[a].estore,
                    (long)players[a].eincome,
                    players[a].units,
                    players[a].kills,
                    players[a].losses
                );
        }
    }
    test_log("script ran out");
    test_quit = 1;
    return -1;
}

/* Reads the test script, OATEST.TXT, and starts its log, OALOG.TXT, both
 * beside the program: before load_game() moves on to the data's folder */
static int load_test(void) {
    char line[128];
    test_text = load_text("OATEST.TXT");
    if (!test_text)
        return 0;
    test_cur = test_text;
    logfh = Fcreate("OALOG.TXT", 0);
    /* the header: the mission to start, by number (1 on) or by its file's name */
    while (next_line(line, sizeof line)) {
        if (!strncmp(line, "mission", 7)) {
            char which[16], side[8] = "";
            if (sscanf(line + 7, "%15s %d %7s", which, &test_difficulty, side) >= 1) {
                skirmish_side = !strcmp(side, "core");
                if (which[0] >= '0' && which[0] <= '9')
                    test_mission = atoi(which);
                else
                    strcpy(test_mission_name, which);
            }
            break;
        }
        if (!strncmp(line, "menu", 4))
            break;
    }
    test_hooks.next = test_next;
    return 1;
}

/* ------------------------------------------------------------ screens */

typedef struct {
    int x0, y0, x1, y1;
} Slot;

/* A place in TA's own menu pictures, 640x480, which the converter brings to
 * the ST's 320x200: x halved, y five twelfths */
#define SLOT(x0, y0, x1, y1) {TT_ST(x0, (x0) / 2), TT_ST(y0, ((y0) * 5 + 6) / 12), \
                              TT_ST(x1, (x1) / 2), TT_ST(y1, ((y1) * 5 + 6) / 12)}

/* The button slots in TA's own menu pictures */
static const Slot title_slots[4] = {
    SLOT(139, 393, 235, 412), SLOT(409, 393, 505, 412), SLOT(139, 430, 235, 449), SLOT(408, 430, 505, 449)
};
static const Slot single_slots[5] = {
    SLOT(447, 136, 567, 155), SLOT(447, 178, 568, 197), SLOT(446, 220, 568, 239),
    SLOT(447, 262, 568, 281), SLOT(447, 346, 568, 365)
};

/* The bottom row's buttons, under a box of text */
static const Slot start_slot = SLOT(120, 424, 280, 452), back_slot = SLOT(360, 424, 520, 452);

/* The slot that turns to the next page of a list or a briefing, at the top
 * right of its box */
static const Slot more_slot = {TT_ST(500, 250), TT_ST(48, 17), TT_ST(590, 296), TT_ST(64, 26)};

static void show_picture(uint8_t* pic, uint8_t* dst) {
    memcpy(dst, pic + 32, SCREEN_BYTES);
}

/* The pointer: a white row and a black pixel after it, ARROW_H rows down,
 * and a black row under them, as two lists of runs */
#define ARROW_H TT_ST(12, 8)
static void draw_arrow(uint8_t* scr, int x, int y) {
    gfx_span white[ARROW_H], black[ARROW_H + 1];
    int i;
    gfx_clip_full();
    for (i = 0; i < ARROW_H; i++) {
        white[i].x = (int16_t)x;
        white[i].y = black[i].y = (int16_t)(y + i);
        white[i].len = (int16_t)(i / 2 + TT_ST(2, 1));
        black[i].x = (int16_t)(x + i / 2 + TT_ST(2, 1));
        black[i].len = 1;
    }
    black[ARROW_H].x = (int16_t)x;
    black[ARROW_H].y = (int16_t)(y + ARROW_H);
    black[ARROW_H].len = TT_ST(8, 6);
    gfx_hspans(scr, white, ARROW_H, C_WHITE);
    gfx_hspans(scr, black, ARROW_H + 1, C_BLACK);
}

static void text_centre(uint8_t* scr, int y, const char* s, int colour) {
    gfx_text(scr, (SCREEN_W - gfx_text_width(s)) / 2, y, s, colour);
}

/* A screen of text: its picture, or black, and a box framed in grey with a title */
static void boxed_screen(uint8_t* pic, const char* title) {
    if (pic)
        show_picture(pic, sys_back);
    else
        memset(sys_back, 0, SCREEN_BYTES);
    gfx_clip_full();
    gfx_fill(sys_back, TT_ST(40, 16), TT_ST(40, 14), TT_ST(600, 303), TT_ST(410, 171), C_BLACK);
    gfx_rect(sys_back, TT_ST(40, 16), TT_ST(40, 14), TT_ST(600, 303), TT_ST(410, 171), C_GREY);
    gfx_text(sys_back, TT_ST(60, 24), TT_ST(52, 19), title, C_WHITE);
}

#if TARGET_ST
/* A slot as drawn: as wide as its text and a little more, if that is wider */
static Slot slot_for(const Slot* sl, const char* s) {
    Slot r = *sl;
    int more = gfx_text_width(s) + 6 - (sl->x1 - sl->x0 + 1);
    if (more > 0) {
        r.x0 -= more / 2;
        r.x1 += more - more / 2;
    }
    return r;
}
#endif

/* Whether a point is in a slot, or within margin pixels of it */
static int in_slot(const Slot* sl, int x, int y, int margin) {
    return x >= sl->x0 - margin && x <= sl->x1 + margin && y >= sl->y0 - margin && y <= sl->y1 + margin;
}

/* A button in a slot; framed means a grey frame when the pointer is not on it */
static void draw_slot(uint8_t* scr, const Slot* sl, const char* s, int hover, int framed) {
    gfx_fill(scr, sl->x0, sl->y0, sl->x1, sl->y1, C_BLACK);
    if (hover || framed)
        gfx_rect(scr, sl->x0, sl->y0, sl->x1, sl->y1, hover ? C_YELLOW : C_GREY);
    gfx_text(
        scr,
#if TARGET_TT
        (sl->x0 + sl->x1 - gfx_text_width(s)) / 2,
        sl->y0 + (sl->y1 - sl->y0 - 11) / 2, /* a 12-pixel line, centred */
#else
        (sl->x0 + sl->x1 + 1 - gfx_text_width(s)) / 2 + 1,
        sl->y0 + (sl->y1 - sl->y0 + 3 - gfx_line_height()) / 2,
#endif
        s,
        hover && !framed ? C_WHITE : C_YELLOW
    );
}

/* A frame of input for a menu: the pointer, and 1 when the left button went down */
static int menu_input(int* x, int* y, uint8_t* prev, uint16_t* key) {
    uint8_t b;
    int pressed;
    if (test_hooks.next && test_hooks.next() < 0)
        test_quit = 1;
    snd_update();
    *x = input_x();
    *y = input_y();
    b = (uint8_t)input_buttons();
    pressed = (b & ~*prev) & 1;
    *prev = b;
    *key = input_key();
    return pressed;
}

/* How to play: a page on the TT, two on the ST */
#define HELP_SILO " (and a silo's missile)"
#define HELP_FILMS " On the title, I shows the introduction and C the credits."
#define HELP_1                                                                                     \
    "&YCOMMANDS&W\n"                                                                               \
    "Left click a unit to select it, or drag a box around several. Shift adds to the selection. " \
    "With units selected, left click the ground to move, an enemy to attack, a wreck or tree "    \
    "to reclaim it. Right click cancels an order button, or clears the selection.\n\n"            \
    "&YSIDE PANEL&W\n"                                                                             \
    "BUILD shows what the selected builder can make: click a picture, then a place on the map. "  \
    "For a factory, left click adds one to its queue (shift: five) and right click takes one "    \
    "away. ORDERS holds Move, Attack, Stop, Patrol, Guard, D-Gun" HELP_SILO ", Reclaim, Capture " \
    "and Repair. Click the minimap to look somewhere; right click it to send the selection there."
#define HELP_2                                                                                     \
    "&YKEYS&W\n"                                                                                   \
    "M move, A attack, S stop, P patrol, G guard, D D-gun, R reclaim, T capture, E repair, "      \
    "B build menu, O orders, C find the Commander, Ctrl+A select every unit, arrows or the "      \
    "screen edges scroll, Esc pauses (Q in the pause quits the mission), X turns sound off "      \
    "and on." HELP_FILMS "\n\n"                                                                    \
    "&YRESOURCES&W\n"                                                                              \
    "Metal comes from extractors on metal deposits and from reclaiming wrecks; energy from "      \
    "solar collectors, wind generators and trees. Building spends both as it goes: when "         \
    "either runs out, building waits."
static void help_screen(void) {
#if TARGET_TT
    static const char* const pages[] = {HELP_1 "\n\n" HELP_2};
#else
    static const char* const pages[] = {HELP_1, HELP_2};
#endif
    uint16_t pal[16], k;
    /* on the TT over the Arm briefing's picture */
    uint8_t* pic = TT_ST(load_picture("BRIEFARM.IMG", pal), 0);
    uint8_t prev = (uint8_t)input_buttons();
    int x, y, page = 0, npages = (int)(sizeof pages / sizeof pages[0]);
    if (pic)
        sys_set_palette(pal);
    while (page < npages) {
#if TARGET_TT
        boxed_screen(pic, "HOW TO PLAY");
        gfx_text_box(sys_back, 60, 76, 520, pages[page], C_SILVER);
        gfx_text(sys_back, 200, 428, "Click or press a key to go back", C_YELLOW);
#else
        boxed_screen(pic, page ? "HOW TO PLAY (2/2)" : "HOW TO PLAY (1/2)");
        gfx_text_box(sys_back, 24, 32, 272, pages[page], C_SILVER);
        text_centre(sys_back, 178, page ? "Click or press a key to go back" : "Click or press a key for more", C_YELLOW);
#endif
        draw_arrow(sys_back, input_x(), input_y());
        sys_flip();
        if (menu_input(&x, &y, &prev, &k) || k)
            page++;
        if ((k >> 8) == 1 || test_quit)
            break;
    }
    sys_free(pic);
}

/* The title: 0 single player, -1 exit */
static int title_screen(uint8_t* pic, const uint16_t* pal) {
    uint8_t prev = (uint8_t)input_buttons();
    sys_set_palette(pal);
    for (;;) {
        uint16_t k;
        int i, x, y, hover = -1, click;
        static const char* labels[4] = {"SINGLE PLAYER", "HOW TO PLAY", "SOUND", "EXIT"};
        click = menu_input(&x, &y, &prev, &k);
        if (test_quit)
            return -1;
        show_picture(pic, sys_back);
        gfx_clip_full();
        for (i = 0; i < 4; i++) {
            char s[24];
            Slot sl = title_slots[i];
            if (i == 2)
                sprintf(s, "SOUND %s", snd_enabled ? "ON" : "OFF");
            else
                strcpy(s, labels[i]);
#if TARGET_ST
            sl = slot_for(&sl, s); /* the ST's slots are narrower than some words */
#endif
            if (in_slot(&sl, x, y, TT_ST(2, 1)))
                hover = i;
            draw_slot(sys_back, &sl, s, hover == i, 0);
        }
        text_centre(sys_back, TT_ST(462, 192),
                    GAME_NAME " - neilrackett.com/atarist", C_GREY);
        draw_arrow(sys_back, x, y);
        sys_flip();
        if ((k & 0xFF) == 13 || (k & 0xFF) == ' ')
            return 0;
        if ((k >> 8) == 1 || (k & 0xDF) == 'Q')
            return -1;
        /* the films, where the data has them: I the introduction, C the credits */
        if ((k & 0xDF) == 'I' || (k & 0xDF) == 'C') {
            if (film((k & 0xDF) == 'I' ? FILM_INTRO : FILM_CREDITS))
                sys_set_palette(pal);
            prev = (uint8_t)input_buttons();
        }
        if (click && hover >= 0) {
            snd_play(SND_BUTTON, 1);
            if (hover == 0)
                return 0;
            if (hover == 1) {
                help_screen();
                sys_set_palette(pal);
                prev = (uint8_t)input_buttons();
            }
            if (hover == 2)
                snd_enabled = !snd_enabled;
            if (hover == 3)
                return -1;
        }
    }
}

/* A row of the campaigns' list: a game's name (c -1) or a campaign */
typedef struct {
    int16_t x, y, c;
} ListRow;

/* The campaign after the run of c's game's (a skirmish's run is its own) */
static int game_end(int c) {
    int k = c + 1;
    if (campaigns[c].side != 2)
        while (k < ncampaigns && campaigns[k].side != 2 && campaigns[k].game == campaigns[c].game)
            k++;
    return k;
}

/* The campaigns' list: where its columns and rows start, and their steps */
#define LIST_X TT_ST(60, 24)
#define LIST_Y TT_ST(84, 32)
#define LIST_COL TT_ST(270, 140)
#define LIST_ROW TT_ST(22, 10)

/* Lays the campaigns out in two columns, a game's under its name, each
 * game in the first column while it holds half the rows; returns the rows */
static int campaign_rows(ListRow* rows) {
    int c, k, n = 0, total = 0, used[2] = {0, 0};
    for (c = 0; c < ncampaigns; c = k) {
        k = game_end(c);
        total += (k - c) + (campaigns[c].side != 2);
    }
    for (c = 0; c < ncampaigns;) {
        int size, col, y;
        k = game_end(c);
        size = (k - c) + (campaigns[c].side != 2);
        col = !used[0] || used[0] + 1 + size <= (total + 1) / 2 + 1 ? 0 : 1;
        if (used[col])
            used[col]++; /* a row between games */
        y = LIST_Y + used[col] * LIST_ROW;
        if (campaigns[c].side != 2) {
            rows[n].x = (int16_t)(LIST_X + col * LIST_COL);
            rows[n].y = (int16_t)y;
            rows[n++].c = (int16_t)(-1 - campaigns[c].game);
            y += LIST_ROW;
        }
        for (; c < k; c++, y += LIST_ROW) {
            rows[n].x = (int16_t)(LIST_X + col * LIST_COL + (campaigns[c].side != 2) * TT_ST(16, 8));
            rows[n].y = (int16_t)y;
            rows[n++].c = (int16_t)c;
        }
        used[col] += size;
    }
    return n;
}

/* The single player screen with more campaigns than its slots hold (the
 * expansions'): a list of them by game, and the difficulty and BACK under
 * it. Returns the campaign chosen, or -1 to go back */
static int campaign_list(int* difficulty, const char* note) {
    uint16_t pal[16];
    uint8_t* pic = load_picture("SINGLE.IMG", pal);
    uint8_t prev = (uint8_t)input_buttons();
    ListRow rows[MAX_CAMPAIGNS * 2];
    int nrows = campaign_rows(rows), result = -1;
    if (pic)
        sys_set_palette(pal);
    for (;;) {
        uint16_t k;
        int i, x, y, hover = -1, click;
        click = menu_input(&x, &y, &prev, &k);
        if (test_quit)
            break;
        boxed_screen(pic, "SINGLE PLAYER");
        for (i = 0; i < nrows; i++) {
            const ListRow* r = &rows[i];
            if (r->c < 0) {
                gfx_text(sys_back, r->x, r->y, game_names[-1 - r->c], C_WHITE);
                continue;
            }
            if (x >= r->x - TT_ST(4, 2) && x < r->x + TT_ST(250, 130) && y >= r->y - TT_ST(3, 1) &&
                y < r->y + TT_ST(17, 9))
                hover = r->c;
            gfx_text(sys_back, r->x, r->y, campaigns[r->c].name, hover == r->c ? C_YELLOW : C_SILVER);
        }
        if (note)
            gfx_text_box(sys_back, TT_ST(60, 24), TT_ST(360, 136), TT_ST(520, 272), note, C_YELLOW);
        draw_slot(sys_back, &start_slot, difficulty_names[*difficulty], in_slot(&start_slot, x, y, 0), 1);
        draw_slot(sys_back, &back_slot, "BACK", in_slot(&back_slot, x, y, 0), 1);
        draw_arrow(sys_back, x, y);
        sys_flip();
        if ((k & 0xFF) >= '1' && (k & 0xFF) <= '9' && (k & 0xFF) - '1' < ncampaigns) {
            result = (k & 0xFF) - '1';
            break;
        }
        if ((k >> 8) == 1)
            break;
        if ((k & 0xDF) == 'D')
            *difficulty = (*difficulty + 1) % 3;
        if (click) {
            if (hover >= 0) {
                snd_play(SND_BUTTON, 1);
                result = hover;
                break;
            }
            if (in_slot(&start_slot, x, y, 0)) {
                snd_play(SND_BUTTON, 1);
                *difficulty = (*difficulty + 1) % 3;
            }
            if (in_slot(&back_slot, x, y, 0))
                break;
        }
    }
    sys_free(pic);
    return result;
}

/* The single player screen: in its first slots the demo's missions, or the
 * full game's campaigns; then the difficulty and BACK. Returns the one
 * chosen (a mission for the demo, a campaign else), or -1 to go back */
static int single_screen(int* difficulty, const char* note) {
    uint16_t pal[16];
    uint8_t *pic, prev;
    int demo = is_demo(), result = -1, n = demo ? campaigns[0].count : ncampaigns;
    if (!demo && ncampaigns > 3)
        return campaign_list(difficulty, note);
    pic = load_picture("SINGLE.IMG", pal);
    prev = (uint8_t)input_buttons();
    if (pic)
        sys_set_palette(pal);
    for (;;) {
        uint16_t k;
        int i, x, y, hover = -1, click;
        click = menu_input(&x, &y, &prev, &k);
        if (test_quit)
            break;
        if (pic)
            show_picture(pic, sys_back);
        else
            memset(sys_back, 0, SCREEN_BYTES);
        gfx_clip_full();
        for (i = 0; i < 5; i++) {
            char s[32];
            Slot sl;
            if (i < n && demo)
                sprintf(s, "MISSION %d", i + 1);
            else if (i < n)
                strcpy(s, campaigns[i].name);
            else if (i == 3)
                strcpy(s, difficulty_names[*difficulty]);
            else if (i == 4)
                strcpy(s, "BACK");
            else
                continue;
#if TARGET_TT
            sl = single_slots[i];
#else
            sl = slot_for(&single_slots[i], s); /* the ST's slots are narrower than some words */
#endif
            if (in_slot(&sl, x, y, TT_ST(2, 1)))
                hover = i;
            draw_slot(sys_back, &sl, s, hover == i, 0);
        }
#if TARGET_TT
        if (demo) {
            gfx_text(sys_back, 60, 110, campaigns[0].name, C_WHITE);
            for (i = 0; i < n; i++)
                gfx_text(sys_back, 60, 140 + i * 22, missions[i].name, hover == i ? C_YELLOW : C_SILVER);
        }
        gfx_text(sys_back, 60, demo ? 220 : 400, "Difficulty:", C_SILVER);
        gfx_text(sys_back, 140, demo ? 220 : 400, difficulty_names[*difficulty], hover == 3 ? C_YELLOW : C_WHITE);
#else
        /* the demo's missions, or the full game's campaigns */
        gfx_text(sys_back, 24, 46, demo ? campaigns[0].name : game_names[GAME_TA], C_WHITE);
        for (i = 0; i < n; i++)
            gfx_text_box(sys_back, 24, 58 + i * 11, 180, demo ? missions[i].name : campaigns[i].name,
                         hover == i ? C_YELLOW : C_SILVER);
        gfx_text(sys_back, 24, 92, "Difficulty:", C_SILVER);
        gfx_text(sys_back, 24 + gfx_text_width("Difficulty: "), 92, difficulty_names[*difficulty],
                 hover == 3 ? C_YELLOW : C_WHITE);
#endif
        if (note)
#if TARGET_TT
            gfx_text_box(sys_back, 60, demo ? 400 : 420, 330, note, C_YELLOW);
#else
            gfx_text_box(sys_back, 24, 160, 180, note, C_YELLOW);
#endif
        draw_arrow(sys_back, x, y);
        sys_flip();
        if ((k & 0xFF) >= '1' && (k & 0xFF) < '1' + n) {
            result = (k & 0xFF) - '1';
            break;
        }
        if ((k >> 8) == 1)
            break;
        if ((k & 0xDF) == 'D')
            *difficulty = (*difficulty + 1) % 3;
        if (click && hover >= 0) {
            snd_play(SND_BUTTON, 1);
            if (hover < n) {
                result = hover;
                break;
            }
            if (hover == 3)
                *difficulty = (*difficulty + 1) % 3;
            if (hover == 4)
                break;
        }
    }
    sys_free(pic);
    return result;
}

/* The missions a mission screen's page lists, in two columns on the TT and
 * one on the ST, where the longest names fill a line */
#define PAGE_MISSIONS TT_ST(26, 14)
#define PAGE_COLS TT_ST(2, 1)

/* A campaign's missions, those reached open: the one chosen, as an index
 * in missions[], or -1 to go back */
static int mission_screen(int c) {
    const Campaign* cp = &campaigns[c];
    uint16_t pal[16];
    uint8_t* pic = load_picture(cp->side == 1 ? "BRIEFCOR.IMG" : "BRIEFARM.IMG", pal);
    uint8_t prev = (uint8_t)input_buttons();
    /* Battle Tactics' missions may be played in any order, as there */
    int result = -1, skirmish = cp->side == 2, any = skirmish || cp->game == GAME_BT;
    int pages = (cp->count + PAGE_MISSIONS - 1) / PAGE_MISSIONS, page = 0;
    if (pic)
        sys_set_palette(pal);
    for (;;) {
        uint16_t k;
        int i, x, y, hover = -1, click;
        int first = page * PAGE_MISSIONS, n = cp->count - first < PAGE_MISSIONS ? cp->count - first : PAGE_MISSIONS;
        int rows = (n + PAGE_COLS - 1) / PAGE_COLS;
        click = menu_input(&x, &y, &prev, &k);
        if (test_quit)
            break;
        boxed_screen(pic, campaign_title(c));
        for (i = first; i < first + n; i++) {
            int col = (i - first) / rows, row = (i - first) % rows;
            int mx = LIST_X + col * LIST_COL, my = LIST_Y + row * TT_ST(24, 10);
            int open = any || i < progress[c];
            if (open && x >= mx - TT_ST(4, 2) && x < mx + TT_ST(264, 272) && y >= my - TT_ST(3, 1) &&
                y < my + TT_ST(17, 9))
                hover = i;
            gfx_text(sys_back, mx, my, missions[cp->first + i].name,
                     !open ? C_GREY : hover == i ? C_YELLOW : C_SILVER);
        }
        if (pages > 1) {
            char s[24];
            sprintf(s, "MORE %d/%d", page + 1, pages);
            gfx_text(sys_back, more_slot.x0, more_slot.y0 + TT_ST(4, 2), s,
                     in_slot(&more_slot, x, y, 0) ? C_YELLOW : C_SILVER);
            if (click && in_slot(&more_slot, x, y, 0)) {
                snd_play(SND_BUTTON, 1);
                page = (page + 1) % pages;
                continue;
            }
        }
        draw_slot(sys_back, &back_slot, "BACK", in_slot(&back_slot, x, y, 0), 1);
        if (skirmish)
            draw_slot(sys_back, &start_slot, skirmish_side ? "PLAY AS CORE" : "PLAY AS ARM",
                      in_slot(&start_slot, x, y, 0), 1);
        draw_arrow(sys_back, x, y);
        sys_flip();
        if ((k >> 8) == 1)
            break;
        if (click && hover >= 0) {
            snd_play(SND_BUTTON, 1);
            result = cp->first + hover;
            break;
        }
        if (skirmish && click && in_slot(&start_slot, x, y, 0)) {
            snd_play(SND_BUTTON, 1);
            skirmish_side ^= 1;
        }
        if (click && in_slot(&back_slot, x, y, 0))
            break;
    }
    sys_free(pic);
    return result;
}

/* The briefing: 1 to start, 0 to go back */
/* The briefing's text: where it starts and how wide it is, and the rows its
 * box holds */
#define BRIEF_X TT_ST(60, 24)
#define BRIEF_Y TT_ST(80, 32)
#define BRIEF_W TT_ST(520, 272)
#define BRIEF_ROWS TT_ST(324, 136)

static int briefing(int m) {
    uint16_t pal[16];
    int core = campaigns[campaign_of(m)].side == 2 ? skirmish_side : missions[m].side;
    uint8_t* pic = load_picture(core ? "BRIEFCOR.IMG" : "BRIEFARM.IMG", pal);
    char name[24];
    char* text;
    uint8_t prev = (uint8_t)input_buttons();
    int result = 1, page = 0, pages, page_h = BRIEF_ROWS / gfx_line_height() * gfx_line_height();
    sprintf(name, "%s.TXT", missions[m].file);
    text = load_text(name);
    /* the text's height, measured with nothing drawn: on an ST a long
     * briefing takes more than one page */
    gfx_clip(0, 0, -1, -1);
    pages = (gfx_text_box(sys_back, BRIEF_X, BRIEF_Y, BRIEF_W, text ? text : "", C_SILVER) + page_h - 1) / page_h;
    gfx_clip_full();
    sprintf(name, "%s.SND", missions[m].file);
    if (pic)
        sys_set_palette(pal);
    snd_stream_file(name); /* the narration, read from the disk as it plays */
    for (;;) {
        uint16_t k;
        int x, y, click;
        click = menu_input(&x, &y, &prev, &k);
        if (test_quit) {
            result = 0;
            break;
        }
        boxed_screen(pic, missions[m].name);
        gfx_clip(BRIEF_X, BRIEF_Y, BRIEF_X + BRIEF_W - 1, BRIEF_Y + page_h - 1);
        gfx_text_box(sys_back, BRIEF_X, BRIEF_Y - page * page_h, BRIEF_W, text ? text : "", C_SILVER);
        gfx_clip_full();
        if (pages > 1) {
            char s[32];
            int over = in_slot(&more_slot, x, y, 0);
            sprintf(s, "MORE %d/%d", page + 1, pages);
            gfx_text(sys_back, more_slot.x0, more_slot.y0 + TT_ST(4, 2), s, over ? C_YELLOW : C_SILVER);
            /* the slot, or the cursor keys, turn the pages */
            if ((click && over) || (k >> 8) == 0x50) {
                if (click)
                    snd_play(SND_BUTTON, 1);
                page = (page + 1) % pages;
            } else if ((k >> 8) == 0x48) {
                page = (page + pages - 1) % pages;
            }
        }
        draw_slot(sys_back, &start_slot, "START", in_slot(&start_slot, x, y, 0), 1);
        draw_slot(sys_back, &back_slot, "BACK", in_slot(&back_slot, x, y, 0), 1);
        draw_arrow(sys_back, x, y);
        sys_flip();
        if ((k & 0xFF) == 13 || (k & 0xFF) == ' ')
            break;
        if ((k >> 8) == 1) {
            result = 0;
            break;
        }
        if (click && in_slot(&start_slot, x, y, 0))
            break;
        if (click && in_slot(&back_slot, x, y, 0)) {
            result = 0;
            break;
        }
    }
    snd_stop();
    sys_free(pic);
    sys_free(text);
    return result;
}

/* Loading: the mission's glamour picture */
static void loading(int m) {
    uint16_t pal[16];
    char name[24];
    uint8_t* pic;
    snd_silence();
    sprintf(name, "%s.IMG", missions[m].file);
    pic = load_picture(name, pal);
    if (pic) {
        show_picture(pic, sys_back);
        sys_set_palette(pal);
        sys_free(pic);
    } else {
        static const uint16_t grey[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x777, 0xBBB, 0xFFF};
        memset(sys_back, 0, SCREEN_BYTES);
        sys_set_palette(grey);
    }
    gfx_clip_full();
    gfx_fill(sys_back, TT_ST(240, 120), TT_ST(440, 182), TT_ST(400, 199), TT_ST(464, 193), C_BLACK);
    text_centre(sys_back, TT_ST(446, 184), "Loading...", C_WHITE);
    sys_flip();
}

/* Gives the machine back and says what went wrong (see sys_sorry()) */
static int fatal(const char* why) {
    test_log("fatal: %s", why);
    sys_exit();
    sys_sorry(why);
    return 1;
}

/* Plays a mission and the ones after it while they are won (a skirmish
 * once): 0 back to the menu, 1 when its campaign is won, -1 to quit, or -2
 * when the game cannot go on (fatal() has said why) */
static int play_from(int m, int difficulty, const char** note) {
    int c = campaign_of(m);
    for (;;) {
        int r;
        free_mission();
        if (!briefing(m) || test_quit)
            return test_quit ? -1 : 0;
        loading(m);
        if (!load_mission(m)) {
            fatal(data_error());
            return -2;
        }
        prepare_mission(m);
        r = game_run(difficulty);
        if (r == GAME_FAILED) {
            fatal(game_error());
            return -2;
        }
        test_log("game_run returned %d", r);
        if (test_quit)
            return -1;
        if (campaigns[c].side == 2) {
            if (r)
                *note = r > 0 ? "&YVictory!&W The enemy Commander is destroyed." : "&RDefeat.&W Your Commander is lost.";
            return 0;
        }
        if (r > 0) {
            int next = m + 1 - campaigns[c].first;
            if (next < campaigns[c].count && progress[c] < next + 1) {
                progress[c] = (uint8_t)(next + 1);
                save_progress();
            }
            if (m + 1 >= campaigns[c].first + campaigns[c].count) {
                if (is_demo()) {
                    *note = "&YVictory!&W You have won the Total Annihilation demo campaign.";
                } else if (campaigns[c].game == GAME_TA) {
                    *note = campaigns[c].side ? "&YVictory!&W The Core campaign is won."
                                              : "&YVictory!&W The Arm campaign is won.";
                    free_mission(); /* the films' room, which an ST needs */
                    if (film(campaigns[c].side ? FILM_CORE_WINS : FILM_ARM_WINS))
                        film(FILM_CREDITS);
                } else {
                    static char won[96];
                    sprintf(won, "&YVictory!&W %s is won.", campaign_title(c));
                    *note = won;
                }
                return 1;
            }
            m++;
            continue;
        }
        if (r < 0)
            continue; /* lost: brief again, to try again */
        return 0;
    }
}

static int run(void) {
    uint16_t title_pal[16];
    uint8_t* title;
    int difficulty = 1;
    const char* note = 0;
#if TARGET_ST
    long before = (long)sys_largest(0);
#endif
    if (!sys_init())
        return 1;
    load_test();
#if TARGET_ST
    test_log("free memory: %ld before STDL, %ld after", before, (long)sys_largest(0));
#endif
    if (!load_game() || !load_common() || !load_units())
        return fatal(data_error());
#if TARGET_ST
    test_log("after the game's data: %ld", (long)sys_largest(0));
    if (!is_demo() && sys_short_of_memory(1))
        return fatal(sys_short_of_memory(1));
#endif
    if (!snd_init())
        return fatal(data_error());
#if TARGET_ST
    test_log("after the sounds: %ld", (long)sys_largest(0));
#endif
    gfx_set_font(common.font);
    load_progress();
    if (test_mission_name[0] && (test_mission = find_mission(test_mission_name) + 1) <= 0)
        return fatal("can't find the test's mission");
    if (test_mission > 0) {
        int r, m = test_mission - 1;
        if (m >= nmissions)
            return fatal("can't find the test's mission");
        loading(m);
        if (!load_mission(m))
            return fatal(data_error());
        prepare_mission(m);
        test_log("mission %d loaded: %s, %d tiles", test_mission, mission.name, mission.ntiles);
#if TARGET_TT
        test_log(
            "free memory: ST-RAM %ld, TT-RAM %ld (largest blocks)",
            (long)sys_largest(0),
            (long)sys_largest(1)
        );
#else
        test_log("free memory: %ld (largest block)", (long)sys_largest(0));
        test_log("machine: %s", sys_machine());
#endif
        r = game_run(test_difficulty);
        if (r == GAME_FAILED) {
            test_log("game_run failed: %s", game_error());
            r = 0;
        }
        test_log("game_run returned %d", r);
        if (logfh >= 0)
            (void)Fclose((short)logfh);
        sys_exit();
        return 0;
    }
#if TARGET_TT
    title = load_picture("TITLE.IMG", title_pal);
    if (!title)
        return fatal(data_error());
    /* the logo and the introduction, as TA starts; not for a test's menus */
    if (!test_hooks.next && film(FILM_LOGO))
        film(FILM_INTRO);
    while (!test_quit && title_screen(title, title_pal) == 0) {
#else
    /* the logo and the introduction, as TA starts; not for a test's menus */
    if (!test_hooks.next && film(FILM_LOGO))
        film(FILM_INTRO);
    while (!test_quit) {
        /* the title only while it shows, as a mission wants the room */
        int r;
        title = load_picture("TITLE.IMG", title_pal);
        if (!title)
            return fatal(data_error());
        r = title_screen(title, title_pal);
        sys_free(title);
        if (r != 0)
            break;
#endif
        for (;;) {
            int m, r;
            m = single_screen(&difficulty, note);
            note = 0;
            if (m < 0 || test_quit)
                break;
            if (!is_demo() && (m = mission_screen(m)) < 0)
                continue;
            r = play_from(m, difficulty, &note);
            if (r == -2)
                return 1;
            if (r < 0 || test_quit)
                break;
        }
    }
    if (logfh >= 0)
        (void)Fclose((short)logfh);
    sys_exit();
    return 0;
}

int main(void) {
    return sys_call_aligned(run);
}
