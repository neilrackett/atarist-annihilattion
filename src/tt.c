/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The TT's side of the machine (see sys.h; sys.c holds what both targets
 * share): the checks for a TT or a Falcon, its 640x480 screen in 16
 * colours (STDL_RESPONSIVE_WIDE: TT Medium on a TT, its own 640x480 on a
 * Falcon), the caches, ST-RAM and TT-RAM, and the films' mode, which alone
 * is set here, on STDL's front page, and put back after.
 */
#include <string.h>
#include <mint/osbind.h>
#include <mint/cookie.h>
#include <mint/falcon.h>
#include <stdl/stdl_responsive.h>
#include "sys_stdl.h"

#define TT_SHIFT (*(volatile uint16_t*)0xFFFF8262UL)
#define TT_PALETTE ((volatile uint16_t*)0xFFFF8400UL)
#define TT_MODE_LOW 0x0700
#define FALCON_PALETTE ((volatile uint32_t*)0xFFFF9800UL)
/* Where a Falcon's VIDEL begins and ends its vertical blank, and its
 * picture's first line and the line after its last */
#define VIDEL_VBB (*(volatile uint16_t*)0xFFFF82A4UL)
#define VIDEL_VBE (*(volatile uint16_t*)0xFFFF82A6UL)
#define VIDEL_VDB (*(volatile uint16_t*)0xFFFF82A8UL)
#define VIDEL_VDE (*(volatile uint16_t*)0xFFFF82AAUL)

/* The megabytes a Falcon must have free in one block at start: the three
 * screens, the data and mission 3, as measured, with room to spare */
#define FALCON_MEGABYTES 6
#define STR_(x) #x
#define STR(x) STR_(x)

static int falcon;
static uint32_t old_cacr;

void* sys_alloc_st(int32_t bytes) {
    return sys_aligned((long)Mxalloc(bytes + 16, 0));
}

void* sys_alloc_any(int32_t bytes) {
    return sys_aligned((long)Mxalloc(bytes + 16, 3));
}

int32_t sys_largest(int tt) {
    return (int32_t)Mxalloc(-1, tt ? 1 : 0);
}

/* Rounds the stack pointer down to 16 bytes, keeping the old one on the
 * new stack, calls the function, and puts the old one back */
__asm__("    .text\n"
        "    .globl sys_call_aligned\n"
        "sys_call_aligned:\n"
        "    move.l 4(%sp),%a0\n"
        "    move.l %sp,%a1\n"
        "    move.l %sp,%d0\n"
        "    and.l #-16,%d0\n"
        "    move.l %d0,%sp\n"
        "    move.l %a1,-(%sp)\n"
        "    jsr (%a0)\n"
        "    move.l (%sp),%sp\n"
        "    rts\n");

/* ------------------------------------------------------------ the films' mode */

static uint16_t film_had_shift;          /* a TT's mode and bank before a film */
static int16_t film_had_mode;            /* a Falcon's */
static uint16_t film_had_vdb, film_had_vde; /* and its picture's lines, as STDL opened them */

/* A Falcon's picture on RGB or a TV opened 40 half-lines at each end, as its
 * overscan modes have it: 320x200 made 240 lines tall. NTSC has too few lines
 * below the picture, and there it moves up into the lines above instead.
 * 0 when a mode leaves no room for it. */
static int open_window(void) {
    int vdb = (VIDEL_VDB & 0x7FF) - 40, vde = (VIDEL_VDE & 0x7FF) + 40;
    int vbb = VIDEL_VBB & 0x7FF, vbe = VIDEL_VBE & 0x7FF;
    if (vde > vbb) {
        vdb -= vde - vbb;
        vde = vbb;
    }
    if (vdb < vbe)
        return 0;
    VIDEL_VDB = (uint16_t)vdb;
    VIDEL_VDE = (uint16_t)vde;
    return 1;
}

/* The films play in 256 colours on STDL's front page, which is the size of
 * TT medium's: in 320x480, the TT's own TT low or a Falcon's on VGA, a film
 * line on every other line; on a Falcon's RGB or TV in 320x240, its 200 lines
 * opened to 240, a film line on each */
int sys_film_mode(void) {
    int rgb = falcon && VgetMonitor() != MON_VGA;
    memset(sys_front, 0, SCREEN_BYTES);
    STDL_WaitVBL();
    sys_film_palette(0);
    if (!falcon) {
        film_had_shift = TT_SHIFT;
        TT_SHIFT = TT_MODE_LOW;
        return 2;
    }
    film_had_mode = VsetMode(-1);
    film_had_vdb = VIDEL_VDB;
    film_had_vde = VIDEL_VDE;
    (void)VsetScreen(sys_front, sys_front, 3, rgb ? COL40 | BPS8 | (film_had_mode & PAL) : VGA | COL40 | BPS8);
    STDL_WaitVBL();
    if (rgb && !open_window()) {
        sys_film_end();
        return 0;
    }
    return rgb ? 1 : 2;
}

void sys_film_palette(const uint16_t* pal) {
    int i;
    for (i = 0; i < 256; i++) {
        uint16_t c = pal ? pal[i] : 0;
        if (falcon) {
            /* 6 bits a gun, 0xRRGG00BB */
            FALCON_PALETTE[i] = (uint32_t)(sys_gun(c, 8) & 0xFC) << 24 | (uint32_t)(sys_gun(c, 4) & 0xFC) << 16 | (sys_gun(c, 0) & 0xFC);
        } else {
            TT_PALETTE[i] = c;
        }
    }
}

void sys_film_end(void) {
    int i;
    STDL_WaitVBL();
    sys_film_palette(0);
    if (falcon) {
        /* the mode, then the picture's lines as STDL had opened them on RGB
         * or a TV, after the blank that takes the mode */
        (void)VsetScreen(sys_front, sys_front, 3, film_had_mode);
        STDL_WaitVBL();
        VIDEL_VDB = film_had_vdb;
        VIDEL_VDE = film_had_vde;
    } else {
        TT_SHIFT = film_had_shift;
    }
    for (i = 0; i < NSCREENS; i++)
        memset(sys_screens[i], 0, SCREEN_BYTES);
    STDL_WaitVBL();
    /* the colours as they were, which the next sys_set_palette() replaces */
    {
        uint16_t pal[16];
        sys_get_palette(pal);
        sys_colours(pal);
    }
}

static long cookie(long id) {
    long v = 0;
    if (Getcookie(id, &v) != C_FOUND)
        return 0;
    return v;
}

/* mintlib's start-up calls _checkcpu() before main(). Its 68020-60 library's
 * own also stops the program where there is no FPU, as on a stock Falcon;
 * the game uses no floating point, so this one, which the linker takes in
 * its place, asks only for the 68030 the game is made for. */
void _checkcpu(void);

void _checkcpu(void) {
    if (cookie(C__CPU) < 30) {
        sys_sorry("needs a 68030");
        Pterm(1);
    }
}

/* What the machine lacks for the game, as words for sys_sorry(), or null */
static const char* missing(long video) {
    if (video == 2)
        return 0;
    if (video != 3)
        return "needs a TT or a Falcon";
    if (VgetMonitor() == MON_MONO)
        return "needs a colour monitor on a Falcon";
    if ((long)Mxalloc(-1, 0) < (long)FALCON_MEGABYTES << 20)
        return "needs " STR(FALCON_MEGABYTES) "MB free RAM on a Falcon";
    return 0;
}

int sys_init(void) {
    long video = cookie(C__VDO) >> 16;
    const char* why = missing(video);
    if (why) {
        sys_sorry(why);
        return 0;
    }
    falcon = video == 3;
    if (!sys_start())
        return 0;
    __asm__ __volatile__("movec %%cacr,%0" : "=d"(old_cacr));
    /* the caches on, with burst fill on a TT, whose memory does it */
    if (falcon)
        __asm__ __volatile__("move.l #0x3111,%%d0\n\tmovec %%d0,%%cacr" ::: "d0");
    else
        __asm__ __volatile__("move.l #0x3919,%%d0\n\tmovec %%d0,%%cacr" ::: "d0");
    STDL_UseResponsive(STDL_RESPONSIVE_WIDE);
    if (!sys_set_mode(0)) {
        sys_exit();
        sys_sorry(sys_screen && sys_screen->h != SCREEN_H ? "needs a 640x480 screen" : "needs more free ST-RAM");
        return 0;
    }
    return 1;
}

void sys_exit(void) {
    sys_sound_stop();
    __asm__ __volatile__("movec %0,%%cacr" ::"d"(old_cacr | 0x0808UL));
    sys_stop();
}
