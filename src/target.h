/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Which machine the program is built for. One source makes two programs:
 * AnnihilaTTion (ANNIHILA.TOS) for the TT, which a Falcon runs too, and
 * Total NihiliST (NIHILIST.TOS) for the ST, the STE and the Mega STE, built
 * with TARGET_ST set (make TARGET=st). The TT's shows the battlefield at
 * TA's own scale on 640x480; the ST's at half that on 320x200, and plays
 * the demo alone.
 */
#ifndef TARGET_H
#define TARGET_H

#ifndef TARGET_ST
#define TARGET_ST 0
#endif
#define TARGET_TT (!TARGET_ST)

/* The full game's campaigns, its expansions' and skirmishes, its films and
 * the CD's music: the TT's alone, as an ST has the room for the demo only */
#define FULL_GAME TARGET_TT

/* A value for each target: the TT's, then the ST's */
#if TARGET_ST
#define TT_ST(tt, st) (st)
#else
#define TT_ST(tt, st) (tt)
#endif

/* The battlefield's scale: TA's pixels on the TT, half of them each way on
 * the ST, as convert.py's BF_SCALE */
#define BF_SHIFT TT_ST(0, 1)

/* The program's name, as it tells the player; and how its console starts
 * and ends a message: a TT's 40-column console cuts long lines off, so
 * they wrap while it writes, and an ST's is cleared first */
#if TARGET_ST
#define GAME_NAME "Total NihiliST"
#define CONSOLE_START "\033E"
#define CONSOLE_END ""
#else
#define GAME_NAME "AnnihilaTTion"
#define CONSOLE_START "\033v"
#define CONSOLE_END "\033w"
#endif

#endif
