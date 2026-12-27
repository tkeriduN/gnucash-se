// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import {
	blockName,
	byPart,
	fileAddress,
	isUsed,
	lastFiling,
	nextYear,
	plainSuggestions,
	type SruFiling,
	type SruRow,
	type SruSuggestion,
	type SruYear
} from './statement';

const row = (code: string, part: SruRow['part'], amount = 0, accounts = 0): SruRow => ({
	code,
	row: code,
	part,
	title: code,
	amount,
	exact: `${amount}.00`,
	accounts: Array.from({ length: accounts }, (_, index) => ({
		id: `${code}-${index}`,
		number: '1930',
		name: 'Bank',
		amount: '0.00'
	}))
});

const year = (key: string, state: SruYear['state']): SruYear => ({
	year: key,
	start: `${key}-01-01`,
	end: `${key}-12-31`,
	closed: false,
	form: 'INK2R',
	period: `${key}P4`,
	state,
	filings: state === 'open' ? 0 : 1
});

const suggestion = (account: string, more: Partial<SruSuggestion> = {}): SruSuggestion => ({
	account,
	number: account,
	name: account,
	suggested: '7281',
	...more
});

describe('the rows of a tax form', () => {
	it('are used when they have an amount or accounts', () => {
		expect(isUsed(row('7281', 'assets', 100))).toBe(true);
		expect(isUsed(row('7281', 'assets', 0, 1))).toBe(true);
		expect(isUsed(row('7281', 'assets'))).toBe(false);
	});

	it('are laid out under the parts of the form, in its order', () => {
		const rows = [
			row('7410', 'result', 500),
			row('7281', 'assets', 100),
			row('7450', 'year', 400),
			row('7301', 'equity-liabilities', 100),
			row('7251', 'assets')
		];
		expect(byPart(rows, false).map((one) => [one.part, one.rows.map((r) => r.code)])).toEqual([
			['assets', ['7281']],
			['equity-liabilities', ['7301']],
			['result', ['7410']],
			['year', ['7450']]
		]);
		expect(byPart(rows, true)[0].rows.map((r) => r.code)).toEqual(['7281', '7251']);
	});

	it('leave a part out that has nothing to show', () => {
		expect(byPart([row('7281', 'assets')], false)).toEqual([]);
		expect(byPart([row('7281', 'assets')], true)).toHaveLength(1);
	});
});

describe('the files of a tax form', () => {
	it('are in a block that is named after the form and the period', () => {
		expect(blockName('INK2R', '2026P4')).toBe('INK2R-2026P4');
	});

	it('have an address each', () => {
		expect(fileAddress('c 1', 3, 'INFO.SRU')).toBe(
			'/api/v1/companies/c%201/sru/filings/3/files/INFO.SRU'
		);
		expect(fileAddress('c1', 3, 'BLANKETTER.SRU')).toBe(
			'/api/v1/companies/c1/sru/filings/3/files/BLANKETTER.SRU'
		);
	});

	it('hold when they are the last that were made', () => {
		const filing = (number: number) => ({ number }) as SruFiling;
		expect(lastFiling({ filings: [] })).toBeUndefined();
		expect(lastFiling({ filings: [filing(1), filing(2)] })?.number).toBe(2);
	});
});

describe('the suggestions of codes', () => {
	it('are plain for an account without codes whose number settles it', () => {
		expect(
			plainSuggestions([
				suggestion('a'),
				suggestion('b', { current: '7251' }),
				suggestion('c', { review: 'Goods or raw materials?' }),
				suggestion('d')
			])
		).toEqual(['a', 'd']);
	});
});

describe('the year to take care of', () => {
	it('is the latest that has ended and is not filed as the books are', () => {
		const years = [year('2026', 'open'), year('2025', 'changed'), year('2024', 'open')];
		expect(nextYear(years, '2026-06-01')?.year).toBe('2025');
		expect(nextYear(years, '2027-01-01')?.year).toBe('2026');
	});

	it('is none when every year is filed or has no form', () => {
		expect(nextYear([year('2025', 'filed'), year('2024', 'none')], '2026-06-01')).toBeUndefined();
	});
});
