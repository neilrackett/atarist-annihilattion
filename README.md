# The AnnihilaTTion Engine

<img src="./docs/images/annihilattion.gif" alt="The army sent at the CORE KBot base, and the Commander's march on it, in TT medium resolution" width="640" height="480"/>

Total Annihilation engine for the Atari ST, TT & Falcon, by [Neil Rackett](https://neilrackett.com/atarist)

## Introduction

Total Annihilation, the real-time strategy classic, on an Atari TT!

The AnnihilaTTion Engine is a demake of Total Annihilation for the Atari ST
family of computers that comes in 2 versions:

- AnnihilaTTion for Atari TT & Falcon
- Total NihiliST for Atari ST

Both play the free [Total Annihilation demo](https://archive.org/details/TotalAnnihilation_201405)'s
three Arm missions, and, experimentally, the full game and its expansion
packs from your own CDs.

Everything is converted from the game's own data. It's not quite _total_,
as it needed a few compromises, but it's recognisably and very playably
Total Annihilation at the same speed as the original.

To play, just drop the demo installer into the [web app](https://labs.neilrackett.com/atarist-annihilattion/)
and copy the files to your hard disk.

- [Playing](docs/playing.md): what it plays and leaves out, controls, and
  running it on a TT
- [Building](docs/building.md): getting the demo or the full game, and
  building
- [How it works](docs/how-it-works.md): the converter and the engine
- [Testing](docs/testing.md): scripted test runs in Hatari

The AnnihilaTTion Engine is built using [STDL](https://neilrackett.com/atarist/atarist-stdl).

## AnnihilaTTion

<img src="./docs/images/annihilattion.png" alt="The AnnihilaTTion Engine running on an Atari TT" width="640" height="480" />

AnnihilaTTion is the version you need if you have a TT & Falcon, that runs in
TT medium resolution: 640x480 in 16 colours, the same screen size
as the original.

Build outputs to `dist/ANNIHILA`.

### System requirements

- Atari TT030 with TOS 3.06, 2MB ST-RAM and 4MB TT-RAM
- Falcon030 with 6MB free RAM
- A colour monitor
- 7MB of hard disk space

### WIP

AnnihilaTTion now has experimental support for the full game and expansion CDs!

You can convert the original full game CD to play both campaigns' 50 missions
with their briefings and spoken narration, skirmishes against the computer on
24 of its multiplayer maps, all 157 units on land, at sea and in the air, the
CD's music and the films.

With its expansions' CDs too, it plays The Core Contingency's two campaigns
and Battle Tactics' eight, their units (272 in all) and their worlds, and
skirmishes on 40 maps.

[Watch the full video](docs/images/annihilattion.mp4), with sound: the menus,
the briefing and the march on the CORE KBot base.

- Requires 300MB hard disk space for full game, 600MB with expansions

## Total NihiliST

<img src="./docs/images/nihilist.png" alt="Total NihiliST running on an Atari Mega STE" width="640" height="400" />

Total NihiliST is the AnnihilaTTion Engine for anyone with an ST, STE, Mega ST
or Mega STE, that runs the complete Total Annihilation demo in ST low res.

Best played on a Mega STE, but can be played (slightly more slowly) on any ST.

Build outputs to `dist/NIHILIST`.

### System requirements

- Atari ST with 4MB of RAM (Mega STE recommended)
- A colour monitor
- 4MB of hard disk space

### WIP

Total NihiliST now has experimental support for the full game and
expansion CDs too: the same campaigns, units, worlds and skirmishes as
AnnihilaTTion, with the CD's music, and the films in 16 colours. See
[Total NihiliST](docs/st.md#the-full-game).

- Requires 150MB hard disk space for full game, 280MB with expansions

## Building

AnnihilaTTion plays the demo's own data, which you can convert yourself in
your browser:

1. Download **Total Annihilation.exe**, the demo's installer, from the
   [Internet Archive](https://archive.org/details/TotalAnnihilation_201405)
1. Drop it on the [data converter](https://labs.neilrackett.com/atarist-annihilattion/),
   which gives you an `ANNIHILA` folder with the converted data in its
   `DATA` folder, and `ANNIHILA.TOS` beside it
1. Copy the folder to your TT's hard disk and run `ANNIHILA.TOS` (TT/Falcon)
   or `NIHILIST.TOS` (ST)

Or build it yourself on Mac, Linux or WSL on Windows:

1. Download **Total Annihilation.exe**, the demo's installer, from the
   [Internet Archive](https://archive.org/details/TotalAnnihilation_201405)
   and put it in `tmp/ta-demo/`
1. Run `./build.sh` (see [Building](docs/building.md)), which also fetches
   [STDL](https://github.com/neilrackett/atarist-stdl), a submodule
1. Copy the `ANNIHILA` folder in `dist` to your TT's hard disk and run
   `ANNIHILA.TOS` (for Total NihiliST, `./build.sh --st` and the
   `NIHILIST` folder)

To try it first, `make play` plays it in [Hatari](https://www.hatari-emu.org).

For the full game, experimentally, on a Mac or Linux:

1. Make images of your two Total Annihilation CDs (CUE and BIN, or ISO) and
   put them in `tmp/disks` (see [Building](docs/building.md#the-full-game)),
   with the expansions' too if you have them
1. Run `./build.sh --full`, which takes about half an hour; for the films,
   install [ffmpeg](https://ffmpeg.org) first
1. Copy the `ANNIHILA` folder in `dist/full` to your TT's hard disk and
   run `ANNIHILA.TOS` (for Total NihiliST, `./build.sh --st --full` and
   the `NIHILIST` folder in `dist/full`)

## Controls

| Input | Action |
| --- | --- |
| Left click | Select a unit; with units selected, move, attack, or reclaim a tree or wreck |
| Left drag | Select the units in a box |
| Right click | Cancel an order, or clear the selection |
| Minimap | Left click to look there, right click to send the selected units there |
| M, A, S, P, G, D, R | Move, Attack, Stop, Patrol, Guard, D-gun, Reclaim |
| T, E | Capture, Repair |
| B, O | Build or Orders page |
| C | Find the Commander |
| Esc | Pause (Q then quits the mission) |

See [Playing](docs/playing.md) for the rest.

## Build

1. Install [atarist-toolkit-docker](https://github.com/neilrackett/atarist-toolkit-docker),
   whose `stcmd` carries the gcc 13 `m68k-atari-mintelf` cross compiler, and
   `python3` with numpy and Pillow
1. Open the command line and navigate to the project directory
1. Run `./build.sh` to unpack and convert the demo's data and compile the
   game, `./build.sh --full` for the full game, or `./build.sh --st` for
   Total NihiliST (`./build.sh --st --full` for its full game)
1. `ANNIHILA.TOS` and its `DATA` folder will be created in `dist/ANNIHILA`,
   or `dist/full/ANNIHILA`; `NIHILIST.TOS` and its own in `dist/NIHILIST`,
   or `dist/full/NIHILIST`.
   Each folder is ready to copy to the hard disk as it is

`stcmd make` compiles the program alone, into `dist/ANNIHILA/ANNIHILA.TOS`,
and `stcmd make TARGET=st` into `dist/NIHILIST/NIHILIST.TOS`.

## Credits

- Created by [Neil Rackett](https://neilrackett.com/atarist)
- Inspired by [Open Annihilation](https://github.com/open-annihilation/open-annihilation)
  by Steve Gray and its [contributors](https://github.com/open-annihilation/open-annihilation/blob/main/CONTRIBUTORS.md)
- Runs on [STDL](https://github.com/neilrackett/atarist-stdl), the planar library for the Atari ST family
- [Total Annihilation](https://en.wikipedia.org/wiki/Total_Annihilation) (1997)
  by Cavedog Entertainment, whose free demo and full game it plays

AnnihilaTTion and Total NihiliST are not affiliated with or endorsed by
the owners of Total Annihilation, whose name and content are the copyright and trademarks of
their respective owners. No game data is included: it plays the demo's data
from your own download, or the full game's from your own CDs.

## License

Released under [GNU General Public License v3.0 or later](LICENSE)
