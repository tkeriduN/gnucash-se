// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Schemas } from '#lib/api/client.js';
import { fromApi } from '#lib/money.js';
import { typedNumber } from './form';
import { numbers, word } from './typed';

/**
 * An invoice from a supplier as it is typed: every field is the text that
 * stands in it, by the names of the API. How it would be posted is asked
 * of the server (calculateSupplierInvoice).
 */
export type BillLineForm = {
	key: number;
	account: string;
	text: string;
	/** Without VAT; empty on one line: what is left of the total. */
	amount: string;
	vat: string;
	vat_amount: string;
};

export type BillForm = {
	supplier: string;
	credit: boolean;
	credits: string;
	number: string;
	date: string;
	booked: string;
	due: string;
	reference: string;
	currency: string;
	rate: string;
	total: string;
	note: string;
	lines: BillLineForm[];
};

let lastKey = 0;

export const emptyBillLine = (): BillLineForm => ({
	key: ++lastKey,
	account: '',
	text: '',
	amount: '',
	vat: '',
	vat_amount: ''
});

export const emptyBill = (supplier = ''): BillForm => ({
	supplier,
	credit: false,
	credits: '',
	number: '',
	date: '',
	booked: '',
	due: '',
	reference: '',
	currency: '',
	rate: '',
	total: '',
	note: '',
	lines: [emptyBillLine()]
});

/** One that has been entered, to be changed. */
export function billOf(bill: Schemas['SupplierInvoice'], language: 'sv' | 'en'): BillForm {
	const amount = (text: string | undefined) => typedNumber(text, language, 2);
	return {
		supplier: bill.supplier,
		credit: bill.credit,
		credits: bill.credits ?? '',
		number: bill.number,
		date: bill.date ?? '',
		booked: bill.booked ?? '',
		due: bill.due ?? '',
		reference: bill.reference ?? '',
		currency: bill.currency ?? '',
		rate: typedNumber(bill.rate, language),
		total: amount(bill.total),
		note: bill.note ?? '',
		lines: bill.lines.map((line) => ({
			key: ++lastKey,
			account: line.account ?? '',
			text: line.text ?? '',
			amount: amount(line.amount),
			vat: line.vat ?? '',
			vat_amount: amount(line.vat_amount)
		}))
	};
}

/** Whether nothing says what the line is of. The VAT is there from the
 *  start and does not count. */
export const isBlankBillLine = (line: BillLineForm): boolean =>
	![line.account, line.text, line.amount, line.vat_amount].some((text) => text.trim() !== '');

/** The invoice for the server. A blank line is left out if there are
 *  others; @a keys says which of the form each line that is sent is. */
export function toNewBill(form: BillForm): {
	bill: Schemas['SupplierInvoiceContent'];
	keys: number[];
	/** The fields that should be numbers and are not. */
	problems: string[];
} {
	const problems: string[] = [];
	const number = numbers((field) => problems.push(field));
	const lines = form.lines.filter((line) => !isBlankBillLine(line));
	return {
		bill: {
			supplier: word(form.supplier),
			credit: form.credit || undefined,
			credits: form.credit ? word(form.credits) : undefined,
			number: word(form.number),
			date: word(form.date),
			booked: word(form.booked),
			due: form.credit ? undefined : word(form.due),
			reference: word(form.reference),
			currency: word(form.currency)?.toUpperCase(),
			rate: number(form.rate, 'rate'),
			total: number(form.total, 'total'),
			note: word(form.note),
			lines: lines.map((line) => ({
				account: word(line.account),
				text: word(line.text),
				amount: number(line.amount, `lines[${line.key}].amount`),
				vat: word(line.vat),
				vat_amount: number(line.vat_amount, `lines[${line.key}].vat_amount`)
			}))
		},
		keys: lines.map((line) => line.key),
		problems
	};
}

type Purchase = Schemas['InvoiceRules']['purchases'][number];

/** The VAT that a new line starts with: that of the line before, or the
 *  first that goes with the supplier. */
export function usualPurchaseVat(
	lines: readonly BillLineForm[],
	purchases: readonly Purchase[],
	taxed: string
): string {
	const before = lines.findLast((line) => line.vat !== '');
	if (before) return before.vat;
	return purchases.find((purchase) => purchase.taxed === taxed)?.code ?? '';
}

/** Whether it can still be replaced by a corrected one: its voucher is
 *  preliminary and nothing has settled it. */
export const isChangeable = (bill: Schemas['SupplierInvoice']): boolean =>
	!bill.existing &&
	!bill.voided &&
	bill.voucher_label === undefined &&
	bill.settled.length === 0 &&
	bill.credit_notes.length === 0;

/** What can be paid in one go from the list of what is to be paid: an
 *  invoice in the currency of the company that something is open of. */
export const isPayable = (row: Schemas['SupplierInvoiceRow'], own: string): boolean =>
	!row.credit && row.currency === own && fromApi(row.open) > 0n;

/** How a supplier wants its money, in a line: "Bankgiro 991-2346". */
export function payTo(means: Schemas['PaymentMeans']): string {
	if (means.bankgiro) return `Bankgiro ${means.bankgiro}`;
	if (means.plusgiro) return `Plusgiro ${means.plusgiro}`;
	return means.iban ? `IBAN ${means.iban}` : '';
}
