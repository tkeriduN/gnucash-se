// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Schemas } from '#lib/api/client.js';
import { formatAmount, fromApi } from '#lib/money.js';
import { numbers, word } from './typed';

/**
 * An invoice as it is typed: every field is the text that stands in it.
 * The names are those of the API, so that what the server says is wrong
 * with a field is shown at that field. What the invoice comes to is not
 * reckoned here: the server answers that (calculateInvoice).
 */
export type LineForm = {
	/** Tells the lines apart while they are moved and removed. */
	key: number;
	article: string;
	text: string;
	quantity: string;
	unit: string;
	price: string;
	discount: string;
	vat: string;
	account: string;
	/** Of a credit note: which line of the invoice it credits, from 1. */
	credits?: number;
	/** Of a credit note: an amount of the line, instead of a quantity. */
	amount: string;
	/** With ROT or RUT: what it is for, the kind of work, and how long. */
	cost: '' | 'labour' | 'material';
	work: string;
	hours: string;
};

/** Someone who gets a tax reduction for the work. */
export type BuyerForm = {
	key: number;
	name: string;
	personal_number: string;
	amount: string;
};

export type InvoiceForm = {
	customer: string;
	credit: boolean;
	credits: string;
	credits_text: string;
	date: string;
	delivered_from: string;
	delivered: string;
	due: string;
	payment_days: string;
	language: '' | 'sv' | 'en';
	currency: string;
	rate: string;
	prices_with_vat: boolean;
	your_reference: string;
	our_reference: string;
	order: string;
	text: string;
	exempt_note: string;
	/** ROT or RUT. A credit note has that of the invoice it credits. */
	house_work: '' | 'rot' | 'rut';
	property: string;
	association: string;
	apartment: string;
	/** Nobody: the customer gets all of it. */
	buyers: BuyerForm[];
	lines: LineForm[];
};

/** What is wrong with a field before the server is asked. */
export type Problem = { field: string; code: 'number' | 'days' };

let lastKey = 0;

export function emptyLine(): LineForm {
	return {
		key: ++lastKey,
		article: '',
		text: '',
		quantity: '',
		unit: '',
		price: '',
		discount: '',
		vat: '',
		account: '',
		amount: '',
		cost: '',
		work: '',
		hours: ''
	};
}

export function emptyBuyer(name = '', personal_number = ''): BuyerForm {
	return { key: ++lastKey, name, personal_number, amount: '' };
}

export function emptyInvoice(customer = ''): InvoiceForm {
	return {
		customer,
		credit: false,
		credits: '',
		credits_text: '',
		date: '',
		delivered_from: '',
		delivered: '',
		due: '',
		payment_days: '',
		language: '',
		currency: '',
		rate: '',
		prices_with_vat: false,
		your_reference: '',
		our_reference: '',
		order: '',
		text: '',
		exempt_note: '',
		house_work: '',
		property: '',
		association: '',
		apartment: '',
		buyers: [],
		lines: [emptyLine()]
	};
}

/** A number of the API as it is written in a field: "1200.50" is
 *  "1200,50" in Swedish. Not grouped, so that it is easy to change. */
export function typedNumber(text: string | undefined, language: 'sv' | 'en', decimals = 0): string {
	if (!text) return '';
	return formatAmount(fromApi(text), { language, decimals })
		.replace(language === 'sv' ? /\u00a0/g : /,/g, '')
		.replace('\u2212', '-');
}

/** A price: whole kronor stay whole, and öre have two decimals. */
function typedPrice(text: string | undefined, language: 'sv' | 'en'): string {
	return text ? typedNumber(text, language, /\.0*$|^[^.]*$/.test(text) ? 0 : 2) : '';
}

export function formOf(invoice: Schemas['Invoice'], language: 'sv' | 'en'): InvoiceForm {
	const form: InvoiceForm = {
		customer: invoice.customer ?? '',
		credit: invoice.credit,
		credits: invoice.credits ?? '',
		credits_text: invoice.credits_text ?? '',
		date: invoice.date ?? '',
		delivered_from: invoice.delivered_from ?? '',
		delivered: invoice.delivered ?? '',
		due: invoice.due ?? '',
		payment_days: invoice.payment_days === undefined ? '' : String(invoice.payment_days),
		language: invoice.language ?? '',
		currency: invoice.currency ?? '',
		rate: typedNumber(invoice.rate, language),
		prices_with_vat: invoice.prices_with_vat,
		your_reference: invoice.your_reference ?? '',
		our_reference: invoice.our_reference ?? '',
		order: invoice.order ?? '',
		text: invoice.text ?? '',
		exempt_note: invoice.exempt_note ?? '',
		house_work: invoice.house_work?.kind ?? '',
		property: invoice.house_work?.property ?? '',
		association: invoice.house_work?.association ?? '',
		apartment: invoice.house_work?.apartment ?? '',
		buyers: (invoice.house_work?.buyers ?? []).map((buyer) => ({
			key: ++lastKey,
			name: buyer.name ?? '',
			personal_number: buyer.personal_number ?? '',
			amount: typedNumber(buyer.amount, language)
		})),
		lines: invoice.lines.map((line) => ({
			key: ++lastKey,
			article: line.article ?? '',
			text: line.text ?? '',
			quantity: typedNumber(line.quantity, language),
			unit: line.unit ?? '',
			price: typedPrice(line.price, language),
			discount: typedNumber(line.discount, language),
			vat: line.vat ?? '',
			account: line.account ?? '',
			credits: line.credits,
			amount: typedPrice(line.amount, language),
			cost: line.cost === 'labour' || line.cost === 'material' ? line.cost : '',
			work: line.work ?? '',
			hours: typedNumber(line.hours, language)
		}))
	};
	if (form.lines.length === 0 && !form.credits) form.lines.push(emptyLine());
	return form;
}

/** Whether there is anything on the line that the invoice should have. */
export function isBlank(line: LineForm): boolean {
	return (
		line.credits === undefined &&
		![line.article, line.text, line.quantity, line.unit, line.price, line.discount, line.account]
			.concat(line.amount)
			.some((text) => text.trim() !== '')
	);
}

/** The invoice for the server. A line with nothing on it is left out;
 *  @a keys says which line of the form each of the others is. */
export function toNewInvoice(form: InvoiceForm): {
	invoice: Schemas['NewInvoice'];
	keys: number[];
	problems: Problem[];
} {
	const problems: Problem[] = [];
	const number = numbers((field) => problems.push({ field, code: 'number' }));

	let days: number | undefined;
	if (form.payment_days.trim() !== '') {
		if (/^\d{1,3}$/.test(form.payment_days.trim())) days = Number(form.payment_days);
		else problems.push({ field: 'payment_days', code: 'days' });
	}
	const lines = form.lines.filter((line) => !isBlank(line));
	const houseWork = form.credit ? '' : form.house_work;
	const rot = houseWork === 'rot';
	const invoice: Schemas['NewInvoice'] = {
		customer: word(form.customer),
		credit: form.credit || undefined,
		credits: word(form.credits),
		credits_text: word(form.credits_text),
		date: word(form.date),
		delivered_from: word(form.delivered_from),
		delivered: word(form.delivered),
		due: word(form.due),
		payment_days: days,
		language: form.language || undefined,
		currency: word(form.currency)?.toUpperCase(),
		rate: number(form.rate, 'rate'),
		prices_with_vat: form.prices_with_vat || undefined,
		your_reference: word(form.your_reference),
		our_reference: word(form.our_reference),
		order: word(form.order),
		text: word(form.text),
		exempt_note: word(form.exempt_note),
		house_work: houseWork
			? {
					kind: houseWork,
					property: rot ? word(form.property) : undefined,
					association: rot ? word(form.association) : undefined,
					apartment: rot ? word(form.apartment) : undefined,
					buyers:
						form.buyers.length > 0
							? form.buyers.map((buyer, index) => ({
									name: word(buyer.name),
									personal_number: word(buyer.personal_number),
									amount: number(buyer.amount, `house_work.buyers[${index}].amount`)
								}))
							: undefined
				}
			: undefined,
		lines: lines.map((line) => {
			const at = `lines[${line.key}]`;
			// Of a credit note the rest is that of the line it credits.
			if (line.credits !== undefined)
				return {
					credits: line.credits,
					quantity: number(line.quantity, `${at}.quantity`),
					amount: number(line.amount, `${at}.amount`),
					text: word(line.text)
				};
			return {
				article: word(line.article),
				text: word(line.text),
				quantity: number(line.quantity, `${at}.quantity`),
				unit: word(line.unit),
				price: number(line.price, `${at}.price`),
				discount: number(line.discount, `${at}.discount`),
				vat: word(line.vat),
				account: word(line.account),
				...(houseWork && line.cost
					? {
							cost: line.cost,
							work: word(line.work),
							hours: line.cost === 'labour' ? number(line.hours, `${at}.hours`) : undefined
						}
					: {})
			};
		})
	};
	return { invoice, keys: lines.map((line) => line.key), problems };
}

/** The field of the form that the server means: its lines are counted as
 *  they were sent, those of the form by their keys. What is wrong with the
 *  buyer when none is named (@a buyers) is wrong with the customer. */
export function formField(field: string, keys: readonly number[], buyers = 0): string {
	if (buyers === 0 && field.startsWith('house_work.buyers[')) return 'customer';
	const match = /^lines\[(\d+)\](.*)$/.exec(field);
	if (!match) return field;
	const key = keys[Number(match[1])];
	return key === undefined ? 'lines' : `lines[${key}]${match[2]}`;
}

/** The line filled in from the article. What the customer pays VAT as
 *  goes before the VAT of the article, which is for sales in Sweden. */
export function withArticle(
	line: LineForm,
	article: Schemas['Article'],
	sales: readonly Schemas['InvoiceRules']['sales'][number][],
	taxed: string,
	language: 'sv' | 'en'
): LineForm {
	const other = sales.find(
		(sale) => sale.taxed === taxed && (!sale.kind || sale.kind === article.kind)
	);
	return {
		...line,
		article: article.id,
		text: article.text ? `${article.name}\n${article.text}` : article.name,
		quantity: line.quantity || '1',
		unit: article.unit ?? '',
		price: typedPrice(article.price, language),
		vat: taxed === 'domestic' || !other ? article.vat : other.code,
		// The account of the article is that of a sale in Sweden.
		account: taxed === 'domestic' ? (article.account ?? '') : ''
	};
}

/** Whether the quantity is hours already, as the server reads the unit. */
export function isHours(unit: string): boolean {
	return /^(h|tim|timme|timmar|hours?|hrs)\.?$/i.test(unit.trim());
}

/** The VAT that a new line starts with: that of the line before, or the
 *  first that goes with the customer. */
export function usualVat(
	lines: readonly LineForm[],
	sales: readonly Schemas['InvoiceRules']['sales'][number][],
	taxed: string
): string {
	const before = lines.findLast((line) => line.vat !== '');
	if (before) return before.vat;
	return sales.find((sale) => sale.taxed === taxed)?.code ?? '';
}

/** How an invoice stands, for the list and at the top of it. */
export type Standing =
	'draft' | 'open' | 'partly' | 'overdue' | 'settled' | 'overpaid' | 'credit-open';

export function standing(
	row: Pick<Schemas['InvoiceRow'], 'state' | 'credit' | 'open' | 'total' | 'to_pay' | 'due'>,
	today: string
): Standing {
	if (row.state === 'draft') return 'draft';
	const open = fromApi(row.open ?? '0');
	if (open === 0n) return 'settled';
	if (row.credit) return 'credit-open';
	if (open < 0n) return 'overpaid';
	if (row.due && row.due < today) return 'overdue';
	const whole = row.to_pay ?? row.total;
	return whole !== undefined && open < fromApi(whole) ? 'partly' : 'open';
}
