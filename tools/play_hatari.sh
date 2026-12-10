#!/bin/bash
# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later

# play_hatari.sh
#
# Plays the build (build.sh) in a Hatari window as MACHINE (hatari.sh):
# AnnihilaTTion on the target TT, or MACHINE=falcon for the Falcon
# experiment, from dist/ANNIHILA; Total NihiliST on a Mega STE with
# MACHINE=megaste (ste or st for another), from dist/NIHILIST. The folder
# is drive C:, and its program is started.
#
# Environment: as hatari.sh, and DATA, another game's folder to play
# instead, such as dist/full/ANNIHILA (the full game): its program is the
# newest build's.
set -eu
. "$(dirname "$0")/hatari.sh"
[ -f "$GAME/$PROGRAM" ] || { echo "No build: run build.sh first." >&2; exit 1; }
DATA=${DATA:-$GAME}
[ "$DATA" -ef "$GAME" ] || cp "$GAME/$PROGRAM" "$DATA/$PROGRAM"
rm -f "$DATA/OATEST.TXT"
CFG=$REPO/tmp/hatari-play.cfg
: > "$CFG"
exec "$HATARI" --configfile "$CFG" "${HATARI_FLAGS[@]}" --harddrive "$DATA" --auto "C:\\$PROGRAM"
