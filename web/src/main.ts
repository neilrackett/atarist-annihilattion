// Copyright (C) 2026 Neil Rackett
// SPDX-License-Identifier: GPL-3.0-or-later

import './main.css';
import { checkInstaller, type OutFile } from './core/convert';
import { fetchProgram } from './core/program';
import { TARGETS, isTargetId, programUrl, type Target, type TargetId } from './core/target';
import { DATA, buildZip } from './core/zip';
import type { ConvertRequest, ConvertResponse } from './worker';

type StepState = 'waiting' | 'working' | 'done' | 'failed';
type StepId = 'check' | 'loading' | 'unpacking' | 'converting' | 'program';

const STEP_IDS: StepId[] = ['check', 'loading', 'unpacking', 'converting', 'program'];

function stepLabel(id: StepId): string {
	return {
		check: "The demo's installer",
		loading: 'Python, numpy and Pillow',
		unpacking: "Unpacking the demo's data",
		converting: `Converting it for the ${target.machine}`,
		program: `${target.program}, the program`,
	}[id];
}

function site(): string {
	return `<a href="${target.site}" target="_blank">neilrackett.com</a>`;
}

// the program the data is converted for: the page's address says (#tt or
// #st), else the last one chosen in this browser, else the TT's
const TARGET_KEY = 'annihilattion-target';
let target: Target = TARGETS[firstTarget()];

let installer: { name: string; data: ArrayBuffer } | null = null;
let state: Record<StepId, StepState> = blank();
let detail: Partial<Record<StepId, string>> = {};
let files: OutFile[] | null = null;
// the program, fetched while the data converts; null if it couldn't be
let program: Uint8Array | null = null;
let programFetched: Promise<void> = Promise.resolve();
// which conversion is current, so that a fetch from before Start again is ignored
let run = 0;
let worker: Worker | null = null;
let started = 0;
let ticker = 0;

const el = <T extends HTMLElement>(id: string): T => document.getElementById(id) as T;
const dropZone = el<HTMLElement>('drop');
const picker = el<HTMLInputElement>('picker');
const stepList = el<HTMLUListElement>('steps');
const messages = el<HTMLElement>('messages');
const convertButton = el<HTMLButtonElement>('convert');
const saveButton = el<HTMLButtonElement>('save');
const resetButton = el<HTMLButtonElement>('reset');
const themeButton = el<HTMLButtonElement>('theme');
const tabs = Array.from(document.querySelectorAll<HTMLButtonElement>('[role="tab"]'));

function blank(): Record<StepId, StepState> {
	return { check: 'waiting', loading: 'waiting', unpacking: 'waiting', converting: 'waiting', program: 'waiting' };
}

// --- colour theme ----------------------------------------------------

type Theme = 'system' | 'light' | 'dark';

const THEME_KEY = 'annihilattion-theme';
const THEME_CYCLE: Theme[] = ['system', 'light', 'dark'];

/**
 * The page follows the machine unless a reader says otherwise, and the
 * choice is remembered in this browser only. Every localStorage call is
 * wrapped: with site data blocked the accessor throws, and a colour
 * preference is not worth a page that will not start.
 */
function storedTheme(): Theme {
	try {
		const value = localStorage.getItem(THEME_KEY);
		return value === 'light' || value === 'dark' ? value : 'system';
	} catch {
		return 'system';
	}
}

let theme: Theme = storedTheme();

function applyTheme(next: Theme): void {
	theme = next;
	if (next === 'system') {
		delete document.documentElement.dataset.theme;
	} else {
		document.documentElement.dataset.theme = next;
	}
	themeButton.textContent = next;
	themeButton.setAttribute('aria-label', `Colour theme: ${next}. Press to change it.`);
	try {
		if (next === 'system') {
			localStorage.removeItem(THEME_KEY);
		} else {
			localStorage.setItem(THEME_KEY, next);
		}
	} catch {
		// Nothing to do: the page still looks right for this visit.
	}
}

// --- the program ------------------------------------------------------

/** The program the address names after its #, if it names one. */
function hashTarget(): TargetId | null {
	const hash = location.hash.slice(1);
	return isTargetId(hash) ? hash : null;
}

function firstTarget(): TargetId {
	const named = hashTarget();
	if (named) {
		return named;
	}
	try {
		const stored = localStorage.getItem(TARGET_KEY);
		return isTargetId(stored) ? stored : 'tt';
	} catch {
		return 'tt';
	}
}

/**
 * Shows the page for a program. Its converted files, if any, were the
 * other program's, so they go; the installer stays, to convert again for
 * this one at a click.
 */
function chooseTarget(id: TargetId): void {
	if (worker) {
		return;
	}
	const changed = id !== target.id;
	target = TARGETS[id];
	for (const node of document.querySelectorAll<HTMLElement>('[data-t]')) {
		const key = node.dataset.t;
		if (key === 'site') {
			(node as HTMLAnchorElement).href = target.site;
		} else if (key === 'a-folder') {
			node.textContent = /^[AEIOU]/.test(target.folder) ? 'an' : 'a';
		} else if (key === 'name' || key === 'machine' || key === 'machines' || key === 'folder' ||
			key === 'program' || key === 'takes') {
			node.textContent = target[key];
		}
	}
	for (const tab of tabs) {
		tab.setAttribute('aria-selected', String(tab.dataset.target === id));
	}
	document.title = `${target.name} | Total Annihilation demo data converter for the Atari ${target.machine}`;
	el<HTMLLinkElement>('icon').href = target.favicon;
	history.replaceState(null, '', `#${id}`);
	try {
		localStorage.setItem(TARGET_KEY, id);
	} catch {
		// Nothing to do: the address remembers it for this visit.
	}
	if (changed) {
		run++;
		const check = state.check;
		const checked = detail.check;
		state = blank();
		state.check = check;
		detail = checked ? { check: checked } : {};
		files = null;
		program = null;
	}
	render();
}

// --- the installer ---------------------------------------------------

async function accept(list: FileList | null): Promise<void> {
	const file = list?.[0];
	if (!file || worker) {
		return;
	}
	reset();
	const mine = run;
	state.check = 'working';
	detail.check = escapeHtml(file.name);
	render();
	const data = await file.arrayBuffer();
	const wrong = await checkInstaller(new Uint8Array(data));
	if (mine !== run) {
		return;
	}
	if (wrong) {
		state.check = 'failed';
		detail.check = `${escapeHtml(file.name)} &middot; not used: ${escapeHtml(wrong)}`;
		render();
		return;
	}
	state.check = 'done';
	detail.check = `${escapeHtml(file.name)} &middot; ${(data.byteLength / 1048576).toFixed(1)}MB &middot; checked`;
	installer = { name: file.name, data };
	// at once: nothing in a conversion waits on a click, as the zip downloads
	// minutes after one anyway; only saving to a folder needs its own
	convert();
}

// --- converting ------------------------------------------------------

function convert(): void {
	if (!installer || worker) {
		return;
	}
	const data = installer.data.slice(0); // the worker takes its own copy
	worker = new Worker(new URL('./worker.ts', import.meta.url), { type: 'module' });
	let current: StepId = 'loading';
	worker.onmessage = (event: MessageEvent<ConvertResponse>) => {
		const response = event.data;
		if (response.type === 'stage') {
			if (current !== response.stage) {
				state[current] = 'done';
			}
			current = response.stage;
			state[current] = 'working';
			detail[current] = '';
		} else if (response.type === 'log') {
			detail[current] = escapeHtml(response.line.trim());
		} else if (response.type === 'done') {
			state[current] = 'done';
			files = response.files;
			detail[current] = `${files.length} files for the ${target.machine}`;
			finish();
		} else {
			state[current] = 'failed';
			detail[current] = escapeHtml(response.message);
			finish();
		}
		render();
	};
	worker.onerror = (event) => {
		state[current] = 'failed';
		detail[current] = escapeHtml(event.message || 'the converter stopped');
		finish();
		render();
	};
	started = Date.now();
	ticker = window.setInterval(render, 1000);
	programFetched = getProgram(run);
	const request: ConvertRequest = { installer: data, target: target.id };
	worker.postMessage(request, [data]);
	render();
}

/**
 * Once a conversion, so that each counts as one download where the site
 * counts them.
 */
async function getProgram(mine: number): Promise<void> {
	state.program = 'working';
	render();
	const bytes = await fetchProgram(programUrl(target));
	if (mine !== run) {
		return;
	}
	program = bytes;
	state.program = bytes ? 'done' : 'failed';
	detail.program = bytes
		? `from neilrackett.com &middot; ${Math.round(bytes.length / 1024)}KB`
		: `couldn't be fetched: download it from ${site()}`;
	render();
}

function finish(): void {
	worker?.terminate();
	worker = null;
	window.clearInterval(ticker);
	if (files) {
		const mine = run;
		void programFetched.then(() => mine === run && download());
	}
}

function download(): void {
	if (!files) {
		return;
	}
	const zip = buildZip(files, program, target);
	const url = URL.createObjectURL(new Blob([zip as BlobPart], { type: 'application/zip' }));
	const a = document.createElement('a');
	a.href = url;
	a.download = `${target.folder}-DATA.zip`;
	a.click();
	URL.revokeObjectURL(url);
}

/**
 * Chrome and Edge can write the files straight into a folder, which saves
 * unzipping them and moving them by hand. Everywhere else the zip is the
 * answer, so this button only appears where it works.
 */
async function saveToFolder(): Promise<void> {
	if (!files) {
		return;
	}
	try {
		const picked = await (window as unknown as {
			showDirectoryPicker(options?: { mode?: string }): Promise<FileSystemDirectoryHandle>;
		}).showDirectoryPicker({ mode: 'readwrite' });
		// after picking: the picker opens only while the click is fresh
		await programFetched;
		const data = await picked.getDirectoryHandle(DATA, { create: true });
		const write = async (folder: FileSystemDirectoryHandle, name: string, bytes: Uint8Array) => {
			const handle = await folder.getFileHandle(name, { create: true });
			const stream = await handle.createWritable();
			await stream.write(bytes as BufferSource);
			await stream.close();
		};
		for (const file of files) {
			await write(data, file.name, file.bytes);
		}
		const { program: name, machine } = target;
		if (program) {
			await write(picked, name, program);
			messages.innerHTML =
				`<p><strong>${files.length} files written to a <code>${DATA}</code> folder in the folder you ` +
				`chose, and <code>${name}</code> beside it.</strong></p>` +
				`<p>Copy the folder to your ${machine}'s hard disk and run <code>${name}</code>.</p>`;
		} else {
			messages.innerHTML =
				`<p><strong>${files.length} files written to a <code>${DATA}</code> folder in the folder you chose.</strong></p>` +
				`<p>Put <code>${name}</code>, from ${site()}, in the folder you chose, beside <code>${DATA}</code>, ` +
				`copy it to your ${machine}'s hard disk and run <code>${name}</code>.</p>`;
		}
	} catch (e) {
		const err = e as Error;
		if (err.name !== 'AbortError') {
			messages.innerHTML = `<p class="bad">Could not write the folder: ${escapeHtml(err.message)}</p>`;
		}
	}
}

function reset(): void {
	run++;
	installer = null;
	state = blank();
	detail = {};
	files = null;
	program = null;
	picker.value = '';
	render();
}

// --- rendering -------------------------------------------------------

const LABEL: Record<StepState, string> = { waiting: 'Waiting', working: 'Working', done: 'Done', failed: 'Failed' };
const CLASS: Record<StepState, string> = { waiting: '', working: 'busy', done: 'ok', failed: 'bad' };

function escapeHtml(s: string): string {
	return s.replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' })[c] as string);
}

function render(): void {
	const { program: name, folder, machine } = target;
	stepList.innerHTML = STEP_IDS.map((id, i) => {
		const label = stepLabel(id);
		// a step at work shows the time since the conversion began
		let shown = LABEL[state[id]];
		if (state[id] === 'working' && id !== 'check') {
			const s = Math.floor((Date.now() - started) / 1000);
			shown = `${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')}`;
		}
		const more = detail[id];
		return `<li class="slot ${CLASS[state[id]]}">
			<span class="no">${i + 1}</span>
			<span class="name">${label}${more ? `<span class="detail">${more}</span>` : ''}</span>
			<span class="state">${shown}</span>
		</li>`;
	}).join('');

	const busy = worker !== null;
	const failed = STEP_IDS.some((id) => id !== 'program' && state[id] === 'failed');
	// to try again after a conversion stopped, or for the other machine
	convertButton.hidden = !installer || busy || files !== null;
	convertButton.textContent = failed ? 'Convert again' : `Convert for the ${machine}`;
	for (const tab of tabs) {
		tab.disabled = busy;
	}
	saveButton.hidden = files === null || !('showDirectoryPicker' in window);
	resetButton.hidden = busy || (state.check === 'waiting' && !files);
	dropZone.classList.toggle('disabled', busy);

	if (files && state.program === 'working') {
		messages.innerHTML = `<p>Converted. The zip downloads when <code>${name}</code> has come.</p>`;
	} else if (files) {
		const all = files.map((f) => f.bytes).concat(program ? [program] : []);
		const kb = Math.round(all.reduce((n, b) => n + b.length, 0) / 1024);
		messages.innerHTML =
			`<p><strong>${all.length} files, ${kb.toLocaleString()}KB, in ${folder}-DATA.zip.</strong></p>` +
			(program
				? `<p>Unzip it, copy the <code>${folder}</code> folder to your ${machine}'s hard disk and run ` +
					`<code>${name}</code>.</p>`
				: `<p>Unzip it, put <code>${name}</code>, from ${site()}, in the <code>${folder}</code> folder, ` +
					`beside <code>${DATA}</code>, copy the folder to your ${machine}'s hard disk and run ` +
					`<code>${name}</code>.</p>`) +
			'<p><button type="button" id="again" class="link">Download the zip again</button></p>';
		el<HTMLButtonElement>('again').addEventListener('click', download);
	} else if (busy) {
		messages.innerHTML =
			`<p>Keep this tab open while it works: the conversion takes ${target.takes}, and the zip ` +
			'downloads when it is done.</p>';
	} else if (failed && state.check !== 'failed') {
		messages.innerHTML =
			'<p class="bad">The conversion stopped. Starting again may help if the network dropped while ' +
			'Python was loading.</p>';
	} else {
		messages.innerHTML = '';
	}
}

// --- wiring ----------------------------------------------------------

dropZone.addEventListener('click', () => picker.click());
dropZone.addEventListener('keydown', (e) => {
	if (e.key === 'Enter' || e.key === ' ') {
		e.preventDefault();
		picker.click();
	}
});
picker.addEventListener('change', () => void accept(picker.files));

for (const type of ['dragenter', 'dragover'] as const) {
	dropZone.addEventListener(type, (e) => {
		e.preventDefault();
		dropZone.classList.add('over');
	});
}
for (const type of ['dragleave', 'drop'] as const) {
	dropZone.addEventListener(type, () => dropZone.classList.remove('over'));
}
dropZone.addEventListener('drop', (e) => {
	e.preventDefault();
	void accept(e.dataTransfer?.files ?? null);
});
// Anywhere on the page, so a near miss still works.
window.addEventListener('dragover', (e) => e.preventDefault());
window.addEventListener('drop', (e) => e.preventDefault());

el<HTMLButtonElement>('choose').addEventListener('click', (e) => {
	e.stopPropagation();
	picker.click();
});
convertButton.addEventListener('click', convert);
saveButton.addEventListener('click', () => void saveToFolder());
resetButton.addEventListener('click', reset);
for (const tab of tabs) {
	tab.addEventListener('click', () => {
		const id = tab.dataset.target;
		if (isTargetId(id)) {
			chooseTarget(id);
		}
	});
}
window.addEventListener('hashchange', () => {
	const named = hashTarget();
	if (named) {
		chooseTarget(named);
	}
});
themeButton.addEventListener('click', () => {
	applyTheme(THEME_CYCLE[(THEME_CYCLE.indexOf(theme) + 1) % THEME_CYCLE.length]);
});

applyTheme(theme);
chooseTarget(target.id);
