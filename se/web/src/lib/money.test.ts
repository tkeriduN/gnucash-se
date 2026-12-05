// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { formatAmount, formatApi, fromApi, parseAmount, sum, toApi } from './money';

describe('amounts from and to the API', () => {
	it.each([
		['0.00', 0n],
		['1234.50', 1_234_500_000n],
		['-99.00', -99_000_000n],
		['12', 12_000_000n],
		['0.000001', 1n],
		['-0.5', -500_000n]
	])('%s', (text, amount) => {
		expect(fromApi(text)).toBe(amount);
	});

	it.each([
		[0n, '0.00'],
		[1_234_500_000n, '1234.50'],
		[-99_000_000n, '-99.00'],
		[1n, '0.000001'],
		[1_150_125_000n, '1150.125'],
		[-500_000n, '-0.50']
	])('%s', (amount, text) => {
		expect(toApi(amount)).toBe(text);
		expect(fromApi(text)).toBe(amount);
	});

	it('never loses a digit, however large the amount', () => {
		const large = '123456789012345678.123456';
		expect(toApi(fromApi(large))).toBe(large);
		// What floating point gets wrong.
		expect(toApi(fromApi('0.10') + fromApi('0.20'))).toBe('0.30');
	});

	it('does not take what the server would not send', () => {
		for (const text of ['', 'abc', '1,5', '1.2345678', '1e3', ' 1'])
			expect(() => fromApi(text)).toThrow();
	});
});

describe('amounts as people type them', () => {
	it.each([
		['12000', '12000.00'],
		['12 000', '12000.00'],
		['12\u00a0000,50', '12000.50'],
		['12000.5', '12000.50'],
		['12000,5', '12000.50'],
		['-99', '-99.00'],
		['\u221299,90', '-99.90'],
		['+5', '5.00'],
		[',5', '0.50'],
		['5,', '5.00'],
		['0,000001', '0.000001'],
		// A single sign is the decimal sign, also before three digits.
		['1,000', '1.00'],
		['1.000', '1.00'],
		// Thousands grouped by the other sign, or by the same sign several times.
		['1.234.567,89', '1234567.89'],
		['1,234,567.89', '1234567.89'],
		['1.234.567', '1234567.00'],
		['1,234,567', '1234567.00'],
		['1 234 567,89', '1234567.89']
	])('%s', (typed, api) => {
		const amount = parseAmount(typed);
		expect(amount).not.toBeNull();
		expect(toApi(amount!)).toBe(api);
	});

	it.each([
		'',
		' ',
		'abc',
		'12x',
		'1,2,3',
		'1..2',
		'12,34,56',
		'1.2345678',
		'--1',
		'1-',
		'1,23.45,6',
		'1e3'
	])('"%s" is not an amount', (typed) => {
		expect(parseAmount(typed)).toBeNull();
	});
});

describe('amounts for people to read', () => {
	it('in Swedish', () => {
		expect(formatApi('1234567.89')).toBe('1\u00a0234\u00a0567,89');
		expect(formatApi('-98765.40')).toBe('\u221298\u00a0765,40');
		expect(formatApi('0')).toBe('0,00');
		expect(formatApi('999.5')).toBe('999,50');
		expect(formatApi('1000')).toBe('1\u00a0000,00');
		// More decimals than two are kept, not rounded away.
		expect(formatApi('1.125')).toBe('1,125');
	});

	it('in English', () => {
		expect(formatApi('1234567.89', { language: 'en' })).toBe('1,234,567.89');
		expect(formatApi('-0.5', { language: 'en' })).toBe('\u22120.50');
	});

	it('with the decimals asked for', () => {
		expect(formatAmount(fromApi('12'), { decimals: 0 })).toBe('12');
		expect(formatAmount(fromApi('12.5'), { decimals: 0 })).toBe('12,5');
	});

	it('is read back as the same amount', () => {
		for (const api of ['0.00', '1234567.89', '-98765.40', '0.000001'])
			for (const language of ['sv', 'en'] as const) {
				const shown = formatApi(api, { language });
				// English groups with commas: read as people in that language would type.
				const typed = language === 'en' ? shown.replace(/,/g, '') : shown;
				expect(toApi(parseAmount(typed)!)).toBe(api);
			}
	});
});

describe('sums', () => {
	it('add up exactly', () => {
		expect(toApi(sum(['0.10', '0.20', '-0.30', '1000000.01'].map(fromApi)))).toBe('1000000.01');
		expect(sum([])).toBe(0n);
	});
});
