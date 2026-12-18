# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later

# hatari.sh: sourced by test_hatari.sh, test_missions.sh and play_hatari.sh.
#
# Sets HERE and REPO (the project's folder), GAME (the folder build.sh
# makes for the machine), PROGRAM (the program in it), TOS, HATARI and
# HATARI_FLAGS, Hatari's options for the machine MACHINE:
#
#   tt       the default, the target TT: TOS 3.06, 2 MB ST-RAM, 4 MB
#            TT-RAM, a VGA monitor, the 68030's caches. AnnihilaTTion,
#            from dist/ANNIHILA.
#   falcon   a 14 MB Falcon on a VGA monitor, running EmuTOS: the Falcon
#            is an experiment. AnnihilaTTion, from dist/ANNIHILA.
#   megaste  the ST's target, a Mega STE: TOS 2.06, 4 MB, a colour
#            monitor. The program switches it to 16 MHz with its cache.
#            Total NihiliST, from dist/NIHILIST.
#   ste, st  the same on an STE or a plain ST.
#
# Environment: MACHINE, MONITOR (vga, the default, or for a Falcon rgb or
# tv; an ST's is always rgb), MEM (an ST's megabytes: default 4), TOS
# (default: "tmp/tos/TOS 3.06 - UK.img"; for a Falcon, "tmp/tos/EmuTOS
# 1.4 - UK - 512K.img"; for an ST, tmp/tos/tos206uk.img), HATARI (default:
# hatari on the PATH, else the Mac app), CLOCK (the CPU's MHz, such as 16;
# default: the machine's own).
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
REPO=$HERE
HATARI=${HATARI:-$(command -v hatari || echo /Applications/Hatari.app/Contents/MacOS/hatari)}
GAME=$REPO/dist/ANNIHILA
PROGRAM=ANNIHILA.TOS
case "${MACHINE:-tt}" in
  tt)
    TOS=${TOS:-$REPO/tmp/tos/TOS 3.06 - UK.img}
    MACHINE_FLAGS=(--machine tt --memsize 2 --ttram 4 --addr24 off --mmu off --monitor "${MONITOR:-vga}"
      --data-cache on)
    ;;
  falcon)
    TOS=${TOS:-$REPO/tmp/tos/EmuTOS 1.4 - UK - 512K.img}
    MACHINE_FLAGS=(--machine falcon --fpu none --memsize 14 --mmu off --monitor "${MONITOR:-vga}" --data-cache on)
    ;;
  megaste | ste | st)
    GAME=$REPO/dist/NIHILIST
    PROGRAM=NIHILIST.TOS
    TOS=${TOS:-$REPO/tmp/tos/tos206uk.img}
    MACHINE_FLAGS=(--machine "$MACHINE" --memsize "${MEM:-4}" --monitor rgb)
    ;;
  *)
    echo "MACHINE is tt, falcon, megaste, ste or st." >&2
    exit 1
    ;;
esac
[ -f "$TOS" ] || { echo "No TOS image at $TOS: set TOS to one (docs/building.md)." >&2; exit 1; }
HATARI_FLAGS=(--tos "$TOS" "${MACHINE_FLAGS[@]}" --cpu-exact on --fast-boot on --confirm-quit false
  ${CLOCK:+--cpuclock $CLOCK})
