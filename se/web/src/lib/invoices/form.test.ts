// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import type { Schemas } from '#lib/api/client.js';
import {
	emptyBuyer,
	emptyInvoice,
	emptyLine,
	formField,
	formOf,
	isBlank,
	isHours,
	standing,
	toNewInvoice,
	typedNumber,
	usualVat,
	withArticle
} from './form';

const sales: Schemas['InvoiceRules']['sales'] = [
	{ code: '25', title: '25 %', rate: 25, taxed: 'domestic', buyer_vat: false },
	{ code: 'eu-goods', title: 'Vara', rate: 0, taxed: 'eu', kind: 'goods', buyer_vat: true },
	{ code: 'eu-services', title: 'Tjänst', rate: 0, taxed: 'eu', kind: 'service', buyer_vat: true }
];

const article: Schemas['Article'] = {
	id: 'a1',
	number: '10',
	name: 'Rådgivning',
	text: 'Per timme',
	kind: 'service',
	unit: 'tim',
	price: '1200.00',
	vat: '25',
	account: 'k3041',
	hidden: false,
	etag: 'e'
};

describe('an invoice with ROT or RUT', () => {
	const typed = () => {
		const form = emptyInvoice('c1');
		form.house_work = 'rot';
		form.property = ' NYBY 1:1 ';
		Object.assign(form.lines[0], { text: 'Bygge', cost: 'labour', work: 'BYGG', hours: '10,5' });
		form.lines.push({ ...emptyLine(), text: 'Virke', cost: 'material', work: 'BYGG', hours: '3' });
		form.lines.push({ ...emptyLine(), text: 'Resa', work: 'EL' });
		return form;
	};
	const sent = (form: ReturnType<typeof typed>) =>
		JSON.parse(JSON.stringify(toNewInvoice(form).invoice)) as Schemas['NewInvoice'];

	it('says what each line is for', () => {
		const invoice = sent(typed());
		expect(invoice.house_work).toEqual({ kind: 'rot', property: 'NYBY 1:1' });
		expect(invoice.lines).toEqual([
			{ text: 'Bygge', cost: 'labour', work: 'BYGG', hours: '10.50' },
			{ text: 'Virke', cost: 'material', work: 'BYGG' },
			{ text: 'Resa' }
		]);
	});

	it('names the buyers when they are several', () => {
		const form = typed();
		form.house_work = 'rut';
		form.buyers = [emptyBuyer('Eva', '811218-9876'), { ...emptyBuyer('Bo'), amount: 'x' }];
		expect(sent(form).house_work).toEqual({
			kind: 'rut',
			buyers: [{ name: 'Eva', personal_number: '811218-9876' }, { name: 'Bo' }]
		});
		expect(toNewInvoice(form).problems).toEqual([
			{ field: 'house_work.buyers[1].amount', code: 'number' }
		]);
	});

	it('has none on a credit note, or when there is no deduction', () => {
		for (const more of [{ credit: true }, { house_work: '' as const }]) {
			const invoice = sent(Object.assign(typed(), more));
			expect(invoice.house_work).toBeUndefined();
			expect(invoice.lines?.[0]).toEqual({ text: 'Bygge' });
		}
	});

	it('shows what is wrong with the only buyer at the customer', () => {
		const field = 'house_work.buyers[0].personal_number';
		expect(formField(field, [])).toBe('customer');
		expect(formField(field, [], 2)).toBe(field);
	});

	it('knows a unit that is hours', () => {
		expect(['h', 'tim', 'Tim.', ' timmar ', 'hours'].every(isHours)).toBe(true);
		expect(['st', '', 'thimble'].some(isHours)).toBe(false);
	});
});

describe('an invoice that is typed', () => {
	it('is sent as the numbers that were meant', () => {
		const form = emptyInvoice('c1');
		Object.assign(form.lines[0], {
			text: ' Stolar ',
			quantity: '2,5',
			price: '1 200,50',
			discount: '10',
			vat: '25'
		});
		form.lines.push(emptyLine());
		form.payment_days = '14';
		form.currency = 'eur';
		form.rate = '11,2345';
		const { invoice, keys, problems } = toNewInvoice(form);
		expect(problems).toEqual([]);
		expect(keys).toEqual([form.lines[0].key]);
		expect(JSON.parse(JSON.stringify(invoice))).toEqual({
			customer: 'c1',
			payment_days: 14,
			currency: 'EUR',
			rate: '11.2345',
			lines: [{ text: 'Stolar', quantity: '2.50', price: '1200.50', discount: '10.00', vat: '25' }]
		});
	});

	it('says which field is no number', () => {
		const form = emptyInvoice();
		form.lines[0].price = 'tolv';
		form.payment_days = '-3';
		const at = `lines[${form.lines[0].key}].price`;
		expect(toNewInvoice(form).problems).toEqual([
			{ field: 'payment_days', code: 'days' },
			{ field: at, code: 'number' }
		]);
	});

	it('knows the line that the server means', () => {
		expect(formField('lines[1].vat', [7, 9])).toBe('lines[9].vat');
		expect(formField('lines[5].vat', [7, 9])).toBe('lines');
		expect(formField('rate', [7])).toBe('rate');
	});

	it('is the same when it is read again', () => {
		const sent: Schemas['Invoice'] = {
			id: 'i1',
			state: 'draft',
			existing: false,
			credit: false,
			prices_with_vat: false,
			lines: [{ text: 'Stolar', quantity: '2', price: '1200.50', vat: '25' }, { text: 'Tack' }],
			worked_out: {
				cash: false,
				amounts: { lines: [], vat: [], total: '0.00' },
				hindrances: [],
				remarks: []
			},
			credit_notes: [],
			settled: [],
			deliveries: [],
			reminders: [],
			etag: 'e'
		};
		const form = formOf(sent, 'sv');
		expect(form.lines[0]).toMatchObject({ quantity: '2', price: '1200,50' });
		expect(formOf(sent, 'en').lines[0].price).toBe('1200.50');
		expect(isBlank(form.lines[1])).toBe(false);
		expect(toNewInvoice(form).invoice.lines).toHaveLength(2);
	});

	it('sends of a credit note only what can be said of it', () => {
		const form = { ...emptyInvoice('c1'), credit: true, credits: 'i1' };
		form.lines = [{ ...emptyLine(), credits: 2, quantity: '1', price: '99', vat: '25' }];
		expect(JSON.parse(JSON.stringify(toNewInvoice(form).invoice.lines))).toEqual([
			{ credits: 2, quantity: '1.00' }
		]);
	});
});

describe('a line', () => {
	it('is filled in from an article', () => {
		const line = withArticle(emptyLine(), article, sales, 'domestic', 'sv');
		expect(line).toMatchObject({
			article: 'a1',
			text: 'Rådgivning\nPer timme',
			quantity: '1',
			unit: 'tim',
			price: '1200',
			vat: '25',
			account: 'k3041'
		});
	});

	it('is taxed as the customer is', () => {
		const line = withArticle(emptyLine(), article, sales, 'eu', 'sv');
		expect(line).toMatchObject({ vat: 'eu-services', account: '' });
		expect(usualVat([], sales, 'eu')).toBe('eu-goods');
		expect(usualVat([{ ...emptyLine(), vat: '25' }, emptyLine()], sales, 'eu')).toBe('25');
	});

	it('shows numbers as they are typed', () => {
		expect(typedNumber('1234567.5', 'sv', 2)).toBe('1234567,50');
		expect(typedNumber('1234567.5', 'en', 2)).toBe('1234567.50');
		expect(typedNumber('-2.00', 'sv')).toBe('-2');
		expect(typedNumber(undefined, 'sv')).toBe('');
	});
});

describe('how an invoice stands', () => {
	const issued = { state: 'issued', credit: false, total: '100.00', due: '2026-05-10' } as const;
	it('is said by what is open and when it is due', () => {
		expect(standing({ state: 'draft', credit: false }, '2026-05-01')).toBe('draft');
		expect(standing({ ...issued, open: '100.00' }, '2026-05-10')).toBe('open');
		expect(standing({ ...issued, open: '40.00' }, '2026-05-10')).toBe('partly');
		expect(standing({ ...issued, open: '40.00' }, '2026-05-11')).toBe('overdue');
		expect(standing({ ...issued, open: '0.00' }, '2026-05-11')).toBe('settled');
		expect(standing({ ...issued, open: '-5.00' }, '2026-05-11')).toBe('overpaid');
		expect(standing({ ...issued, credit: true, open: '5.00' }, '2026-05-11')).toBe('credit-open');
	});
});
