// Copyright (C) 2026 Neil Rackett
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The two programs the data converts for: AnnihilaTTion on the TT, and
// Total NihiliST on the ST. They play the same demo from the same
// converter, convert.py, which --st turns to the ST's.

export type TargetId = 'tt' | 'st';

export interface Target {
	id: TargetId;
	/** The program's name. */
	name: string;
	/** The machine, short, as in "for the TT". */
	machine: string;
	/** The machines it runs on, in full. */
	machines: string;
	/** The program's file, and the folder the zip holds it and DATA in. */
	program: string;
	folder: string;
	/** The tab's icon. */
	favicon: string;
	/** Its page on neilrackett.com. */
	site: string;
	/** convert.py's arguments before its folders. */
	args: string[];
	/** About how long the conversion takes. */
	takes: string;
}

const DOWNLOADS = 'https://downloads.neilrackett.com/ataritt-annihilattion';

export const TARGETS: Record<TargetId, Target> = {
	tt: {
		id: 'tt',
		name: 'AnnihilaTTion',
		machine: 'TT',
		machines: 'the Atari TT',
		program: 'ANNIHILA.TOS',
		folder: 'ANNIHILA',
		favicon: 'favicon.svg',
		site: 'https://neilrackett.com/atarist/ataritt-annihilattion',
		args: [],
		takes: 'a few minutes',
	},
	st: {
		id: 'st',
		name: 'Total NihiliST',
		machine: 'ST',
		machines: 'the Atari ST, STE and Mega STE',
		program: 'NIHILIST.TOS',
		folder: 'NIHILIST',
		favicon: 'favicon-st.svg',
		site: 'https://neilrackett.com/atarist/atarist-nihilist',
		args: ['--st'],
		takes: 'a minute or two',
	},
};

export function isTargetId(value: unknown): value is TargetId {
	return typeof value === 'string' && Object.hasOwn(TARGETS, value);
}

/** The latest build of a program, through the address that counts its downloads. */
export function programUrl(target: Target): string {
	return `${DOWNLOADS}/${target.program}`;
}
