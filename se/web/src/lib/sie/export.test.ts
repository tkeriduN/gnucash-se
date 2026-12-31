// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { fileAddress, firstChoice, query, types, type FiscalYear } from './export.js';

function year(key: string, start: string, end: string): FiscalYear {
	return { key, start, end, stored: true, closed: false };
}

describe('what is asked for', () => {
	it('has the type with everything first', () => {
		expect(types[0]).toBe('4');
		expect([...types].sort()).toEqual(['1', '2', '3', '4']);
	});

	it('says that preliminary vouchers are wanted only when they are', () => {
		expect(query({ year: '2026', type: '4', preliminary: false })).toEqual({
			year: '2026',
			type: '4'
		});
		expect(query({ year: '2026', type: '2', preliminary: true })).toEqual({
			year: '2026',
			type: '2',
			preliminary: true
		});
	});

	it('is in the address of the file', () => {
		expect(fileAddress('a b', { year: '2025-07-01', type: '1', preliminary: false })).toBe(
			'/api/v1/companies/a%20b/sie/export/file?year=2025-07-01&type=1'
		);
		expect(fileAddress('c', { year: '2026', type: '4', preliminary: true })).toBe(
			'/api/v1/companies/c/sie/export/file?year=2026&type=4&preliminary=true'
		);
	});
});

describe('the year to begin with', () => {
	const years = [
		year('2025', '2025-01-01', '2025-12-31'),
		year('2027', '2027-01-01', '2027-12-31'),
		year('2026', '2026-01-01', '2026-12-31')
	];

	it('is the latest one that has ended', () => {
		expect(firstChoice(years, '2027-02-01')).toBe('2026');
		expect(firstChoice(years, '2026-12-31')).toBe('2025');
	});

	it('is the latest one there is when none has ended', () => {
		expect(firstChoice(years, '2025-03-01')).toBe('2027');
	});

	it('is nothing without years', () => {
		expect(firstChoice([], '2026-01-01')).toBe('');
	});
});
