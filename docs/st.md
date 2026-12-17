# Total NihiliST

Total NihiliST is the AnnihilaTTion Engine built for the Atari ST: the same
engine and the same converter, for a Mega STE first. It plays the free
demo's three Arm missions in ST low resolution, 320x200 in 16 colours, with
their briefings and spoken narration, and, experimentally, the full game
and its expansions from your own CDs.

The converter draws the game's art at half the TT's scale, so the
battlefield shows about as much of the map as the TT does. The screen keeps
the TT's layout: the minimap and the build and order buttons down the left,
the resources along the top.

## Running it

Total NihiliST plays the demo's own data, which isn't included here, so you
convert it yourself:

- In your browser: choose **Total NihiliST** on the
  [data converter](https://labs.neilrackett.com/atarist-annihilattion/#st)
  and drop the demo's installer on it. It gives you a `NIHILIST` folder
  with the converted data in its `DATA` folder, and `NIHILIST.TOS` beside
  it.
- On a Mac or Linux: `./build.sh --st` ([building](building.md#total-nihilist))
  converts it into `dist/NIHILIST/DATA` and compiles
  `dist/NIHILIST/NIHILIST.TOS`, the folder to copy.

Copy the folder to the ST's hard disk and run `NIHILIST.TOS`. To try it
first, `make play TARGET=st` plays it in Hatari as a Mega STE.

The controls are the TT's ([playing](playing.md#controls)).

## The full game

`./build.sh --st --full` converts the full game from your own CDs, and
the expansions' if they are there, as `./build.sh --full` does for the TT
([building](building.md#the-full-game)), into `dist/full/NIHILIST`. It
plays what AnnihilaTTion does ([playing](playing.md#what-it-plays)): both
campaigns, The Core Contingency's and Battle Tactics', all 272 units, the
CD's music and the films, and skirmishes on 43 maps, three more than fit
the TT, as the ST's smaller tiles leave room for more of them. The web
converter does the demo only.

- The films play in 320x200 in 16 colours, a palette for each scene with
  ordered dithering, at 15 frames a second.
- The music and the films' sound are mono at 6258 Hz, as the narration is.
- A briefing too long for the screen has pages: click MORE, or press the
  down and up arrows.
- The data takes about 150 MB of disk, 280 MB with the expansions.
- The full game needs about 2.5 MB of free RAM, so a 4 MB machine without
  much in its AUTO folder; the program says so when there isn't enough.

## What it needs

- An Atari Mega STE with TOS 2.06 and 4 MB of RAM
- A colour monitor
- A hard disk, with about 4 MB free for the data

It also plays on an STE or a plain ST with 4 MB, more slowly. The program
checks that there is enough free memory when it starts, and says so when
there isn't. It uses the Mega STE's 16 MHz and its cache, and an STE's or a
Mega STE's DMA sound. A plain ST has no DMA sound: it plays simpler effects
on its sound chip in their place, and has no narration in the briefings,
music or films' sound.

## How it differs from the TT's

- Everything drawn is at half the TT's scale: the units, the map's tiles,
  the panels and the build pictures. The simulation is the TT's, in TA's
  own units, so a mission plays the same.
- The view is 256x168, beside a side panel 64 pixels wide and between bars
  16 rows high. The map's tiles are 16 pixels, and so are the fog's.
- The text is the ST's own font, from its ROM.
- Sound is mono at 6258 Hz, the DMA's lowest rate: effects, narration,
  music and films alike. With the full game, the effects of units that
  aren't in the mission share the memory for the units' sprites, and are
  read from the disk when they are first played.
- Paths are searched at 100 cells a tick, not the TT's 250, so a long
  path takes a little longer to come.

## Building and testing

`make TARGET=st` compiles `NIHILIST.TOS` for the 68000 from the same
source (`src/target.h` says what differs), with `src/st.c` in place of the
TT's `src/tt.c`. `MACHINE=megaste`, `ste` or `st` runs the test scripts on
those machines in Hatari, with TOS 2.06 in `tmp/tos/tos206uk.img`; the
scripts that click are in `tests/st/`, at the ST's screen pixels
([testing](testing.md)).
