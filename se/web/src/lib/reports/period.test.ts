// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import {
	fiscalYearOf,
	monthBefore,
	monthOf,
	postedParameter,
	readQuery,
	writeQuery
} from './period';

describe('the period of a report', () => {
	it('is a fiscal year, whenever the year starts', () => {
		expect(fiscalYearOf('2026-03-10', '01-01')).toEqual({ from: '2026-01-01', to: '2026-12-31' });
		expect(fiscalYearOf('2026-03-10', '07-01')).toEqual({ from: '2025-07-01', to: '2026-06-30' });
		expect(fiscalYearOf('2026-07-01', '07-01')).toEqual({ from: '2026-07-01', to: '2027-06-30' });
		// A year that starts in March ends on the last of February, leap year or not.
		expect(fiscalYearOf('2027-05-01', '03-01').to).toBe('2028-02-29');
		expect(fiscalYearOf('2026-05-01', '03-01').to).toBe('2027-02-28');
	});

	it('is a month, or the month before', () => {
		expect(monthOf('2026-02-10')).toEqual({ from: '2026-02-01', to: '2026-02-28' });
		expect(monthOf('2028-02-10').to).toBe('2028-02-29');
		expect(monthOf('2026-12-31')).toEqual({ from: '2026-12-01', to: '2026-12-31' });
		expect(monthBefore('2026-01-15')).toEqual({ from: '2025-12-01', to: '2025-12-31' });
		expect(monthBefore('2026-03-31')).toEqual({ from: '2026-02-01', to: '2026-02-28' });
	});

	it('is kept in the address, and read from it with care', () => {
		const fallback = { from: '2026-01-01', to: '2026-12-31' };
		const read = (text: string) => readQuery(new URLSearchParams(text), fallback);
		expect(read('')).toEqual({ ...fallback, drafts: false });
		expect(read('from=2026-02-01&to=2026-02-28&drafts=1')).toEqual({
			from: '2026-02-01',
			to: '2026-02-28',
			drafts: true
		});
		// Half a period, a date that is none, and a period that ends before it begins.
		expect(read('from=2026-02-01')).toEqual({ ...fallback, drafts: false });
		expect(read('from=2026-02-30&to=2026-03-01')).toEqual({ ...fallback, drafts: false });
		expect(read('from=2026-03-01&to=2026-02-01&drafts=yes')).toEqual({
			...fallback,
			drafts: false
		});

		const query = { from: '2026-02-01', to: '2026-02-28', drafts: true };
		expect(writeQuery(query)).toBe('?from=2026-02-01&to=2026-02-28&drafts=1');
		expect(writeQuery({ ...query, drafts: false }, { account: 'abc', all: '' })).toBe(
			'?from=2026-02-01&to=2026-02-28&account=abc'
		);
		expect(read(writeQuery(query).slice(1))).toEqual(query);
	});

	it('counts what is posted, unless drafts are asked for', () => {
		const period = { from: '2026-01-01', to: '2026-12-31' };
		expect(postedParameter({ ...period, drafts: false })).toEqual({ posted: true });
		expect(postedParameter({ ...period, drafts: true })).toEqual({});
	});
});
