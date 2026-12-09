/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * What sys.c, the machine's side both targets share, keeps for tt.c and
 * st.c, which hold what is each machine's own: the checks, the memory, the
 * caches, the films' mode on a TT and the font on an ST.
 */
#ifndef SYS_STDL_H
#define SYS_STDL_H

#include <stdl/stdl.h>
#include "sys.h"

/* STDL's screen, from sys_set_mode() */
extern STDL_Surface* sys_screen;

/// A gun of a 0x0RGB colour at 8 bits: n * 17 gives the same four back on a
/// TT or an STE, an ST's three, and the converter's six on a Falcon.
///
/// @param c the colour
/// @param shift 8, 4 or 0, for red, green or blue
/// @return the gun, 0 to 255
static inline uint8_t sys_gun(uint16_t c, int shift) {
    return (uint8_t)((c >> shift & 15) * 17);
}

/// Sets the 16 colours at once, not with the next flip.
///
/// @param pal 16 colours, 0x0RGB; null for black
void sys_colours(const uint16_t* pal);

/// Moves a block from TOS up to the next 16 bytes, keeping how far in the
/// byte before it, for sys_free().
///
/// @param p the block, taken 16 bytes longer than wanted; 0 or less when
/// TOS had none
/// @return the block, or null
void* sys_aligned(long p);

/// Starts STDL, which enters supervisor mode and takes the keyboard and
/// mouse, with keys repeated as TOS repeated them; tells the player why
/// when it cannot.
///
/// @return 1 when started, 0 when the program should end
int sys_start(void);

/// Sets the screen, SCREEN_W by SCREEN_H in 16 colours, on three pages, and
/// shows each once in turn, the pointer in the middle.
///
/// @param clear whether to clear the pages, and the colours, to black first
/// @return 1 when set, 0 when STDL could not set the mode, or not on three
/// pages: then sys_screen says what it set, and the caller tells the player
int sys_set_mode(int clear);

/// Gives STDL back the machine and empties the keyboard's buffer.
void sys_stop(void);

#endif
