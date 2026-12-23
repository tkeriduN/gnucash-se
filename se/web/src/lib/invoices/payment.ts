// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Schemas } from '#lib/api/client.js';
import { parseAmount, toApi } from '#lib/money.js';

/** What can settle an invoice, as it is chosen in the dialog. */
export const ways = ['payment', 'linked', 'offset', 'loss'] as const;
export type Way = (typeof ways)[number];

/** A payment as it is typed. */
export type PaymentForm = {
	type: Way;
	date: string;
	account: string;
	amount: string;
	charge: string;
	interest: string;
	voucher: string;
	note: string;
	/** Of the invoices that can be chosen: whether it is, and how much. */
	parts: { invoice: string; chosen: boolean; amount: string }[];
};

export function emptyPayment(type: Way, invoices: readonly string[]): PaymentForm {
	return {
		type,
		date: '',
		account: '',
		amount: '',
		charge: '',
		interest: '',
		voucher: '',
		note: '',
		parts: invoices.map((invoice) => ({ invoice, chosen: true, amount: '' }))
	};
}

/** The payment for the server; a field that is no number is in
 *  @a problems. Fields that do not go with the kind are left out. */
export function toNewPayment(form: PaymentForm): {
	payment: Schemas['NewPayment'];
	/** Which part of the form each part that is sent is. */
	parts: number[];
	problems: string[];
} {
	const problems: string[] = [];
	const number = (text: string, field: string): string | undefined => {
		if (text.trim() === '') return undefined;
		const amount = parseAmount(text);
		if (amount === null) {
			problems.push(field);
			return undefined;
		}
		return toApi(amount);
	};
	const word = (text: string) => text.trim() || undefined;
	const money = form.type === 'payment';
	const parts = form.parts.flatMap((part, index) => (part.chosen ? [index] : []));
	const payment: Schemas['NewPayment'] = {
		type: form.type,
		date: form.type === 'linked' ? undefined : word(form.date),
		account: money ? word(form.account) : undefined,
		amount: money ? number(form.amount, 'amount') : undefined,
		charge: money ? number(form.charge, 'charge') : undefined,
		interest: money ? number(form.interest, 'interest') : undefined,
		voucher: form.type === 'linked' ? word(form.voucher) : undefined,
		note: word(form.note),
		parts: parts.map((index) => ({
			invoice: form.parts[index].invoice,
			amount: number(form.parts[index].amount, `parts[${index}].amount`)
		}))
	};
	return { payment, parts, problems };
}

/** The field of the form that the server means. */
export function paymentField(field: string, parts: readonly number[]): string {
	const match = /^parts\[(\d+)\](.*)$/.exec(field);
	if (!match) return field;
	const index = parts[Number(match[1])];
	return index === undefined ? 'parts' : `parts[${index}]${match[2]}`;
}
