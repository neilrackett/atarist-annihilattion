/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The ST's side of the machine (see sys.h; sys.c holds what both targets
 * share): the memory check, ST low resolution in 16 colours, memory, which
 * is all ST-RAM, the text in the ST's own 6x6 font, from its ROM through
 * Line-A, and the films, which play in ST low too.
 */
#include <stdio.h>
#include <string.h>
#include <mint/osbind.h>
#include <mint/linea.h>
#include "sys_stdl.h"

/* The memory the game needs beside STDL's screens, in kilobytes: the
 * most a mission takes with the sprite cache's least, as measured, with
 * room to spare: the demo's (its third mission, 1180K) and the full
 * game's (The Core Contingency's first, on a 480x480 map, 2340K). A 4 MB
 * machine has 3.2 MB free. */
#define NEED_KB 1300
#define FULL_NEED_KB 2450

/* The memory STDL takes when it starts, in kilobytes: its screens, as
 * measured */
#define SCREENS_KB 64

void* sys_alloc_st(int32_t bytes) {
    return sys_aligned((long)Malloc(bytes + 16));
}

void* sys_alloc_any(int32_t bytes) {
    return sys_alloc_st(bytes);
}

int32_t sys_largest(int tt) {
    return tt ? 0 : (int32_t)Malloc(-1);
}

/* ------------------------------------------------------------ the font */

/* The engine's font (gfx.c): the line's height, a word of nothing, 256
 * glyph offsets, then each glyph's advance, rows, left and top, and its
 * rows as two words, the letter and its shadow */
static uint8_t font[4 + 512 + 256 * 4 + 256 * 9 * 4];

const uint8_t* sys_font(void) {
    return font;
}

static void put16(uint8_t* p, unsigned v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

/* The 6x6 system font, its glyphs trimmed to the columns they use, each
 * followed by a column of space where its shadow falls */
static void make_font(void) {
    const __FONT* f;
    uint8_t* g = font + 4 + 512;
    int c, h;
    linea0();
    f = __fonts[0];
    h = f->form_height;
    if (h > 8)
        h = 8;
    put16(font, (unsigned)(h + 2));
    for (c = 0; c < 256; c++) {
        uint16_t rows[9];
        int r, lo = 16, hi = -1, w;
        memset(rows, 0, sizeof rows);
        if (c >= f->first_ade && c <= f->last_ade) {
            int b0 = f->off_table[c - f->first_ade], b1 = f->off_table[c - f->first_ade + 1];
            if (b1 - b0 > 16)
                b1 = b0 + 16;
            for (r = 0; r < h; r++) {
                const uint8_t* line = (const uint8_t*)f->dat_table + r * f->form_width;
                int b;
                for (b = b0; b < b1; b++)
                    if (line[b >> 3] & (0x80 >> (b & 7))) {
                        rows[r] |= (uint16_t)(0x8000 >> (b - b0));
                        if (b - b0 < lo)
                            lo = b - b0;
                        if (b - b0 > hi)
                            hi = b - b0;
                    }
            }
        }
        put16(font + 4 + c * 2, (unsigned)(g - (font + 4 + 512)));
        if (hi < 0) {
            /* a space, or a glyph the font lacks */
            g[0] = 4;
            g[1] = 0;
            g[2] = 0;
            g[3] = 0;
            g += 4;
            continue;
        }
        w = hi - lo + 1;
        g[0] = (uint8_t)(w + 1);
        g[1] = (uint8_t)(h + 1);
        g[2] = 0;
        g[3] = 0;
        g += 4;
        for (r = 0; r <= h; r++) {
            uint16_t l = (uint16_t)(rows[r] << lo), up = r ? (uint16_t)(rows[r - 1] << lo) : 0;
            put16(g, l);
            put16(g + 2, (uint16_t)((up >> 1) & ~l));
            g += 4;
        }
    }
}

/* ------------------------------------------------------------ the films */

/* The films play in ST low itself, on the front page */
int sys_film_mode(void) {
    memset(sys_front, 0, SCREEN_BYTES);
    STDL_WaitVBL();
    sys_colours(0);
    return 1;
}

void sys_film_palette(const uint16_t* pal) {
    sys_colours(pal);
}

void sys_film_end(void) {
    int i;
    uint16_t pal[16];
    STDL_WaitVBL();
    sys_colours(0);
    for (i = 0; i < NSCREENS; i++)
        memset(sys_screens[i], 0, SCREEN_BYTES);
    /* the colours as they were, which the next sys_set_palette() replaces */
    sys_get_palette(pal);
    sys_colours(pal);
}

/* ------------------------------------------------------------ the machine */

const char* sys_machine(void) {
    static char s[64];
    const STDL_MachineInfo* mi = STDL_GetMachineInfo();
    sprintf(s, "Mega STE %d (speed %02x), blitter %d, DMA sound %d", mi->is_megaste,
            mi->is_megaste ? *(volatile uint8_t*)0xFFFF8E21UL : 0, mi->has_blitter, mi->has_dma_sound);
    return s;
}

/* The memory free when the program started */
static long free_at_start;

const char* sys_short_of_memory(int full) {
    static char why[48];
    int need_kb = (full ? FULL_NEED_KB : NEED_KB) + SCREENS_KB;
    if (free_at_start >= (long)need_kb * 1024)
        return 0;
    sprintf(why, "needs %dK of free RAM%s", need_kb, full ? " for the full game" : "");
    return why;
}

int sys_init(void) {
    const char* why;
    free_at_start = (long)Malloc(-1);
    if ((why = sys_short_of_memory(0)) != 0) {
        sys_sorry(why);
        return 0;
    }
    make_font();
    if (!sys_start())
        return 0;
    if (!sys_set_mode(1)) {
        sys_exit();
        sys_sorry("needs more free RAM for its screens");
        return 0;
    }
    return 1;
}

void sys_exit(void) {
    sys_stop();
}
