// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import type { Schemas } from '#lib/api/client.js';
import {
	billOf,
	emptyBill,
	emptyBillLine,
	isChangeable,
	isPayable,
	payTo,
	toNewBill,
	usualPurchaseVat
} from './supplier-invoice';

const sent = (value: unknown): unknown => JSON.parse(JSON.stringify(value));

const bill = (more: Partial<Schemas['SupplierInvoice']> = {}): Schemas['SupplierInvoice'] => ({
	id: 'b1',
	serial: 1,
	supplier: 's1',
	credit: false,
	existing: false,
	voided: false,
	number: 'A-17',
	date: '2026-03-01',
	total: '1250.00',
	lines: [{ account: 'a1', text: 'Hyra', amount: '1000.00', vat: '25' }],
	pay_to: {},
	pay_to_changed: false,
	worked_out: { cash: false, amounts: { lines: [] }, posting: [], hindrances: [], remarks: [] },
	documents: [],
	made_at: '2026-03-02T08:00:00Z',
	credit_notes: [],
	open: '1250.00',
	settled: [],
	etag: 'e1',
	...more
});

describe('an invoice from a supplier that is typed', () => {
	it('is sent without the lines that say nothing', () => {
		const form = emptyBill('s1');
		form.number = ' A-17 ';
		form.date = '2026-03-01';
		form.total = '1 250,50';
		form.lines[0].account = 'a1';
		form.lines[0].vat = '25';
		form.lines.push({ ...emptyBillLine(), vat: '25' });
		form.lines.push({ ...emptyBillLine(), account: 'a2', amount: '100', vat_amount: '12,5' });
		const { bill: content, keys, problems } = toNewBill(form);
		expect(problems).toEqual([]);
		expect(keys).toEqual([form.lines[0].key, form.lines[2].key]);
		expect(sent(content)).toEqual({
			supplier: 's1',
			number: 'A-17',
			date: '2026-03-01',
			total: '1250.50',
			lines: [
				{ account: 'a1', vat: '25' },
				{ account: 'a2', amount: '100.00', vat_amount: '12.50' }
			]
		});
	});

	it('credits an invoice, and is not due, only as a credit note', () => {
		const form = { ...emptyBill('s1'), credits: 'b1', due: '2026-04-01' };
		expect(toNewBill(form).bill).toMatchObject({ due: '2026-04-01', credits: undefined });
		expect(toNewBill({ ...form, credit: true }).bill).toMatchObject({
			due: undefined,
			credits: 'b1'
		});
	});

	it('says which fields are no numbers', () => {
		const form = { ...emptyBill('s1'), total: 'mycket' };
		form.lines[0].amount = 'x';
		expect(toNewBill(form).problems).toEqual(['total', `lines[${form.lines[0].key}].amount`]);
	});

	it('is the same when it is read again', () => {
		const form = billOf(bill(), 'sv');
		expect(form.total).toBe('1250,00');
		expect(sent(toNewBill(form).bill)).toEqual({
			supplier: 's1',
			number: 'A-17',
			date: '2026-03-01',
			total: '1250.00',
			lines: [{ account: 'a1', text: 'Hyra', amount: '1000.00', vat: '25' }]
		});
	});
});

describe('what can be done with one', () => {
	it('is changed until its voucher is posted or something settles it', () => {
		expect(isChangeable(bill())).toBe(true);
		expect(isChangeable(bill({ voucher_label: 'A 12' }))).toBe(false);
		expect(isChangeable(bill({ existing: true }))).toBe(false);
		expect(
			isChangeable(
				bill({ settled: [{ id: 'p1', type: 'payment', date: '2026-03-20', amount: '1.00' }] })
			)
		).toBe(false);
	});

	it('is paid with others when it is in the currency of the company', () => {
		const row = { ...bill(), date: '2026-03-01', total: '1250.00', currency: 'SEK' };
		expect(isPayable(row, 'SEK')).toBe(true);
		expect(isPayable({ ...row, currency: 'EUR' }, 'SEK')).toBe(false);
		expect(isPayable({ ...row, credit: true }, 'SEK')).toBe(false);
		expect(isPayable({ ...row, open: '0.00' }, 'SEK')).toBe(false);
	});

	it('says how the supplier is paid', () => {
		expect(payTo({ bankgiro: '991-2346', iban: 'SE1' })).toBe('Bankgiro 991-2346');
		expect(payTo({ plusgiro: '12-3' })).toBe('Plusgiro 12-3');
		expect(payTo({ iban: 'SE1' })).toBe('IBAN SE1');
		expect(payTo({})).toBe('');
	});
});

it('the VAT of a new line is that of the line before, or of the supplier', () => {
	const purchases = [
		{ code: '25', title: '25 %', rate: 25, reverse: false, taxed: 'domestic' as const },
		{ code: 'eu-goods', title: 'EU', rate: 25, reverse: true, taxed: 'eu' as const }
	];
	expect(usualPurchaseVat([], purchases, 'eu')).toBe('eu-goods');
	expect(usualPurchaseVat([{ ...emptyBillLine(), vat: '12' }], purchases, 'eu')).toBe('12');
	expect(usualPurchaseVat([], purchases, 'import')).toBe('');
});
