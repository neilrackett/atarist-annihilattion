# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later
# AnnihilaTTion, the Total Annihilation engine for the Atari TT, and Total
# NihiliST, the same for the Atari ST, from one source (src/target.h).
#
# Build with the gcc 13 mintelf cross compiler, here through
# atarist-toolkit-docker:
#   STCMD_NO_TTY=1 stcmd make            dist/ANNIHILA/ANNIHILA.TOS, for the TT
#   STCMD_NO_TTY=1 stcmd make TARGET=st  dist/NIHILIST/NIHILIST.TOS, for the ST
# Each program sits beside the DATA folder tools/convert.py writes for it
# (build.sh), in a folder of dist to copy to the machine's hard disk as it
# is; the objects go in build/tt and build/st.

TARGET ?= tt
CC := m68k-atari-mintelf-gcc

ifeq ($(TARGET),st)
CPU := -m68000
DEFS := -DTARGET_ST=1
PRG := dist/NIHILIST/NIHILIST.TOS
MACHINE_SRC := src/st.c
# in Hatari, a Mega STE unless MACHINE says (play and test, below)
MACHINE ?= megaste
export MACHINE
BUILD_FLAGS := --st
else ifeq ($(TARGET),tt)
CPU := -m68020-60 -mtune=68030
DEFS :=
PRG := dist/ANNIHILA/ANNIHILA.TOS
MACHINE_SRC := src/tt.c
else
$(error TARGET is tt or st)
endif

B := build/$(TARGET)
CFLAGS := $(CPU) -O2 -fomit-frame-pointer -Wall -Wextra -Wno-unused-parameter -std=gnu99 $(DEFS)
SRC := src/main.c src/game.c src/sim.c src/gfx.c src/data.c src/snd.c src/sprites.c src/film.c src/sys.c $(MACHINE_SRC)
HDR := $(wildcard src/*.h)
OBJ := $(SRC:src/%.c=$(B)/%.o)

# STDL (extern/stdl, a submodule) runs the machine: its archive built by
# the same gcc 13, for the same CPU as the game, into the target's folder
STDL := extern/stdl
STDL_LIB := $(B)/libstdl-elf.a

$(PRG): $(OBJ) $(STDL_LIB)
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(STDL_LIB)

$(B)/%.o: src/%.c $(HDR) Makefile
	mkdir -p $(B)
	$(CC) $(CFLAGS) -I$(STDL)/include -c -o $@ $<

$(STDL_LIB): $(wildcard $(STDL)/src/*.c $(STDL)/src/*.h $(STDL)/include/stdl/*.h)
	$(MAKE) -C $(STDL) OBJDIR=$(CURDIR)/$(B)/stdl ELFLIB=$(CURDIR)/$(STDL_LIB) ELFFLAGS="$(CPU)" $(CURDIR)/$(STDL_LIB)

clean:
	rm -rf build/tt build/st dist/ANNIHILA/ANNIHILA.TOS dist/NIHILIST/NIHILIST.TOS

# In Hatari, run on the host rather than through stcmd: each builds first
# with build.sh, which compiles through stcmd itself and brings dist up to
# date. MACHINE=falcon runs AnnihilaTTion on a Falcon, and MONITOR=rgb or tv
# puts it on an RGB monitor or a TV; MACHINE=megaste, ste or st runs Total
# NihiliST, as tools/hatari.sh says. TARGET=st is MACHINE=megaste.
#   make play                        the game in a Hatari window
#   make test TEST=tests/win2.txt    a test script headless; NAME names the run
TEST ?= tests/smoke1.txt

play:
	./build.sh $(BUILD_FLAGS)
	tools/play_hatari.sh

test:
	./build.sh $(BUILD_FLAGS)
	tools/test_hatari.sh $(or $(NAME),$(basename $(notdir $(TEST)))) $(TEST)

.PHONY: clean play test
