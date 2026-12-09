// Copyright (C) 2026 Neil Rackett
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The web converter against build.sh: run in Node, through the same Pyodide
// the page uses, its files must be byte for byte the ones in ../dist/DATA
// for the TT and ../dist/st/DATA for the ST. It needs the demo's installer
// in ../tmp/ta-demo and the data built from it by build.sh (and build.sh
// --st), and skips a target whose data is missing, as on GitHub's runners
// both always are: no game data goes near this repository.

import { existsSync, readdirSync, readFileSync } from 'node:fs';
import { join } from 'node:path';
import { loadPyodide } from 'pyodide';
import { describe, expect, it } from 'vitest';
import { PYODIDE_VERSION, SCRIPTS, checkInstaller, convert, type Stage } from '../src/core/convert';
import { TARGETS } from '../src/core/target';

const REPO = join(import.meta.dirname, '..', '..');
const INSTALLER = join(REPO, 'tmp', 'ta-demo', 'Total Annihilation.exe');
const DIST = { tt: join(REPO, 'dist', 'DATA'), st: join(REPO, 'dist', 'st', 'DATA') };

describe('checkInstaller', () => {
	it('refuses a file of the wrong size', async () => {
		expect(await checkInstaller(new Uint8Array(100))).toMatch(/100 bytes/);
	});
});

for (const target of Object.values(TARGETS)) {
	const dist = DIST[target.id];
	const have = existsSync(INSTALLER) && existsSync(join(dist, 'GAME.DAT'));

	describe.skipIf(!have)(`convert for ${target.name}`, () => {
		it('makes the files build.sh makes', { timeout: 15 * 60 * 1000 }, async () => {
			const installer = new Uint8Array(readFileSync(INSTALLER));
			expect(await checkInstaller(installer)).toBeNull();

			const py = await loadPyodide();
			expect(py.version).toBe(PYODIDE_VERSION);
			await py.loadPackage(['numpy', 'pillow'], { messageCallback: () => {} });
			const scripts = Object.fromEntries(SCRIPTS.map((n) => [n, readFileSync(join(REPO, 'tools', n), 'utf8')]));

			const stages: Stage[] = [];
			const t0 = Date.now();
			const files = await convert(py, scripts, installer, (s) => stages.push(s), () => {}, target);
			console.log(`converted for ${target.name} in ${((Date.now() - t0) / 1000).toFixed(1)} s`);

			expect(stages).toEqual(['unpacking', 'converting']);
			// every file build.sh makes, and no others: not the progress the
			// game saves when played from dist
			const expected = readdirSync(dist, { withFileTypes: true })
				.filter((e) => e.isFile() && e.name !== 'PROGRESS.DAT')
				.map((e) => e.name)
				.sort();
			expect(files.map((f) => f.name)).toEqual(expected);
			for (const file of files) {
				const want = readFileSync(join(dist, file.name));
				expect(Buffer.compare(Buffer.from(file.bytes), want), file.name).toBe(0);
			}
		});
	});
}
