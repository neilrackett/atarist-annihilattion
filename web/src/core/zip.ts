// Copyright (C) 2026 Neil Rackett
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The download: the converted files in the program's folder's DATA folder
// (ANNIHILA or NIHILIST), and the program beside it when the page could
// fetch it.

import { zipSync, type Zippable } from 'fflate';
import type { OutFile } from './convert';
import { TARGETS, type Target } from './target';

/** The folder beside the program that it reads its data from. */
export const DATA = 'DATA';

/**
 * Every entry is stored, not deflated, as RExtract's are: a strict reader
 * such as Windows' own refuses some of what fflate deflates, and most of
 * this data would not shrink much anyway.
 */
export function buildZip(files: OutFile[], program: Uint8Array | null = null, target: Target = TARGETS.tt): Uint8Array {
	const entries: Zippable = {};
	if (program) {
		entries[`${target.folder}/${target.program}`] = program;
	}
	for (const file of files) {
		entries[`${target.folder}/${DATA}/${file.name}`] = file.bytes;
	}
	return zipSync(entries, { level: 0 });
}
