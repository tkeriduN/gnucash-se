// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { glance, lineUp, nextOf, type Entry } from './queue';

const bytes = (text: string) =>
	Uint8Array.from([...text].map((letter) => letter.charCodeAt(0) & 0xff)).buffer;

describe('what a SIE file says of itself', () => {
	it('is its year and whose it is', () => {
		const file =
			'#FLAGGA 0\r\n#FNAMN "F\x94retaget"\r\n#ORGNR 559000-4321\r\n#RAR 0 20250101 20251231\r\n';
		expect(glance(bytes(`${file}#RAR -1 20240101 20241231\r\n#IB 0 1930 1.00\r\n`))).toEqual({
			start: '2025-01-01',
			end: '2025-12-31',
			organisationNumber: '559000-4321',
			books: true
		});
	});

	it('is read however it is written, and is nothing when it is not there', () => {
		expect(glance(bytes('  #RAR\t"0"  "20250701" "20260630"\n#orgnr "165590004321" x\n'))).toEqual({
			start: '2025-07-01',
			end: '2026-06-30',
			organisationNumber: '165590004321',
			books: false
		});
		expect(glance(bytes('#RAR -1 20240101 20241231\n#RAR 0 20251301 20251331\n'))).toEqual({
			books: false
		});
		expect(glance(new ArrayBuffer(0))).toEqual({ books: false });
	});
});

let key = 0;
const entry = (year: number | undefined, more: Partial<Entry> = {}): Entry => ({
	key: ++key,
	name: `bok ${year ?? ''}.se`,
	file: new Blob([]),
	state: 'waiting',
	books: true,
	...(year && { start: `${year}-01-01`, end: `${year}-12-31` }),
	...more
});
const shown = (entries: Entry[]) =>
	entries.map((one) => [one.start?.slice(0, 4) ?? one.name, one.reason ?? one.state]);

describe('several SIE files', () => {
	it('are taken with the oldest year first', () => {
		const files = lineUp([entry(2025), entry(2023), entry(2024)], undefined);
		expect(shown(files)).toEqual([
			['2023', 'waiting'],
			['2024', 'waiting'],
			['2025', 'waiting']
		]);
		expect(nextOf(files)?.start).toBe('2023-01-01');
		expect(nextOf([{ ...files[0], state: 'done' }])).toBeUndefined();
	});

	it('are all of one company', () => {
		const one = { organisationNumber: '559000-4321' };
		const files = [
			entry(2024, one),
			entry(2025, { organisationNumber: '556000-0000' }),
			entry(2023, one)
		];
		expect(shown(lineUp(files, undefined))).toEqual([
			['2023', 'waiting'],
			['2024', 'waiting'],
			['2025', 'other-company']
		]);
		// The company here decides whose they are to be; a century does not
		// make it another number.
		expect(shown(lineUp(files, '16556000-0000')).map(([, state]) => state)).toEqual([
			'other-company',
			'other-company',
			'waiting'
		]);
	});

	it('follow on each other', () => {
		expect(shown(lineUp([entry(2021), entry(2023), entry(2024), entry(2021)], ''))).toEqual([
			['2021', 'waiting'],
			['2021', 'same-year'],
			['2023', 'year-missing'],
			['2024', 'year-missing']
		]);
	});

	it('may be many for a year when they are vouchers from another system', () => {
		const pay = [entry(2025, { books: false }), entry(2025, { books: false }), entry(2023)];
		expect(shown(lineUp(pay, '')).map(([, state]) => state)).toEqual([
			'waiting',
			'waiting',
			'waiting'
		]);
	});

	it('may be without a year, and are then taken last', () => {
		const files = lineUp([entry(undefined, { name: 'lön.si' }), entry(2025)], '');
		expect(shown(files)).toEqual([
			['2025', 'waiting'],
			['lön.si', 'waiting']
		]);
	});

	it('stay left out when they were from the start', () => {
		const files = lineUp(
			[entry(2024, { state: 'left-out', reason: 'too-large' }), entry(2025)],
			''
		);
		expect(shown(files)).toEqual([
			['2024', 'too-large'],
			['2025', 'waiting']
		]);
	});
});
