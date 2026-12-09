/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The machine through STDL (see sys.h), as both targets use it: three pages
 * flipped by STDL_Flip, the colours changed with a flip, the keyboard and
 * mouse as STDL's events, memory on 16-byte boundaries, and DMA sound
 * looping the mixer's ring. What is each machine's own is in tt.c and st.c.
 */
#include <string.h>
#include <mint/osbind.h>
#include "sys_stdl.h"

int16_t mouse_x, mouse_y;
uint8_t mouse_buttons;
uint8_t *sys_back, *sys_front;
uint8_t* sys_screens[NSCREENS];
STDL_Surface* sys_screen;
static uint16_t shown_palette[16]; /* the colours on show */
static uint16_t next_palette[16];  /* sys_set_palette()'s, for the next sys_flip() */
static int palette_waits;

/* Keys pressed since the game last asked, as sys_key() gives them */
#define KEYS 16
static uint16_t keys[KEYS];
static unsigned key_in, key_out;

void sys_sorry(const char* why) {
    (void)Cconws(CONSOLE_START "\r\nSorry, " GAME_NAME " ");
    (void)Cconws(why);
    (void)Cconws(".\r\nPress a key.\r\n" CONSOLE_END);
    (void)Cnecin();
}

/* TOS gives blocks on any even address, so a block is taken 16 bytes
 * longer and moved up to the next 16: on a TT its longs never straddle two
 * of the bus's, nor its rows the cache's lines */
void* sys_aligned(long p) {
    uint8_t* a;
    if (p <= 0)
        return 0;
    a = (uint8_t*)((p + 16) & ~15L);
    a[-1] = (uint8_t)(a - (uint8_t*)p);
    return a;
}

void sys_free(void* p) {
    if (p)
        (void)Mfree((uint8_t*)p - ((uint8_t*)p)[-1]);
}

/* What STDL has seen of the keyboard and the mouse: keys into keys[], the
 * pointer and its buttons into mouse_x, mouse_y and mouse_buttons */
static void pump(void) {
    STDL_Event e;
    int x, y;
    uint8_t b;
    while (STDL_PollEvent(&e))
        if (e.type == STDL_KEYDOWN && key_in - key_out < KEYS)
            keys[key_in++ % KEYS] =
                (uint16_t)(e.key.keysym.scancode << 8 | (e.key.keysym.unicode & 0xFF));
    b = STDL_GetMouseState(&x, &y);
    mouse_x = (int16_t)x;
    mouse_y = (int16_t)y;
    mouse_buttons = (uint8_t)((b & 1 << (STDL_BUTTON_LEFT - 1) ? 1 : 0) |
                              (b & 1 << (STDL_BUTTON_RIGHT - 1) ? 2 : 0));
}

uint16_t sys_key(void) {
    pump();
    return key_in == key_out ? 0 : keys[key_out++ % KEYS];
}

int sys_shift(void) {
    uint16_t m = STDL_GetModState();
    return (m & STDL_KMOD_SHIFT ? 1 : 0) | (m & STDL_KMOD_CTRL ? 2 : 0) | (m & STDL_KMOD_ALT ? 4 : 0);
}

void sys_colours(const uint16_t* pal) {
    STDL_Colour c[16];
    int i;
    for (i = 0; i < 16; i++) {
        uint16_t v = pal ? pal[i] : 0;
        c[i].r = sys_gun(v, 8);
        c[i].g = sys_gun(v, 4);
        c[i].b = sys_gun(v, 0);
        c[i].unused = 0;
    }
    STDL_SetColours(sys_screen, c, 0, 16);
}

void sys_set_palette(const uint16_t* pal) {
    memcpy(next_palette, pal, sizeof next_palette);
    palette_waits = 1;
}

void sys_get_palette(uint16_t* pal) {
    memcpy(pal, shown_palette, sizeof shown_palette);
}

void sys_flip(void) {
    sys_front = sys_back;
    if (palette_waits) {
        /* new colours come with the page drawn for them: black from one
         * blank, as the page is asked for, and the colours from the next,
         * which shows it, so that neither page shows in the other's
         * colours */
        STDL_WaitVBL();
        sys_colours(0);
        STDL_Flip();
        STDL_WaitVBL();
        sys_colours(next_palette);
        memcpy(shown_palette, next_palette, sizeof shown_palette);
        palette_waits = 0;
    } else {
        /* STDL's third page: it waits only for the last page asked for to
         * be shown, so every page drawn is seen, in turn */
        STDL_Flip();
    }
    sys_back = (uint8_t*)sys_screen->pixels;
    pump();
}

int sys_start(void) {
    /* TOS's key repeat, in 50ths of a second, before STDL takes the keyboard */
    long rate = Kbrate(-1, -1);
    /* supervisor mode from here, until STDL_Quit() */
    if (STDL_Init(STDL_INIT_VIDEO | STDL_INIT_AUDIO) < 0) {
        sys_sorry(STDL_GetError());
        return 0;
    }
    /* keys with their characters, and repeated while held, as TOS's were */
    STDL_EnableUNICODE(1);
    STDL_EnableKeyRepeat((int)(rate >> 8 & 0xFF) * 20, (int)(rate & 0xFF) * 20);
    return 1;
}

int sys_set_mode(int clear) {
    int i;
    sys_screen = STDL_SetVideoMode(SCREEN_W, SCREEN_H, 4, STDL_TRIPLEBUF);
    if (!sys_screen || sys_screen->w != SCREEN_W || sys_screen->h != SCREEN_H ||
        !(sys_screen->flags & STDL_TRIPLEBUF))
        return 0;
    if (clear)
        sys_colours(0);
    /* the three pages, as the flips go round them: each shown once before
     * the game draws */
    for (i = 0; i < NSCREENS; i++) {
        if (clear)
            memset(sys_screen->pixels, 0, SCREEN_BYTES);
        sys_screens[i] = (uint8_t*)sys_screen->pixels;
        STDL_Flip();
    }
    sys_back = (uint8_t*)sys_screen->pixels;
    sys_front = sys_screens[NSCREENS - 1];
    STDL_WarpMouse(SCREEN_W / 2, SCREEN_H / 2);
    pump();
    return 1;
}

void sys_stop(void) {
    STDL_Quit();
    while (Cconis())
        (void)Cnecin();
}

/* ------------------------------------------------------------ sound */

void sys_sound_loop(const int8_t* start, int32_t len, int hz) {
    (void)STDL_PlaySampleLoop(start, (uint32_t)len, hz);
}

int32_t sys_sound_pos(void) {
    int32_t at = STDL_SamplePosition();
    return at < 0 ? 0 : at;
}

void sys_sound_stop(void) {
    STDL_StopSample();
}
