// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { fiscalYearStart, isDate, isoDate, today } from './dates';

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
