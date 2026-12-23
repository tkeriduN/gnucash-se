// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Schemas } from '#lib/api/client.js';
import { formatApi } from '#lib/money.js';

/** A message as it stands when the dialog to send it opens. */
export type Letter = {
	/** The PDF, below the company. */
	address: string;
	/** What is attached, as the user calls it. */
	title: string;
	to: string;
	subject: string;
	text: string;
};

/** The message is in the language of the invoice, whatever that of the
 *  user is: hence not among the texts of the client. */
const words = {
	sv: {
		invoice: 'Faktura',
		creditNote: 'Kreditfaktura',
		reminder: 'Påminnelse om faktura',
		from: 'från',
		here: (what: string, amount: string) => `Hej!\n\nHär kommer ${what} på ${amount}.`,
		pay: (due: string, reference: string) =>
			`\n\nBetala senast ${due}${reference ? ` med OCR-nummer ${reference}` : ''}.`,
		late: (number: string, due: string) =>
			`Hej!\n\nFaktura ${number} förföll ${due}, och vi har inte sett någon betalning.`,
		payNow: (amount: string, due: string) => `\n\nBetala ${amount} senast ${due}.`,
		crossed: '\n\nHar ni redan betalat kan ni bortse från det här.'
	},
	en: {
		invoice: 'Invoice',
		creditNote: 'Credit note',
		reminder: 'Reminder of invoice',
		from: 'from',
		here: (what: string, amount: string) => `Hello,\n\nAttached is ${what} for ${amount}.`,
		pay: (due: string, reference: string) =>
			`\n\nPlease pay no later than ${due}${reference ? `, with the reference ${reference}` : ''}.`,
		late: (number: string, due: string) =>
			`Hello,\n\nInvoice ${number} was due on ${due}, and we have not seen any payment.`,
		payNow: (amount: string, due: string) => `\n\nPlease pay ${amount} no later than ${due}.`,
		crossed: '\n\nIf you have paid already, please disregard this.'
	}
};

const money = (amount: string, currency: string, language: 'sv' | 'en') =>
	`${formatApi(amount, { language })} ${currency}`;

/** An issued invoice, or a credit note, to its customer. */
export function invoiceLetter(
	invoice: Schemas['Invoice'],
	company: string,
	title: string
): Omit<Letter, 'to'> {
	const language = invoice.worked_out.language === 'en' ? 'en' : 'sv';
	const w = words[language];
	const called = invoice.credit ? w.creditNote : w.invoice;
	const number = invoice.number ?? '';
	const amount = money(
		invoice.worked_out.amounts.house_work?.to_pay ?? invoice.worked_out.amounts.total ?? '0',
		invoice.worked_out.currency ?? '',
		language
	);
	return {
		address: `/invoices/${invoice.id}/pdf`,
		title,
		subject: `${called} ${number} ${w.from} ${company}`,
		text:
			w.here(`${called.toLowerCase()} ${number}`, amount) +
			(invoice.credit ? '' : w.pay(invoice.worked_out.due ?? '', invoice.reference ?? '')) +
			'\n'
	};
}

/** A reminder of the invoice that was due on @a due. */
export function reminderLetter(
	reminder: Schemas['Reminder'],
	due: string,
	company: string,
	title: string
): Omit<Letter, 'to'> {
	const w = words[reminder.language];
	return {
		address: `/reminders/${reminder.id}/pdf`,
		title,
		subject: `${w.reminder} ${reminder.number} ${w.from} ${company}`,
		text:
			w.late(reminder.number, due) +
			w.payNow(money(reminder.total, reminder.currency, reminder.language), reminder.due) +
			w.crossed +
			'\n'
	};
}
