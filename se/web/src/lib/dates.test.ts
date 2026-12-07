// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import {
	addDays,
	fiscalYearStart,
	isDate,
	isoDate,
	localMoment,
	parseDateInput,
	today
} from './dates';

describe('dates', () => {
	it('are written as the books have them', () => {
		expect(isoDate(2026, 1, 5)).toBe('2026-01-05');
		expect(today(new Date(2026, 11, 31, 23, 59))).toBe('2026-12-31');
		expect(today(new Date(2027, 0, 1, 0, 0))).toBe('2027-01-01');
	});

	it('are told from what is not a date', () => {
		for (const date of ['2026-01-31', '2024-02-29', '2026-12-31'])
			expect(isDate(date), date).toBe(true);
		for (const text of [
			'2026-02-30',
			'2025-02-29',
			'2026-13-01',
			'2026-00-10',
			'26-01-01',
			'2026-1-1',
			''
		])
			expect(isDate(text), text).toBe(false);
	});

	it('know which fiscal year they are in', () => {
		expect(fiscalYearStart('2026-12-05', '01-01')).toBe('2026-01-01');
		expect(fiscalYearStart('2026-01-01', '01-01')).toBe('2026-01-01');
		// A broken fiscal year, July to June.
		expect(fiscalYearStart('2026-12-05', '07-01')).toBe('2026-07-01');
		expect(fiscalYearStart('2026-06-30', '07-01')).toBe('2025-07-01');
		expect(fiscalYearStart('2026-07-01', '07-01')).toBe('2026-07-01');
	});
});

describe('a point in time', () => {
	it('is shown to the minute, in the time of the one who reads', () => {
		// Written from the parts of a local time, so the test holds in any zone.
		const at = new Date(2026, 2, 5, 7, 9, 30);
		expect(localMoment(at.toISOString())).toBe('2026-03-05 07:09');
		expect(localMoment(new Date(2026, 11, 31, 23, 59).toISOString())).toBe('2026-12-31 23:59');
	});
});

describe('dates as people type them', () => {
	const base = '2026-03-10';

	it.each([
		['2026-01-15', '2026-01-15'],
		['2026-1-5', '2026-01-05'],
		['20260115', '2026-01-15'],
		['260115', '2026-01-15'],
		['15', '2026-03-15'],
		['5', '2026-03-05'],
		['15/1', '2026-01-15'],
		['15.1', '2026-01-15'],
		['0115', '2026-01-15'],
		['1231', '2026-12-31'],
		['+', '2026-03-11'],
		['-', '2026-03-09'],
		['+3', '2026-03-13'],
		['-10', '2026-02-28'],
		[' 15 ', '2026-03-15']
	])('"%s"', (typed, date) => {
		expect(parseDateInput(typed, base)).toBe(date);
	});

	it.each(['', '32', '0', '31/2', '1331', '2026-02-30', 'i dag', '15/13', '2026', '1/2/3'])(
		'"%s" is not a date',
		(typed) => {
			expect(parseDateInput(typed, base)).toBeNull();
		}
	);

	it('steps over the ends of months and years', () => {
		expect(addDays('2026-12-31', 1)).toBe('2027-01-01');
		expect(addDays('2024-03-01', -1)).toBe('2024-02-29');
		expect(parseDateInput('+', '2026-01-31')).toBe('2026-02-01');
		// A day that the base's month does not have.
		expect(parseDateInput('31', '2026-02-10')).toBeNull();
	});
});
