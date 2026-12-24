// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Schemas } from '#lib/api/client.js';
import { formatApi } from '#lib/money.js';
import { daysOf } from './party-form';
import { numbers as reading } from './typed';

type Numbers = { format: string; first: string };

/** The settings of the invoicing as they are typed, by the names of the
 *  API; those of a part with a dot before them. */
export type SettingsForm = {
	'address.street': string;
	'address.postal_code': string;
	'address.city': string;
	'address.country': string;
	seat: string;
	vat_number: string;
	f_tax: boolean;
	email: string;
	phone: string;
	website: string;
	'pay_to.bankgiro': string;
	'pay_to.plusgiro': string;
	'pay_to.iban': string;
	'pay_to.bic': string;
	payment_days: string;
	language: string;
	text: string;
	round_total: boolean;
	late_interest: string;
	late_interest_rate: string;
	reminder_fee: string;
	late_compensation: boolean;
	reminder_days: string;
	/** Those of the company's own. */
	reference_rates: { from: string; rate: string }[];
	invoice_series: string;
	payment_series: string;
	supplier_invoice_series: string;
	invoice_numbers: Numbers;
	customer_numbers: Numbers;
	supplier_numbers: Numbers;
	article_numbers: Numbers;
	/** From when invoices are entered in the books in another way. */
	methods: { from: string; method: string }[];
	/** By the key of the rule; "" for the account of the rule. */
	accounts: Record<string, string>;
};

const typed = (numbers: Schemas['NumberSeries']): Numbers => ({
	format: numbers.format,
	first: String(numbers.first)
});

/** With a place for each account that the rules (by their keys) name. */
export function settingsForm(
	settings: Schemas['InvoiceSettings'],
	keys: string[],
	language: 'sv' | 'en'
): SettingsForm {
	const shown = (text: string | undefined, decimals: number) =>
		text ? formatApi(text, { language, decimals }) : '';
	return {
		'address.street': settings.address.street ?? '',
		'address.postal_code': settings.address.postal_code ?? '',
		'address.city': settings.address.city ?? '',
		'address.country': settings.address.country ?? '',
		seat: settings.seat ?? '',
		vat_number: settings.vat_number ?? '',
		f_tax: settings.f_tax,
		email: settings.email ?? '',
		phone: settings.phone ?? '',
		website: settings.website ?? '',
		'pay_to.bankgiro': settings.pay_to.bankgiro ?? '',
		'pay_to.plusgiro': settings.pay_to.plusgiro ?? '',
		'pay_to.iban': settings.pay_to.iban ?? '',
		'pay_to.bic': settings.pay_to.bic ?? '',
		payment_days: String(settings.payment_days),
		language: settings.language,
		text: settings.text ?? '',
		round_total: settings.round_total,
		late_interest: settings.late_interest,
		late_interest_rate: shown(settings.late_interest_rate, 0),
		reminder_fee: shown(settings.reminder_fee, 2),
		late_compensation: settings.late_compensation ?? false,
		reminder_days: String(settings.reminder_days),
		reference_rates: settings.reference_rates.map(({ from, rate }) => ({
			from,
			rate: shown(rate, 0)
		})),
		invoice_series: settings.invoice_series ?? '',
		payment_series: settings.payment_series ?? '',
		supplier_invoice_series: settings.supplier_invoice_series ?? '',
		invoice_numbers: typed(settings.invoice_numbers),
		customer_numbers: typed(settings.customer_numbers),
		supplier_numbers: typed(settings.supplier_numbers),
		article_numbers: typed(settings.article_numbers),
		methods: settings.methods.map(({ from, method }) => ({ from, method })),
		accounts: Object.fromEntries(keys.map((key) => [key, settings.accounts?.[key] ?? '']))
	};
}

/** The settings for the server, or the field that is no number. */
export function toNewSettings(
	form: SettingsForm
): Schemas['NewInvoiceSettings'] | { field: string } {
	const word = (text: string) => text.trim() || undefined;
	const days = daysOf(form.payment_days);
	if (days === null) return { field: 'payment_days' };
	const reminderDays = daysOf(form.reminder_days);
	if (reminderDays === null) return { field: 'reminder_days' };
	const wrong: string[] = [];
	const number = reading((field) => wrong.push(field));
	const agreed = form.late_interest === 'agreed';
	const rate = agreed ? number(form.late_interest_rate, 'late_interest_rate') : undefined;
	const fee = number(form.reminder_fee, 'reminder_fee');
	const rates = form.reference_rates.map((one, index) => ({
		from: one.from.trim(),
		rate: number(one.rate, `reference_rates[${index}].rate`) ?? ''
	}));
	if (wrong.length > 0) return { field: wrong[0] };
	const numbers: Partial<Record<string, Schemas['NumberSeries']>> = {};
	for (const name of [
		'invoice_numbers',
		'customer_numbers',
		'supplier_numbers',
		'article_numbers'
	] as const) {
		const first = form[name].first.trim();
		if (!/^[1-9]\d{0,8}$/.test(first)) return { field: `${name}.first` };
		numbers[name] = { format: form[name].format, first: Number(first) };
	}
	return {
		address: {
			street: word(form['address.street']),
			postal_code: word(form['address.postal_code']),
			city: word(form['address.city']),
			country: word(form['address.country'])?.toUpperCase()
		},
		seat: word(form.seat),
		vat_number: word(form.vat_number),
		f_tax: form.f_tax,
		email: word(form.email),
		phone: word(form.phone),
		website: word(form.website),
		pay_to: {
			bankgiro: word(form['pay_to.bankgiro']),
			plusgiro: word(form['pay_to.plusgiro']),
			iban: word(form['pay_to.iban']),
			bic: word(form['pay_to.bic'])
		},
		payment_days: days,
		language: form.language === 'en' ? 'en' : 'sv',
		text: word(form.text),
		round_total: form.round_total,
		late_interest: agreed ? 'agreed' : form.late_interest === 'none' ? 'none' : 'law',
		late_interest_rate: rate,
		reminder_fee: fee,
		late_compensation: form.late_compensation,
		reminder_days: reminderDays,
		// One without anything in it was only added.
		reference_rates: rates.filter((one) => one.from || one.rate),
		invoice_series: word(form.invoice_series),
		payment_series: word(form.payment_series),
		supplier_invoice_series: word(form.supplier_invoice_series),
		...numbers,
		methods: form.methods
			.filter((one) => one.from.trim())
			.map((one) => ({
				from: one.from.trim(),
				method: one.method === 'cash' ? ('cash' as const) : ('invoice' as const)
			})),
		accounts: Object.fromEntries(
			Object.entries(form.accounts).filter(([, account]) => account !== '')
		)
	};
}
