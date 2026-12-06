// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { parseSearch } from './search';

describe('what is typed in the search field', () => {
	it('is a voucher number when it has a series, or says "#"', () => {
		const series = ['A', 'B2', 'LON'];
		expect(parseSearch('A 12', series)).toEqual({ voucher: 'A 12' });
		expect(parseSearch('a12', series)).toEqual({ voucher: 'A 12' });
		expect(parseSearch(' B2 7 ', series)).toEqual({ voucher: 'B2 7' });
		expect(parseSearch('lon3', series)).toEqual({ voucher: 'LON 3' });
		expect(parseSearch('#12', series)).toEqual({ voucher: '12' });
		expect(parseSearch('# 12')).toEqual({ voucher: '12' });
		// A word and a number is a text, unless the word is a series.
		expect(parseSearch('Februari 1', series)).toEqual({ text: 'Februari 1' });
		expect(parseSearch('C 12', series)).toEqual({ text: 'C 12' });
		expect(parseSearch('A 12')).toEqual({ text: 'A 12' });
	});

	it('is an amount when it is a number', () => {
		expect(parseSearch('12000')).toEqual({ amount: '12000.00' });
		expect(parseSearch('12 000,50')).toEqual({ amount: '12000.50' });
		expect(parseSearch('-99')).toEqual({ amount: '99.00' });
		expect(parseSearch('1.234,5')).toEqual({ amount: '1234.50' });
	});

	it('is a text otherwise', () => {
		expect(parseSearch('hyra')).toEqual({ text: 'hyra' });
		expect(parseSearch('Hyra januari 2026')).toEqual({ text: 'Hyra januari 2026' });
		expect(parseSearch('12 st pennor')).toEqual({ text: '12 st pennor' });
		// Two signs that are no amount: looked for as it stands.
		expect(parseSearch('1,2,3')).toEqual({ text: '1,2,3' });
		expect(parseSearch('åäö')).toEqual({ text: 'åäö' });
		expect(parseSearch('x'.repeat(300)).text).toHaveLength(200);
	});

	it('is nothing when nothing is typed', () => {
		expect(parseSearch('')).toEqual({});
		expect(parseSearch('   ')).toEqual({});
	});
});
