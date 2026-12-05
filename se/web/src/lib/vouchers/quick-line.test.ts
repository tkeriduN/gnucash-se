// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { toApi } from '#lib/money.js';
import { emptyDraft, toNewVoucher, validate, type DraftAccount, type DraftContext } from './draft';
import { applyQuickLine, looksLikeQuickLine, parseQuickLine } from './quick-line';
import type { Template } from './templates';

const account = (id: string, number: string, more: Partial<DraftAccount> = {}): DraftAccount => ({
	id,
	number,
	name: `Konto ${number}`,
	currency: 'SEK',
	placeholder: false,
	hidden: false,
	...more
});

const context: DraftContext = {
	accounts: new Map(
		[
			account('bank', '1930'),
			account('rent', '5010'),
			account('vat', '2641'),
			account('euro', '1940', { currency: 'EUR' }),
			account('heading', '19', { placeholder: true })
		].map((one) => [one.id, one])
	),
	currency: 'SEK',
	lockDate: ''
};
const base = '2026-03-10';

const read = (input: string) => {
	const quick = parseQuickLine(input, base, context);
	return {
		date: quick.date,
		text: quick.text,
		lines: quick.lines.map((line) => [
			line.account,
			toApi(line.amount),
			...(line.foreign === null ? [] : [toApi(line.foreign)])
		]),
		problems: quick.problems.map((problem) => [problem.part, problem.code])
	};
};

describe('a voucher on one line', () => {
	it('with a date, a text, and the rest worked out', () => {
		expect(read('15 Hyra januari 5010:12000 1930:=')).toEqual({
			date: '2026-03-15',
			text: 'Hyra januari',
			lines: [
				['rent', '12000.00'],
				['bank', '-12000.00']
			],
			problems: []
		});
	});

	it('as gcse takes it: signed amounts, no date', () => {
		expect(read('Hyra 5010:12000 1930:-12000')).toEqual({
			date: null,
			text: 'Hyra',
			lines: [
				['rent', '12000.00'],
				['bank', '-12000.00']
			],
			problems: []
		});
	});

	it('with the sides said in letters, and decimals with a comma', () => {
		expect(read('15/1 5010:9600,50d 2641:2400,12 1930:12000,62k').lines).toEqual([
			['rent', '9600.50'],
			['vat', '2400.12'],
			['bank', '-12000.62']
		]);
		// A side that is said wins over the sign; "c" is credit too.
		expect(read('5010:-100d 1930:100c').lines).toEqual([
			['rent', '100.00'],
			['bank', '-100.00']
		]);
	});

	it('the rest lands on the side where it balances', () => {
		expect(read('1930:25000 2641:= ').lines).toEqual([
			['bank', '25000.00'],
			['vat', '-25000.00']
		]);
		expect(read('5010:= 1930:-500').lines[0]).toEqual(['rent', '500.00']);
	});

	it("with the amount in the account's currency", () => {
		expect(read('Växling 1940:1150@100 1930:-1150').lines).toEqual([
			['euro', '1150.00', '100.00'],
			['bank', '-1150.00']
		]);
	});

	it('the date is the first part only, and only if it reads as one', () => {
		expect(read('0115 5010:1 1930:=').date).toBe('2026-01-15');
		expect(read('+ 5010:1 1930:=').date).toBe('2026-03-11');
		// Not a date: it is the text.
		expect(read('Kaffe 15 5010:1 1930:=')).toMatchObject({ date: null, text: 'Kaffe 15' });
		expect(read('32 5010:1 1930:=')).toMatchObject({ date: null, text: '32' });
		// The words of the text may stand anywhere among the lines.
		expect(read('5010:1 Hyra 1930:= januari').text).toBe('Hyra januari');
	});

	it('what cannot be read is said part by part', () => {
		expect(read('Hyra januari').problems).toEqual([['', 'quick.no-lines']]);
		expect(read('').problems).toEqual([['', 'quick.no-lines']]);
		expect(read('4711:100 1930:=').problems).toEqual([['4711:100', 'quick.account-unknown']]);
		expect(read('19:100 1930:=').problems).toEqual([['19:100', 'quick.account-heading']]);
		expect(read('5010:tolv 1930:0 2641:').problems).toEqual([
			['5010:tolv', 'quick.amount-invalid'],
			['1930:0', 'quick.amount-invalid'],
			['2641:', 'quick.amount-invalid']
		]);
		expect(read('1940:1150@x 1930:=').problems).toEqual([['1940:1150@x', 'quick.foreign-invalid']]);
		expect(read('5010:= 1930:=').problems).toEqual([['=', 'quick.two-rests']]);
		expect(read('5010:=').problems).toEqual([['=', 'quick.nothing-to-balance']]);
		// The lines that could be read are there all the same.
		expect(read('5010:100 4711:5 1930:-100').lines.length).toBe(2);
	});

	it('is told from a text', () => {
		expect(looksLikeQuickLine('Hyra januari')).toBe(false);
		expect(looksLikeQuickLine('15')).toBe(false);
		expect(looksLikeQuickLine('Kl 12:30')).toBe(true); // A part that has the form of a line.
		expect(looksLikeQuickLine('15 Hyra 5010:1')).toBe(true);
	});
});

describe('the line put into the voucher', () => {
	it('gives a voucher that is ready to save', () => {
		const draft = emptyDraft(base, 'A');
		draft.text = 'Gammal text';
		applyQuickLine(draft, parseQuickLine('15 Hyra 5010:9600 2641:2400 1930:=', base, context));
		expect(draft.date).toBe('2026-03-15');
		expect(draft.series).toBe('A');
		expect(draft.lines.map((line) => [line.account, line.debit, line.credit])).toEqual([
			['rent', '9600,00', ''],
			['vat', '2400,00', ''],
			['bank', '', '12000,00']
		]);
		expect(validate(draft, context)).toEqual([]);
		expect(toNewVoucher(draft, context).voucher).toEqual({
			date: '2026-03-15',
			text: 'Hyra',
			series: 'A',
			lines: [
				{ account: 'rent', amount: '9600.00' },
				{ account: 'vat', amount: '2400.00' },
				{ account: 'bank', amount: '-12000.00' }
			]
		});
	});

	it('keeps the date when the line gives none, and the amount in the other currency', () => {
		const draft = emptyDraft(base, 'A');
		applyQuickLine(draft, parseQuickLine('Växling 1940:1150@100 1930:=', base, context));
		expect(draft.date).toBe(base);
		expect(draft.lines[0].foreign).toBe('100,00');
		expect(validate(draft, context)).toEqual([]);
		expect(toNewVoucher(draft, context).voucher.lines[0]).toEqual({
			account: 'euro',
			amount: '1150.00',
			foreign_amount: '100.00'
		});
	});

	it('always leaves two lines to write on', () => {
		const draft = emptyDraft(base, 'A');
		applyQuickLine(draft, parseQuickLine('5010:100', base, context));
		expect(draft.lines.length).toBe(2);
	});
});

describe('a template on the quick line', () => {
	const templates: Template[] = [
		{
			id: 't1',
			name: 'Hyra',
			text: 'Lokalhyra',
			series: 'B',
			etag: 'e',
			lines: [
				{ account: 'rent', share: 'percent', side: 'debit', value: '80', text: 'Lokal' },
				{ account: 'vat', share: 'percent', side: 'debit', value: '20' },
				{ account: 'bank', share: 'rest' }
			]
		},
		{ id: 't2', name: 'Hyresintäkt 2', text: '', etag: 'e', lines: [] }
	];
	const use = (input: string) => {
		const quick = parseQuickLine(input, base, context, templates);
		return {
			date: quick.date,
			text: quick.text,
			series: quick.series,
			lines: quick.lines.map((line) => [line.account, toApi(line.amount), line.text]),
			problems: quick.problems.map((problem) => [problem.part, problem.code])
		};
	};

	it('is used with an amount, and a date before it', () => {
		expect(use('15 /hyra 12500,50')).toEqual({
			date: '2026-03-15',
			text: 'Lokalhyra',
			series: 'B',
			lines: [
				['rent', '10000.40', 'Lokal'],
				['vat', '2500.10', ''],
				['bank', '-12500.50', '']
			],
			problems: []
		});
	});

	it('takes a text of its own, a name that ends in a number, and no amount', () => {
		expect(use('Hyra mars /HYRA 100').text).toBe('Hyra mars');
		expect(use('/hyresintäkt 2')).toMatchObject({
			text: '',
			series: null,
			lines: [],
			problems: []
		});
		expect(use('/hyra').lines).toEqual([
			['rent', '0.00', 'Lokal'],
			['vat', '0.00', ''],
			['bank', '0.00', '']
		]);
	});

	it('says what it cannot read', () => {
		expect(use('/lön 100').problems).toEqual([['/lön 100', 'quick.template-unknown']]);
		expect(use('/hy 100').problems).toEqual([['/hy 100', 'quick.template-ambiguous']]);
		expect(use('/hyra hundra').problems).toEqual([['hundra', 'quick.amount-invalid']]);
		expect(use('/hyra -5').problems).toEqual([['-5', 'quick.amount-invalid']]);
		expect(use('/').problems).toEqual([['/', 'quick.template-unknown']]);
		// Without templates a slash leads nowhere, and says so.
		expect(parseQuickLine('/hyra 100', base, context).problems[0].code).toBe(
			'quick.template-unknown'
		);
	});

	it('fills the draft: lines, text, series and the texts of the lines', () => {
		const draft = emptyDraft('2026-03-10', 'A');
		applyQuickLine(draft, parseQuickLine('/hyra 1000', base, context, templates));
		expect(draft).toMatchObject({ date: '2026-03-10', series: 'B', text: 'Lokalhyra' });
		expect(draft.lines.map((line) => [line.account, line.debit, line.credit, line.text])).toEqual([
			['rent', '800,00', '', 'Lokal'],
			['vat', '200,00', '', ''],
			['bank', '', '1000,00', '']
		]);
		expect(validate(draft, context)).toEqual([]);
	});
});
