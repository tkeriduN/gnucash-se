// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { emptyPayment, paymentField, toNewPayment } from './payment';

const sent = (value: unknown): unknown => JSON.parse(JSON.stringify(value));

describe('a payment that is typed', () => {
	it('is of the invoices that are chosen', () => {
		const form = emptyPayment('payment', ['i1', 'i2', 'i3']);
		form.parts[1].chosen = false;
		form.parts[2].amount = '1 000,50';
		form.amount = '2000';
		form.charge = '12,5';
		const { payment, parts, problems } = toNewPayment(form);
		expect(problems).toEqual([]);
		expect(parts).toEqual([0, 2]);
		expect(sent(payment)).toEqual({
			type: 'payment',
			amount: '2000.00',
			charge: '12.50',
			parts: [{ invoice: 'i1' }, { invoice: 'i3', amount: '1000.50' }]
		});
		expect(paymentField('parts[1].amount', parts)).toBe('parts[2].amount');
		expect(paymentField('parts[7].amount', parts)).toBe('parts');
		expect(paymentField('amount', parts)).toBe('amount');
	});

	it('has only what goes with its kind', () => {
		const form = {
			...emptyPayment('linked', ['i1']),
			voucher: 'v1',
			amount: '5',
			date: '2026-01-02'
		};
		expect(sent(toNewPayment(form).payment)).toEqual({
			type: 'linked',
			voucher: 'v1',
			parts: [{ invoice: 'i1' }]
		});
		expect(sent(toNewPayment({ ...form, type: 'loss' }).payment)).toEqual({
			type: 'loss',
			date: '2026-01-02',
			parts: [{ invoice: 'i1' }]
		});
	});

	it('says which field is no number', () => {
		const form = emptyPayment('payment', ['i1']);
		form.amount = 'allt';
		form.parts[0].amount = 'x';
		expect(toNewPayment(form).problems).toEqual(['amount', 'parts[0].amount']);
	});
});
