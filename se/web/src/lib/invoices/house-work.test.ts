// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import type { Schemas } from '#lib/api/client.js';
import {
	agencyField,
	agencyPaid,
	agencyRows,
	claimFile,
	claimGroups,
	lastDay,
	toAgencyPayment
} from './house-work';

const plain = (value: unknown): unknown => JSON.parse(JSON.stringify(value));

describe('what can be asked for', () => {
	const row = (invoice: string, kind: 'rot' | 'rut', year: number) =>
		({ invoice, kind, year }) as Schemas['HouseWorkClaimable']['invoices'][number];

	it('is by kind and year, the oldest first', () => {
		const groups = claimGroups({
			total: '0.00',
			invoices: [
				row('a', 'rut', 2027),
				row('b', 'rot', 2027),
				row('c', 'rut', 2026),
				row('d', 'rot', 2027)
			]
		});
		expect(groups.map((group) => group.key)).toEqual(['2026-rut', '2027-rot', '2027-rut']);
		expect(groups[1].rows.map((one) => one.invoice)).toEqual(['b', 'd']);
	});

	it('is asked for by the end of January the year after', () => {
		expect(lastDay(2026)).toBe('2027-01-31');
	});
});

describe('what the tax agency decided', () => {
	const one = (invoice: string, amount: string) =>
		({ invoice, number: invoice.toUpperCase(), amount }) as Schemas['HouseWorkCase'];
	const rows = agencyRows({
		cases: [one('a', '1500.00'), one('b', '700.00'), one('a', '1500.00')]
	} as Schemas['HouseWorkClaim']);

	it('is by invoice, whoever the buyers are', () => {
		expect(rows).toEqual([
			{ invoice: 'a', number: 'A', asked: '3000.00', amount: '' },
			{ invoice: 'b', number: 'B', asked: '700.00', amount: '' }
		]);
	});

	it('names only the invoices that something else was paid of', () => {
		const typed = [rows[0], { ...rows[1], amount: '500' }];
		const { payment, parts } = toAgencyPayment('k1', '2027-01-15', '', typed);
		expect(plain(payment)).toEqual({
			type: 'claim',
			claim: 'k1',
			date: '2027-01-15',
			parts: [{ invoice: 'b', amount: '500.00' }]
		});
		expect(agencyField('parts[0].amount', parts)).toBe('parts[1].amount');
		expect(agencyField('parts[0].invoice', parts)).toBe('parts[1].amount');
		expect(agencyField('account', parts)).toBe('account');
	});

	it('can be that something is paid back', () => {
		const back = toAgencyPayment('', '', '', [{ ...rows[0], amount: '1 000' }]);
		expect(plain(back.payment)).toEqual({
			type: 'repaid',
			parts: [{ invoice: 'a', amount: '1000.00' }]
		});
		expect(toAgencyPayment('', '', '', [{ ...rows[0], amount: 'x' }]).problems).toEqual([
			'parts[0].amount'
		]);
	});

	it('came to what it owes less, without what the customer owes instead', () => {
		const part = (amount: string, state: string) => ({ amount, state }) as Schemas['SettledPart'];
		expect(agencyPaid(part('0.00', '3000.00'))).toBe('3000.00');
		expect(agencyPaid(part('-1000.00', '3000.00'))).toBe('2000.00');
		expect(agencyPaid(part('-400.00', '-600.00'))).toBe('-1000.00');
	});
});

it('the file has an address of its own', () => {
	expect(claimFile('c 1', 'k/1')).toBe('/api/v1/companies/c%201/house-work/claims/k%2F1/file');
});
