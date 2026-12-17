// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import {
	bySection,
	fileAddress,
	isUsed,
	lastReturn,
	nextPeriod,
	periodName,
	reportedPeriods,
	type VatPeriod,
	type VatReportBox
} from './periods';

const period = (key: string, more: Partial<VatPeriod> = {}): VatPeriod => ({
	key,
	start: `${key.slice(0, 4)}-${key.slice(4)}-01`,
	end: `${key.slice(0, 4)}-${key.slice(4)}-28`,
	ended: true,
	state: 'open',
	to_pay: '0',
	returns: [],
	...more
});

const box = (
	number: string,
	section: VatReportBox['section'],
	more: Partial<VatReportBox> = {}
): VatReportBox => ({
	number,
	section,
	title: number,
	amount: '0.00',
	declared: '0',
	accounts: [],
	...more
});

/* The sign between the months and the spaces at it are the browser's. */
const plain = (text: string) => text.replace(/\s*–\s*/g, '–').replace(/\s/g, ' ');

describe('the name of a period', () => {
	it.each([
		['2026-03-01', '2026-03-31', 'mars 2026', 'March 2026'],
		['2026-01-01', '2026-03-31', 'januari–mars 2026', 'January–March 2026'],
		['2025-05-01', '2026-04-30', 'maj 2025–april 2026', 'May 2025–April 2026']
	])('%s to %s', (start, end, sv, en) => {
		expect(plain(periodName({ start, end }, 'sv'))).toBe(sv);
		expect(plain(periodName({ start, end }, 'en'))).toBe(en);
	});
});

describe('the boxes of a report', () => {
	it('are put under the parts of the form', () => {
		const parts = bySection([
			box('05', 'sales'),
			box('06', 'sales'),
			box('10', 'output'),
			box('48', 'input'),
			box('49', 'total'),
			box('50', 'import')
		]);
		expect(parts.map((part) => [part.section, part.boxes.map((one) => one.number)])).toEqual([
			['sales', ['05', '06']],
			['output', ['10']],
			['import', ['50']],
			['input', ['48']],
			['total', ['49']]
		]);
	});

	it('are used when they have an account or an amount, and the last one always', () => {
		expect(isUsed(box('05', 'sales'))).toBe(false);
		expect(isUsed(box('05', 'sales', { declared: '100' }))).toBe(true);
		expect(
			isUsed(
				box('05', 'sales', {
					accounts: [{ account: 'a', number: '3001', name: 'Sales', amount: '0.40' }]
				})
			)
		).toBe(true);
		expect(isUsed(box('49', 'total'))).toBe(true);
	});
});

describe('the periods', () => {
	const made = (number: number) => ({
		number,
		made_at: '2026-04-10T08:00:00Z',
		organisation_number: '556000-0000',
		sha256: '0'.repeat(64),
		boxes: []
	});
	const january = period('202601', { state: 'reported', returns: [made(1)] });
	const february = period('202602', { state: 'changed', returns: [made(1), made(2)] });
	const march = period('202603');
	const april = period('202604', { ended: false });

	it('to take care of is the first one that is not reported as the books are', () => {
		expect(nextPeriod([january, february, march, april])).toBe(february);
		expect(nextPeriod([january, march, april])).toBe(march);
		expect(nextPeriod([january, april])).toBe(april);
		expect(nextPeriod([january])).toBeUndefined();
		expect(nextPeriod([])).toBeUndefined();
	});

	it('that a voucher can belong to are those that are reported, the latest first', () => {
		expect(reportedPeriods([january, february, march, april])).toEqual([february, january]);
	});

	it('are declared by the last return', () => {
		expect(lastReturn(february)?.number).toBe(2);
		expect(lastReturn(march)).toBeUndefined();
	});

	it('have their files at the API', () => {
		expect(fileAddress('c1', '202601', 2)).toBe(
			'/api/v1/companies/c1/vat/periods/202601/file?return=2'
		);
		expect(fileAddress('c1', '202601')).toBe('/api/v1/companies/c1/vat/periods/202601/file');
	});
});
