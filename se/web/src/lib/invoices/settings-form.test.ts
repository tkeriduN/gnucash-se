// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import type { Schemas } from '#lib/api/client.js';
import { settingsForm, toNewSettings } from './settings-form';

const numbers = { format: '{nr}', first: 1 };
const settings: Schemas['InvoiceSettings'] = {
	address: {},
	f_tax: true,
	pay_to: {},
	payment_days: 30,
	language: 'sv',
	round_total: false,
	late_interest: 'agreed',
	late_interest_rate: '12.5',
	reminder_fee: '60.00',
	late_compensation: true,
	reminder_days: 10,
	reference_rates: [{ from: '2027-01-01', rate: '2.25' }],
	invoice_numbers: numbers,
	customer_numbers: numbers,
	supplier_numbers: numbers,
	article_numbers: numbers,
	accounts: {},
	methods: [{ from: '2026-01-01', method: 'cash' }],
	numbers_begun: false,
	remarks: [],
	etag: 'e'
};

describe('the settings of the invoices', () => {
	it('are the same when nothing is changed', () => {
		const form = settingsForm(settings, [], 'sv');
		expect(form).toMatchObject({ late_interest_rate: '12,5', reminder_fee: '60,00' });
		expect(toNewSettings(form)).toMatchObject({
			late_interest: 'agreed',
			late_interest_rate: '12.50',
			reminder_fee: '60.00',
			late_compensation: true,
			reminder_days: 10,
			reference_rates: [{ from: '2027-01-01', rate: '2.25' }]
		});
	});

	it('have a rate only when one is agreed', () => {
		const form = settingsForm(settings, [], 'sv');
		form.late_interest = 'law';
		expect(toNewSettings(form)).toMatchObject({
			late_interest: 'law',
			late_interest_rate: undefined
		});
	});

	it('leave out a reference rate that was only added', () => {
		const form = settingsForm(settings, [], 'sv');
		form.reference_rates.push({ from: '', rate: '' });
		expect(toNewSettings(form)).toMatchObject({ reference_rates: [{ from: '2027-01-01' }] });
	});

	it('have a method from a day on, and none without a day', () => {
		const form = settingsForm(settings, [], 'sv');
		form.methods.push({ from: ' 2028-01-01 ', method: 'invoice' }, { from: '', method: 'cash' });
		expect(toNewSettings(form)).toMatchObject({
			methods: [
				{ from: '2026-01-01', method: 'cash' },
				{ from: '2028-01-01', method: 'invoice' }
			]
		});
	});

	it('name the field that is no number', () => {
		const form = settingsForm(settings, [], 'sv');
		form.reference_rates[0].rate = 'två';
		expect(toNewSettings(form)).toEqual({ field: 'reference_rates[0].rate' });
	});
});
