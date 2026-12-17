/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The machine as the game uses it, through STDL (extern/stdl): 16 colours
 * in 4 interleaved planes on three screens flipped in turn, the 200 Hz
 * system clock, the keyboard and the mouse, and DMA sound looping the
 * mixer's ring. The whole program runs in supervisor mode from sys_init(),
 * which STDL_Init() enters.
 *
 * sys.c holds what both targets share, and sys_stdl.h what it gives the
 * two machines' own files.
 *
 * tt.c is the TT's: 640x480 (TT Medium on a TT, the same picture on a
 * Falcon) and the films' mode, which is set there, not through STDL. A
 * Falcon is an experiment: STDL sets its mode and routes its sound, and the
 * rest of the game does not know which machine it is on.
 *
 * st.c is the ST's: ST low resolution, 320x200, and the ST's own font.
 * STDL_Init() switches a Mega STE to 16 MHz with its cache. An STE or a
 * Mega STE has DMA sound; a plain ST plays its YM chip instead (snd.c).
 */
#ifndef SYS_H
#define SYS_H

#include <stdint.h>
#include "target.h"

#if TARGET_TT
#define SCREEN_W 640
#define SCREEN_H 480
#define LINE_BYTES 320
#else
#define SCREEN_W 320
#define SCREEN_H 200
#define LINE_BYTES 160
#endif
#define SCREEN_BYTES (LINE_BYTES * SCREEN_H)

/* The 200 Hz clock TOS keeps at 0x4BA */
#define HZ200 (*(volatile uint32_t*)0x4BAUL)

/* The mouse as STDL last reported it: the pointer is kept on the screen */
extern int16_t mouse_x, mouse_y;
extern uint8_t mouse_buttons; /* bit 0 left, bit 1 right */

/// Takes the machine over: checks that it can run the game (a TT, or a
/// Falcon with a colour monitor and the memory; an ST with the memory the
/// game needs), starts STDL, which enters supervisor mode and takes the
/// keyboard and mouse, switches the caches on (a TT's; STDL a Mega STE's,
/// and its 16 MHz), and sets the screen on three pages; tells the player
/// why and waits for a key when the machine cannot run it.
///
/// @return 1 when the machine is ready, 0 when the program should end
int sys_init(void);

/// Gives the machine back as sys_init() found it: resolution, palette,
/// screen, caches and speed, mouse and supervisor mode.
void sys_exit(void);

/// Takes the next key press from the keyboard, without waiting.
///
/// @return (scan code << 8) | ASCII, or 0 when no key was pressed
uint16_t sys_key(void);

/// Reads the keys held down that change others.
///
/// @return bit 0 either Shift, bit 1 Control, bit 2 Alternate
int sys_shift(void);

/* Three screens in ST-RAM, STDL's pages: draw into sys_back, then
 * sys_flip() shows it from the next vertical blank and hands back the page
 * shown two flips ago, waiting only when frames are quicker than the
 * display. The screens come round in turn. */
#define NSCREENS 3
extern uint8_t *sys_back, *sys_front;
extern uint8_t* sys_screens[NSCREENS];

/// Shows sys_back from the next vertical blank, makes it sys_front, sets
/// sys_back to the next page, and reads what the keyboard and mouse did.
void sys_flip(void);

/// Sets the 16 colours, from the next sys_flip(): they change with the
/// screen drawn for them, a black frame between the two.
///
/// @param pal 16 colours, 4 bits a gun: 0x0RGB
void sys_set_palette(const uint16_t* pal);

/// Reads the 16 colours shown.
///
/// @param[out] pal 16 colours, 4 bits a gun: 0x0RGB
void sys_get_palette(uint16_t* pal);

/// Allocates ST-RAM, the only memory the video and DMA sound can read. An
/// ST has no other.
///
/// @param bytes the size wanted
/// @return the block, on a 16-byte boundary, or null when there is not enough
void* sys_alloc_st(int32_t bytes);

/// Allocates memory: on a TT, TT-RAM when there is enough of it, else
/// ST-RAM.
///
/// @param bytes the size wanted
/// @return the block, on a 16-byte boundary, or null when there is not enough
void* sys_alloc_any(int32_t bytes);

/// Tells how much memory is free in one block.
///
/// @param tt 1 for TT-RAM, 0 for ST-RAM, which on an ST is all memory
/// @return the largest free block's bytes: 0 for TT-RAM on an ST
int32_t sys_largest(int tt);

/// Frees a block from sys_alloc_st() or sys_alloc_any().
///
/// @param p the block; null does nothing
void sys_free(void* p);

#if TARGET_TT
/// Calls a function on a stack whose pointer is on a 16-byte boundary. TOS
/// may start the program with it on any even address, and a long pushed or
/// saved there would straddle two of the bus's.
///
/// @param fn the function
/// @return what it returns
int sys_call_aligned(int (*fn)(void));
#else
/* A 68000 reads a long on any even address as fast */
static inline int sys_call_aligned(int (*fn)(void)) {
    return fn();
}
#endif

/// Plays signed 8-bit mono samples through DMA sound over and over, until
/// stopped, stopping whatever played (STDL_PlaySampleLoop).
///
/// @param start the first sample, in ST-RAM
/// @param len the number of samples, even
/// @param hz the DMA's rate: 12517 on a TT, which a Falcon has too; 6258 on
/// an STE
void sys_sound_loop(const int8_t* start, int32_t len, int hz);

/// Tells where DMA sound plays (STDL_SamplePosition).
///
/// @return the sample it reads, from the start; 0 when it plays nothing
int32_t sys_sound_pos(void);

/// Stops DMA sound.
void sys_sound_stop(void);

/// Shows the films' mode on the front screen, cleared to black: on a TT 256
/// colours in 8 interleaved planes, TT low resolution (320x480), or the
/// same on a Falcon's VGA monitor; on a Falcon's RGB monitor or TV,
/// 320x240. It is set here, not through STDL, and put back by
/// sys_film_end(). An ST shows its films in its own mode, 320x200 in 16
/// colours.
///
/// @return the screen's lines for each of a film's: 2 in 320x480, 1 in
/// 320x240 or 320x200; 0 when the mode cannot be set
int sys_film_mode(void);

/// Sets the films' colours, at once.
///
/// @param pal 256 colours on a TT, 16 on an ST, 4 bits a gun: 0x0RGB; null
/// for black
void sys_film_palette(const uint16_t* pal);

/// Goes back from the films' mode to the game's, its screens black.
void sys_film_end(void);

#if TARGET_ST
/// Tells whether the machine had the memory the game needs when it started:
/// sys_init() asks for the demo's, and the game the full game's once it
/// knows that is what the data holds.
///
/// @param full nonzero for the full game's needs, 0 for the demo's
/// @return the words for sys_sorry() when it had too little, or null
const char* sys_short_of_memory(int full);

/// Describes the machine, for the test log.
///
/// @return whether it is a Mega STE and at what speed, and whether it has a
/// blitter and DMA sound
const char* sys_machine(void);

/// The ST's own 6x6 system font, from its ROM, in the engine's format
/// (gfx_set_font()): proportional, with a shadow below and to the right.
///
/// @return the font, made by sys_init()
const uint8_t* sys_font(void);
#endif

/// Tells the player on the console why the game stops, before or after its
/// screens, and waits for a key.
///
/// @param why words to follow "Sorry, AnnihilaTTion " (or "Sorry, Total
/// NihiliST "), such as "needs a 68030"
void sys_sorry(const char* why);

#endif
