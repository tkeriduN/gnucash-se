// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import type { Schemas } from '#lib/api/client.js';
import { invoiceLetter, reminderLetter } from './letter';

const plain = (text: string) => text.replaceAll('\u00a0', ' ');

function invoice(more: Partial<Schemas['Invoice']>, language = 'sv'): Schemas['Invoice'] {
	return {
		id: 'i1',
		number: 'F-007',
		credit: false,
		reference: '00075',
		worked_out: {
			language,
			due: '2026-06-03',
			currency: 'SEK',
			amounts: { total: '1250.00' }
		},
		...more
	} as Schemas['Invoice'];
}

const reminder = {
	id: 'r1',
	number: 'F-007',
	language: 'sv',
	total: '1320.27',
	currency: 'SEK',
	due: '2026-07-13'
} as Schemas['Reminder'];

describe('a message with an invoice', () => {
	it('says what to pay, when and how', () => {
		const letter = invoiceLetter(invoice({}), 'Norrsken AB', 'Faktura F-007');
		expect(letter.address).toBe('/invoices/i1/pdf');
		expect(letter.subject).toBe('Faktura F-007 från Norrsken AB');
		expect(plain(letter.text)).toBe(
			'Hej!\n\nHär kommer faktura F-007 på 1 250,00 SEK.\n\nBetala senast 2026-06-03 med OCR-nummer 00075.\n'
		);
	});

	it('asks for what is left when a part is taken off for ROT or RUT', () => {
		const some = invoice({});
		const amounts = { total: '1250.00', house_work: { to_pay: '950.00' } };
		Object.assign(some.worked_out, { amounts });
		expect(plain(invoiceLetter(some, 'Norrsken AB', '').text)).toContain('på 950,00 SEK');
	});

	it('is in the language of the invoice', () => {
		const letter = invoiceLetter(invoice({ reference: undefined }, 'en'), 'Norrsken AB', '');
		expect(letter.subject).toBe('Invoice F-007 from Norrsken AB');
		expect(letter.text).toBe(
			'Hello,\n\nAttached is invoice F-007 for 1,250.00 SEK.\n\nPlease pay no later than 2026-06-03.\n'
		);
	});

	it('asks for nothing with a credit note', () => {
		const letter = invoiceLetter(invoice({ credit: true }), 'Norrsken AB', '');
		expect(plain(letter.text)).toBe('Hej!\n\nHär kommer kreditfaktura F-007 på 1 250,00 SEK.\n');
	});
});

describe('a message with a reminder', () => {
	it('says what was due and what is to be paid now', () => {
		const letter = reminderLetter(reminder, '2026-06-03', 'Norrsken AB', '');
		expect(letter.address).toBe('/reminders/r1/pdf');
		expect(letter.subject).toBe('Påminnelse om faktura F-007 från Norrsken AB');
		expect(plain(letter.text)).toBe(
			'Hej!\n\nFaktura F-007 förföll 2026-06-03, och vi har inte sett någon betalning.\n\n' +
				'Betala 1 320,27 SEK senast 2026-07-13.\n\nHar ni redan betalat kan ni bortse från det här.\n'
		);
	});
});
